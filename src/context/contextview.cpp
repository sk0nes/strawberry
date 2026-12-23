/*
 * Strawberry Music Player
 * Copyright 2013-2026, Jonas Kvinge <jonas@jkvinge.net>
 *
 * Strawberry is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Strawberry is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Strawberry.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

// Modified 2026-12-07: extract Japanese lyrics romanization and process handling.

#include "config.h"

#include <utility>
#include <optional>
#include <algorithm>
#include <iterator>

#include <QtGlobal>
#include <QObject>
#include <QWidget>
#include <QList>
#include <QVariant>
#include <QString>
#include <QStringList>
#include <QImage>
#include <QFont>
#include <QSize>
#include <QRectF>
#include <QSizePolicy>
#include <QMenu>
#include <QAction>
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QMouseEvent>
#include <QCursor>
#include <QScrollBar>
#include <QFontDatabase>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QStackedWidget>
#include <QSpacerItem>
#include <QLabel>
#include <QTextEdit>
#include <QSettings>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QTimer>
#include <QPropertyAnimation>
#include <QVariantAnimation>
#include <QColor>
#include <QEasingCurve>
#include <QTextDocument>
#include <QTextCursor>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QActionGroup>
#include <QPalette>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>
#include <QCheckBox>
#include <QPushButton>

#include "core/song.h"
#include "core/iconloader.h"
#include "core/settings.h"
#include "core/player.h"
#include "playlist/playlistitem.h"
#include "engine/enginebase.h"
#include "utilities/strutils.h"
#include "utilities/timeutils.h"
#include "utilities/lrcutils.h"
#include "widgets/resizabletextedit.h"
#include "collection/collectionview.h"
#include "covermanager/albumcoverchoicecontroller.h"
#include "lyrics/lyricsfetcher.h"
#include "lyrics/lyricsromanizer.h"
#include "lyrics/lyricssearchresult.h"
#include "constants/contextsettings.h"
#include "constants/timeconstants.h"

#include "contextview.h"
#include "contextalbum.h"
#include "contextbackground.h"

using namespace Qt::Literals::StringLiterals;

namespace {
constexpr qint64 kSyncedLyricsMaxUpdateTimeMs = 250;
constexpr int kSyncedLyricsBlockSpacing = 8;
constexpr int kSyncedLyricsScrollDurationMs = 400;
constexpr int kSyncedLyricsTransitionDurationMs = 200;
constexpr int kDynamicLyricsFontSize = 14;
constexpr int kDynamicLyricsOpacity = 40;

// Keep the experimental settings local to this translation unit. Cache values
// on the editor so animation frames never read persistent settings.
constexpr char kDynamicFontSizeKey[] = "dynamic_lyrics_font_size";
constexpr char kDynamicOpacityKey[] = "dynamic_lyrics_inactive_opacity";
constexpr char kDynamicSpacingKey[] = "dynamic_lyrics_spacing";
constexpr char kDynamicAutoScrollKey[] = "dynamic_lyrics_auto_scroll";
constexpr char kDynamicAnimateKey[] = "dynamic_lyrics_animate";
constexpr char kDynamicScrollDurationKey[] = "dynamic_lyrics_scroll_duration";

constexpr char kDynamicBackgroundKey[] = "dynamic_lyrics_album_background";
constexpr char kDynamicBlurKey[] = "dynamic_lyrics_background_blur";
constexpr char kDynamicDimmingKey[] = "dynamic_lyrics_background_dimming";
constexpr char kDynamicCrossfadeKey[] = "dynamic_lyrics_background_crossfade";

struct DynamicLyricsOptions {
  int font_size = kDynamicLyricsFontSize;
  int opacity = kDynamicLyricsOpacity;
  int spacing = kSyncedLyricsBlockSpacing;
  bool auto_scroll = true;
  bool animate = true;
  int scroll_duration = kSyncedLyricsScrollDurationMs;

  ContextBackground::Options background;
  bool operator==(const DynamicLyricsOptions &) const = default;

  void Load(Settings &settings) {
    const ContextBackground::Options defaults;
    background.enabled = settings.value(kDynamicBackgroundKey, defaults.enabled).toBool();
    background.blur = ReadInt(settings, kDynamicBlurKey, defaults.blur, 0, 64);
    background.dimming = ReadInt(settings, kDynamicDimmingKey, defaults.dimming, 0, 100);
    background.crossfade = settings.value(kDynamicCrossfadeKey, defaults.crossfade).toBool();
    font_size = ReadInt(settings, kDynamicFontSizeKey, kDynamicLyricsFontSize, 8, 22);
    opacity = ReadInt(settings, kDynamicOpacityKey, kDynamicLyricsOpacity, 20, 100);
    spacing = ReadInt(settings, kDynamicSpacingKey, kSyncedLyricsBlockSpacing, 0, 20);
    auto_scroll = settings.value(kDynamicAutoScrollKey, true).toBool();
    animate = settings.value(kDynamicAnimateKey, true).toBool();
    scroll_duration = ReadInt(settings, kDynamicScrollDurationKey, kSyncedLyricsScrollDurationMs, 100, 1000);
  }

  void Save(Settings &settings) const {
    settings.setValue(kDynamicBackgroundKey, background.enabled);
    settings.setValue(kDynamicBlurKey, background.blur);
    settings.setValue(kDynamicDimmingKey, background.dimming);
    settings.setValue(kDynamicCrossfadeKey, background.crossfade);
    settings.setValue(kDynamicFontSizeKey, font_size);
    settings.setValue(kDynamicOpacityKey, opacity);
    settings.setValue(kDynamicSpacingKey, spacing);
    settings.setValue(kDynamicAutoScrollKey, auto_scroll);
    settings.setValue(kDynamicAnimateKey, animate);
    settings.setValue(kDynamicScrollDurationKey, scroll_duration);
  }

  void ApplyTo(QTextEdit *editor) const {
    editor->setProperty(kDynamicFontSizeKey, font_size);
    editor->setProperty(kDynamicOpacityKey, opacity);
    editor->setProperty(kDynamicSpacingKey, spacing);
    editor->setProperty(kDynamicAutoScrollKey, auto_scroll);
    editor->setProperty(kDynamicAnimateKey, animate);
  }

 private:
  static int ReadInt(Settings &settings, const char *key, const int fallback, const int minimum, const int maximum) {
    bool ok = false;
    const int value = settings.value(key, fallback).toInt(&ok);
    return ok ? std::clamp(value, minimum, maximum) : fallback;
  }
};

QVariant DynamicLyricsOption(const QTextEdit *editor, const char *key, const QVariant &fallback) {
  const QVariant value = editor->property(key);
  return value.isValid() ? value : fallback;
}

QTextCharFormat InactiveSyncedLyricsFormat(const QTextEdit *editor) {
  QColor color = editor->palette().color(QPalette::Text);
  const int opacity = DynamicLyricsOption(editor, kDynamicOpacityKey, kDynamicLyricsOpacity).toInt();
  color.setAlphaF(color.alphaF() * opacity / 100.0);
  QTextCharFormat format;
  format.setForeground(color);
  return format;
}

QVariantAnimation *SyncedLyricsTransition(QTextEdit *editor) {
  return editor->findChild<QVariantAnimation*>(u"synced-lyrics-text-transition"_s, Qt::FindDirectChildrenOnly);
}

void FinishSyncedLyricsTransition(QTextEdit *editor) {
  QVariantAnimation *animation = SyncedLyricsTransition(editor);
  if (!animation || animation->state() != QAbstractAnimation::Running) return;
  // Settle the old colors before starting a new transition.
  animation->setCurrentTime(animation->duration());
  animation->stop();
}

void StopSyncedLyricsTransition(QTextEdit *editor) {
  if (QVariantAnimation *animation = SyncedLyricsTransition(editor)) animation->stop();
}

}  // namespace

ContextView::ContextView(QWidget *parent)
    : QWidget(parent),
      collectionview_(nullptr),
      album_cover_choice_controller_(nullptr),
      lyrics_fetcher_(nullptr),
      timer_synced_lyrics_(new QTimer(this)),
      menu_options_(new QMenu(this)),
      action_show_album_(nullptr),
      action_show_data_(nullptr),
      action_show_lyrics_(nullptr),
      action_search_lyrics_(nullptr),
      menu_playing_(new QMenu(this)),
      action_edit_lyrics_(nullptr),
      layout_container_(new QVBoxLayout()),
      widget_scrollarea_(new QWidget(this)),
      layout_scrollarea_(new QVBoxLayout()),
      spacer_scrollarea_(new QSpacerItem(20, 20, QSizePolicy::Expanding, QSizePolicy::Expanding)),
      lyrics_scroll_animation_(new QPropertyAnimation(this)),
      scrollarea_(new ContextBackground(this)),
      textedit_top_(new ResizableTextEdit(this)),
      widget_album_(new ContextAlbum(this)),
      widget_stacked_(new QStackedWidget(this)),
      widget_stop_(new QWidget(this)),
      widget_play_(new QWidget(this)),
      layout_stop_(new QVBoxLayout()),
      layout_play_(new QVBoxLayout()),
      label_stop_summary_(new QLabel(this)),
      widget_play_data_(new QWidget(this)),
      layout_play_data_(new QGridLayout()),
      textedit_play_lyrics_(new ResizableTextEdit(this)),
      label_lyrics_status_(new QLabel(this)),
      spacer_play_data_(new QSpacerItem(20, 20, QSizePolicy::Fixed, QSizePolicy::Fixed)),
      label_filetype_title_(new QLabel(this)),
      label_length_title_(new QLabel(this)),
      label_samplerate_title_(new QLabel(this)),
      label_bitdepth_title_(new QLabel(this)),
      label_bitrate_title_(new QLabel(this)),
      label_filetype_(new QLabel(this)),
      label_length_(new QLabel(this)),
      label_samplerate_(new QLabel(this)),
      label_bitdepth_(new QLabel(this)),
      label_bitrate_(new QLabel(this)),
      lyrics_tried_(false),
      lyrics_id_(-1),
      synced_lyrics_enabled_(ContextSettings::kDefaultSyncedLyrics),
      synced_lyrics_click_to_seek_(ContextSettings::kDefaultSyncedLyricsClickToSeek),
      synced_lyrics_bold_(ContextSettings::kDefaultSyncedLyricsBold),
      synced_lyrics_italic_(ContextSettings::kDefaultSyncedLyricsItalic),
      synced_lyrics_line_(-1),
      synced_lyrics_offset_msec_(0) {

  setLayout(layout_container_);

  // A cover image can be dropped on the view to save it for the song playing.
  setAcceptDrops(true);

  layout_container_->setObjectName(u"context-layout-container"_s);
  layout_container_->setContentsMargins(0, 0, 0, 0);
  layout_container_->addWidget(scrollarea_);

  scrollarea_->setObjectName(u"context-scrollarea"_s);
  scrollarea_->setWidgetResizable(true);
  scrollarea_->setWidget(widget_scrollarea_);
  scrollarea_->setContentsMargins(0, 0, 0, 0);
  scrollarea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scrollarea_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

  // The sidebar scrolls as a whole. In expanded mode only the lyrics editor scrolls.
  lyrics_scroll_animation_->setObjectName(u"synced-lyrics-scroll-animation"_s);
  lyrics_scroll_animation_->setPropertyName("value");
  lyrics_scroll_animation_->setTargetObject(scrollarea_->verticalScrollBar());
  lyrics_scroll_animation_->setDuration(kSyncedLyricsScrollDurationMs);
  lyrics_scroll_animation_->setEasingCurve(QEasingCurve::OutCubic);
  const auto interrupt_scroll = [this]() {
    lyrics_scroll_animation_->stop();
    FinishSyncedLyricsTransition(textedit_play_lyrics_);
  };
  for (QScrollBar *bar : {scrollarea_->verticalScrollBar(), textedit_play_lyrics_->verticalScrollBar()}) {
    QObject::connect(bar, &QScrollBar::sliderPressed, this, interrupt_scroll);
    QObject::connect(bar, &QScrollBar::actionTriggered, this, interrupt_scroll);
    QObject::connect(bar, &QScrollBar::valueChanged, this, &ContextView::CancelLyricsClick);
  }
  QObject::connect(lyrics_scroll_animation_, &QPropertyAnimation::finished, this, [this]() {
    if (textedit_play_lyrics_->isVisible()) UpdateLyricsCursor(textedit_play_lyrics_->viewport()->mapFromGlobal(QCursor::pos()));
  });

  widget_scrollarea_->setObjectName(u"context-widget-scrollarea"_s);
  widget_scrollarea_->setLayout(layout_scrollarea_);
  widget_scrollarea_->setContentsMargins(0, 0, 0, 0);

  textedit_top_->setReadOnly(true);
  textedit_top_->setFrameShape(QFrame::NoFrame);

  layout_scrollarea_->setObjectName(u"context-layout-scrollarea"_s);
  layout_scrollarea_->setContentsMargins(15, 15, 15, 15);
  layout_scrollarea_->addWidget(textedit_top_);
  layout_scrollarea_->addWidget(widget_album_);
  layout_scrollarea_->addWidget(widget_stacked_);
  layout_scrollarea_->addSpacerItem(spacer_scrollarea_);

  widget_stacked_->setContentsMargins(0, 0, 0, 0);
  widget_stacked_->addWidget(widget_stop_);
  widget_stacked_->addWidget(widget_play_);
  widget_stacked_->setCurrentWidget(widget_stop_);

  widget_stop_->setLayout(layout_stop_);
  widget_stop_->setContentsMargins(0, 0, 0, 0);
  widget_play_->setLayout(layout_play_);
  widget_play_->setContentsMargins(0, 0, 0, 0);

  layout_stop_->setContentsMargins(0, 0, 0, 0);
  layout_play_->setContentsMargins(0, 0, 0, 0);

  // Stopped

  label_stop_summary_->setAlignment(Qt::AlignLeft | Qt::AlignTop);

  layout_stop_->setContentsMargins(0, 0, 0, 0);
  layout_stop_->addWidget(label_stop_summary_);

  // Playing

  label_filetype_title_->setText(tr("Filetype"));
  label_length_title_->setText(tr("Length"));
  label_samplerate_title_->setText(tr("Samplerate"));
  label_bitdepth_title_->setText(tr("Bit depth"));
  label_bitrate_title_->setText(tr("Bitrate"));

  label_filetype_title_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  label_length_title_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  label_samplerate_title_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  label_bitdepth_title_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  label_bitrate_title_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

  label_filetype_->setWordWrap(true);
  label_length_->setWordWrap(true);
  label_samplerate_->setWordWrap(true);
  label_bitdepth_->setWordWrap(true);
  label_bitrate_->setWordWrap(true);

  layout_play_data_->setContentsMargins(0, 0, 0, 0);
  layout_play_data_->addWidget(label_filetype_title_, 0, 0);
  layout_play_data_->addWidget(label_filetype_, 0, 1);
  layout_play_data_->addWidget(label_length_title_, 1, 0);
  layout_play_data_->addWidget(label_length_, 1, 1);
  layout_play_data_->addWidget(label_samplerate_title_, 2, 0);
  layout_play_data_->addWidget(label_samplerate_, 2, 1);
  layout_play_data_->addWidget(label_bitdepth_title_, 3, 0);
  layout_play_data_->addWidget(label_bitdepth_, 3, 1);
  layout_play_data_->addWidget(label_bitrate_title_, 4, 0);
  layout_play_data_->addWidget(label_bitrate_, 4, 1);

  widget_play_data_->setLayout(layout_play_data_);

  // One reusable animation for the outgoing and incoming synchronized lyric groups.
  QVariantAnimation *lyrics_transition = new QVariantAnimation(textedit_play_lyrics_);
  lyrics_transition->setObjectName(u"synced-lyrics-text-transition"_s);
  lyrics_transition->setDuration(kSyncedLyricsTransitionDurationMs);
  lyrics_transition->setEasingCurve(QEasingCurve::OutCubic);
  lyrics_transition->setStartValue(0.0);
  lyrics_transition->setEndValue(1.0);

  textedit_play_lyrics_->setReadOnly(true);
  textedit_play_lyrics_->setFrameShape(QFrame::NoFrame);
  // The active synchronized lyrics line is marked by changing the formatting, which should not end up in an undo stack.
  textedit_play_lyrics_->document()->setUndoRedoEnabled(false);
  // The lyrics have their own context menu with the text actions, so editing the lyrics is added to it.
  textedit_play_lyrics_->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(textedit_play_lyrics_, &QWidget::customContextMenuRequested, this, &ContextView::LyricsContextMenu);
  textedit_play_lyrics_->hide();
  textedit_play_lyrics_->viewport()->installEventFilter(this);
  textedit_play_lyrics_->setMouseTracking(true);
  textedit_play_lyrics_->viewport()->setMouseTracking(true);

  QObject::connect(textedit_play_lyrics_, &QTextEdit::selectionChanged, this, [this]() {
    if (textedit_play_lyrics_->textCursor().hasSelection()) {
      lyrics_scroll_animation_->stop();
      CancelLyricsClick();
    }
  });
  QObject::connect(textedit_play_lyrics_->horizontalScrollBar(), &QScrollBar::valueChanged, this, &ContextView::CancelLyricsClick);

  layout_play_->setContentsMargins(0, 0, 0, 0);
  layout_play_->addWidget(widget_play_data_);
  layout_play_->addSpacerItem(spacer_play_data_);
  layout_play_->addWidget(textedit_play_lyrics_);
  label_lyrics_status_->setObjectName(u"lyrics-status"_s);
  label_lyrics_status_->hide();
  layout_play_->addWidget(label_lyrics_status_);
  layout_play_->addSpacerItem(new QSpacerItem(20, 20, QSizePolicy::Expanding, QSizePolicy::Expanding));

  labels_play_ << label_filetype_title_
               << label_length_title_
               << label_samplerate_title_
               << label_bitdepth_title_
               << label_bitrate_title_;

  labels_play_data_ << label_filetype_
                    << label_length_
                    << label_samplerate_
                    << label_bitdepth_
                    << label_bitrate_;

  labels_play_all_ = labels_play_ + labels_play_data_;

  textedit_play_ << textedit_play_lyrics_;

  QObject::connect(widget_album_, &ContextAlbum::FadeStopFinished, this, &ContextView::FadeStopFinished);

  // The timer is scheduled for when the next line starts, so it needs to be precise for the line to be highlighted on time.
  timer_synced_lyrics_->setSingleShot(true);
  timer_synced_lyrics_->setTimerType(Qt::PreciseTimer);
  QObject::connect(timer_synced_lyrics_, &QTimer::timeout, this, &ContextView::UpdateSyncedLyricsPosition);

}

void ContextView::Init(CollectionView *collectionview, AlbumCoverChoiceController *album_cover_choice_controller, SharedPtr<Player> player, SharedPtr<LyricsProviders> lyrics_providers) {

  collectionview_ = collectionview;
  album_cover_choice_controller_ = album_cover_choice_controller;
  player_ = player;

  widget_album_->Init(album_cover_choice_controller_);
  lyrics_fetcher_ = new LyricsFetcher(lyrics_providers, this);

  QObject::connect(collectionview_, &CollectionView::TotalSongCountUpdated_, this, &ContextView::UpdateNoSong);
  QObject::connect(collectionview_, &CollectionView::TotalArtistCountUpdated_, this, &ContextView::UpdateNoSong);
  QObject::connect(collectionview_, &CollectionView::TotalAlbumCountUpdated_, this, &ContextView::UpdateNoSong);
  QObject::connect(lyrics_fetcher_, &LyricsFetcher::LyricsFetched, this, &ContextView::UpdateLyrics);

  AddActions();

}

void ContextView::SetExpandedLyrics(const bool expanded) {

  if (expanded_lyrics_ == expanded) return;
  expanded_lyrics_ = expanded;
  CancelLyricsClick();

  // Keep the existing document and any in-flight lookup or conversion.
  SetExpandedLayout(expanded);
  widget_album_->setVisible(expanded || !song_playing_.is_valid() || action_show_album_->isChecked());
  label_stop_summary_->setVisible(!expanded);
  UpdateTechnicalDataVisibility();

  if (song_playing_.is_valid() && !action_show_lyrics_->isChecked()) {
    // Hiding the editor leaves its document available for a pending romanization.
    // A song or settings change invalidates it in SetLyricsText().
    if (!expanded) {
      timer_synced_lyrics_->stop();
      textedit_play_lyrics_->hide();
    }
    else if (!textedit_play_lyrics_->document()->isEmpty() || !synced_lyrics_lines_.isEmpty()) {
      textedit_play_lyrics_->show();
      if (!synced_lyrics_lines_.isEmpty()) UpdateSyncedLyricsPosition();
    }
    else {
      SetLyricsText();
      SearchLyrics();
    }
  }
  UpdateLyricsStatus();
  // Recenter after reflow even if playback is paused on the same line.
  ScrollToSyncedLyricsLine(synced_lyrics_line_);

}

QAbstractScrollArea *ContextView::LyricsScrollArea() const {

  if (expanded_lyrics_) return textedit_play_lyrics_;
  return scrollarea_;

}

void ContextView::SetExpandedLayout(const bool expanded) {

  lyrics_scroll_animation_->stop();
  lyrics_scroll_animation_->setTargetObject(LyricsScrollArea()->verticalScrollBar());
  scrollarea_->setVerticalScrollBarPolicy(expanded ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
  textedit_top_->setWordWrapMode(expanded ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::WordWrap);
  textedit_top_->setVerticalScrollBarPolicy(expanded ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
  textedit_play_lyrics_->setVerticalScrollBarPolicy(expanded ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
  textedit_play_lyrics_->setSizePolicy(QSizePolicy::Preferred, expanded ? QSizePolicy::Ignored : QSizePolicy::Minimum);
  layout_play_->setStretchFactor(textedit_play_lyrics_, expanded ? 1 : 0);
  layout_scrollarea_->setStretchFactor(widget_stacked_, expanded ? 1 : 0);
  UpdateFonts();

  if (expanded) {
    // Keep both columns inside the artwork background, moving only layout items.
    layout_scrollarea_->removeWidget(widget_album_);
    layout_scrollarea_->removeWidget(textedit_top_);
    layout_metadata_ = new QBoxLayout(QBoxLayout::TopToBottom);
    layout_metadata_->addWidget(widget_album_);
    layout_metadata_->addWidget(textedit_top_, 1);
    layout_metadata_->setSpacing(12);
    layout_scrollarea_->insertLayout(0, layout_metadata_);
    spacer_scrollarea_->changeSize(0, 0, QSizePolicy::Fixed, QSizePolicy::Fixed);
    textedit_top_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    UpdateExpandedLayout();
  }
  else {
    delete layout_metadata_;
    layout_metadata_ = nullptr;
    widget_album_->setMinimumSize(0, 0);
    widget_album_->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    textedit_top_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    layout_scrollarea_->setDirection(QBoxLayout::TopToBottom);
    layout_scrollarea_->setContentsMargins(15, 15, 15, 15);
    layout_scrollarea_->setSpacing(-1);
    layout_scrollarea_->insertWidget(0, textedit_top_);
    layout_scrollarea_->insertWidget(1, widget_album_);
    spacer_scrollarea_->changeSize(20, 20, QSizePolicy::Expanding, QSizePolicy::Expanding);
    textedit_top_->verticalScrollBar()->setValue(0);
    textedit_play_lyrics_->verticalScrollBar()->setValue(0);
  }

}

void ContextView::UpdateExpandedLayout() {

  // A compact header leaves more room for reading on narrow or short windows.
  constexpr int kMaxLyricsWidth = 720;
  const bool compact = width() < 680 || height() < 360;
  const int padding = compact ? 12 : std::clamp(height() / 16, 20, 56);
  const int gap = compact ? 12 : std::clamp(width() / 20, 32, 64);
  const int cover = compact ? std::clamp(height() / 5, 64, 96) : std::min({width() / 3, height() - 2 * padding - 120, 344});
  const int content_width = kMaxLyricsWidth + (compact ? 0 : cover + gap);
  const int margin = std::max(padding, (width() - content_width) / 2);
  layout_scrollarea_->setContentsMargins(margin, padding, margin, padding);
  layout_scrollarea_->setSpacing(gap);
  layout_scrollarea_->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  layout_metadata_->setDirection(compact ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
  widget_album_->setFixedSize(cover, cover);

}

void ContextView::resizeEvent(QResizeEvent *e) {

  QWidget::resizeEvent(e);
  if (expanded_lyrics_) {
    UpdateExpandedLayout();
    ScrollToSyncedLyricsLine(synced_lyrics_line_);
  }

}

void ContextView::UpdateTechnicalDataVisibility() {

  const bool visible = !expanded_lyrics_ && song_playing_.is_valid() && action_show_data_->isChecked();
  widget_play_data_->setVisible(visible);
  const int spacing = visible ? 20 : 0;
  spacer_play_data_->changeSize(spacing, spacing, QSizePolicy::Fixed);
  layout_play_->invalidate();

}

void ContextView::UpdateLyricsStatus() {

  const bool missing = expanded_lyrics_ && song_playing_.is_valid() && textedit_play_lyrics_->isHidden();
  label_lyrics_status_->setVisible(missing);
  if (missing) label_lyrics_status_->setText(lyrics_id_ == -1 ? tr("No lyrics available.") : tr("Searching for lyrics..."));

}

void ContextView::showEvent(QShowEvent *e) {

  QWidget::showEvent(e);

  // The active line was not updated while hidden.
  if (!synced_lyrics_lines_.isEmpty()) {
    UpdateSyncedLyricsPosition();
  }

}

void ContextView::hideEvent(QHideEvent *e) {

  FinishSyncedLyricsTransition(textedit_play_lyrics_);
  lyrics_scroll_animation_->stop();
  timer_synced_lyrics_->stop();

  QWidget::hideEvent(e);

}

void ContextView::dragEnterEvent(QDragEnterEvent *e) {

  if (song_playing_.is_valid() && AlbumCoverChoiceController::CanAcceptDrag(e)) {
    e->acceptProposedAction();
  }

  QWidget::dragEnterEvent(e);

}

void ContextView::dropEvent(QDropEvent *e) {

  if (song_playing_.is_valid()) {
    album_cover_choice_controller_->SaveCover(&song_playing_, e);
  }

  QWidget::dropEvent(e);

}

void ContextView::ActionEditLyrics() {

  if (song_playing_.is_valid()) {
    Q_EMIT EditLyrics(song_playing_);
  }

}

void ContextView::contextMenuEvent(QContextMenuEvent *e) {

  if (menu_options_ && widget_stacked_->currentWidget() == widget_stop_) {
    menu_options_->popup(mapToGlobal(e->pos()));
  }
  // The lyrics of the playing song can be edited when the song can be edited.
  else if (menu_playing_ && song_playing_.is_valid() && song_playing_.IsEditable()) {
    menu_playing_->popup(mapToGlobal(e->pos()));
  }
  else {
    QWidget::contextMenuEvent(e);
  }

}

void ContextView::LyricsContextMenu(const QPoint pos) {

  QMenu *menu = textedit_play_lyrics_->createStandardContextMenu(pos);
  menu->setAttribute(Qt::WA_DeleteOnClose);

  // The position is in the coordinates of the viewport, like the mouse events.
  const std::optional<qsizetype> line = SyncedLyricsLineAt(pos);
  if (line && SyncedLyricsSeekPosition(*line)) {
    action_seek_to_line_ = new QAction(IconLoader::Load(u"media-playback-start"_s), tr("Seek to line"), menu);
    QObject::connect(action_seek_to_line_, &QAction::triggered, this, [this, line]() { SeekToSyncedLyricsLine(*line); });
    QAction *first_action = menu->actions().value(0);
    menu->insertAction(first_action, action_seek_to_line_);
    menu->insertSeparator(first_action);
  }

  if (action_edit_lyrics_ && song_playing_.is_valid() && song_playing_.IsEditable()) {
    menu->addSeparator();
    menu->addAction(action_edit_lyrics_);
  }

  // Lyrics display mode menu.
  menu->addSeparator();

  QMenu *mode_menu = menu->addMenu(tr("Lyrics Display Mode"));
  QActionGroup *mode_group = new QActionGroup(mode_menu);
  mode_group->setExclusive(true);

  QAction *original_action = mode_menu->addAction(tr("Original"));
  QAction *romaji_action = mode_menu->addAction(tr("Romaji"));
  QAction *both_action = mode_menu->addAction(tr("Original + Romaji"));

  original_action->setCheckable(true);
  romaji_action->setCheckable(true);
  both_action->setCheckable(true);

  original_action->setData(
      static_cast<int>(LyricsDisplayMode::Original));
  romaji_action->setData(
      static_cast<int>(LyricsDisplayMode::Romaji));
  both_action->setData(
      static_cast<int>(LyricsDisplayMode::Both));

  mode_group->addAction(original_action);
  mode_group->addAction(romaji_action);
  mode_group->addAction(both_action);

  original_action->setChecked(
      lyrics_display_mode_ == LyricsDisplayMode::Original);
  romaji_action->setChecked(
      lyrics_display_mode_ == LyricsDisplayMode::Romaji);
  both_action->setChecked(
      lyrics_display_mode_ == LyricsDisplayMode::Both);

  QObject::connect(
      mode_group, &QActionGroup::triggered,
      this, [this](QAction *action) {

        const auto mode = static_cast<LyricsDisplayMode>(action->data().toInt());
        if (mode == lyrics_display_mode_) return;
        lyrics_display_mode_ = mode;

        Settings s;
        s.beginGroup(ContextSettings::kSettingsGroup);
        s.setValue(
            ContextSettings::kLyricsDisplayMode,
            static_cast<int>(lyrics_display_mode_)
        );
        s.endGroup();

        synced_lyrics_shown_.clear();
        if (song_playing_.is_valid()) SetLyricsText();
      }
  );

  menu->addSeparator();
  QAction *dynamic_settings_action = menu->addAction(tr("Dynamic Lyrics Settings..."));
  QObject::connect(dynamic_settings_action, &QAction::triggered, this, [this]() {
    DynamicLyricsOptions options;
    {
      Settings settings;
      settings.beginGroup(ContextSettings::kSettingsGroup);
      options.Load(settings);
      settings.endGroup();
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Dynamic Lyrics Settings"));
    QFormLayout form(&dialog);
    const auto add_spin = [&dialog, &form](const QString &label, const int minimum, const int maximum,
                                          const int value, const QString &suffix, const int step) {
      QSpinBox *spin = new QSpinBox(&dialog);
      spin->setRange(minimum, maximum);
      spin->setSingleStep(step);
      spin->setSuffix(suffix);
      spin->setValue(value);
      form.addRow(label, spin);
      return spin;
    };

    QSpinBox *font_size = add_spin(tr("Lyrics font size:"), 8, 22, options.font_size, tr(" pt"), 1);
    QSpinBox *opacity = add_spin(tr("Inactive lyrics opacity:"), 20, 100, options.opacity, u"%"_s, 5);
    QSpinBox *spacing = add_spin(tr("Lyrics spacing:"), 0, 20, options.spacing, tr(" px"), 1);
    QCheckBox *auto_scroll = new QCheckBox(tr("Enable auto-scrolling"), &dialog);
    auto_scroll->setChecked(options.auto_scroll);
    form.addRow(auto_scroll);
    QCheckBox *animate = new QCheckBox(tr("Enable animated text transitions"), &dialog);
    animate->setChecked(options.animate);
    form.addRow(animate);
    QSpinBox *duration = add_spin(tr("Scroll animation duration:"), 100, 1000, options.scroll_duration, tr(" ms"), 50);
    duration->setEnabled(auto_scroll->isChecked());
    QObject::connect(auto_scroll, &QCheckBox::toggled, duration, &QWidget::setEnabled);

    QCheckBox *background = new QCheckBox(tr("Enable dynamic album background"), &dialog);
    background->setChecked(options.background.enabled);
    form.addRow(background);
    QSpinBox *blur = add_spin(tr("Background blur intensity:"), 0, 64, options.background.blur, QString(), 1);
    QSpinBox *dimming = add_spin(tr("Background dimming intensity:"), 0, 100, options.background.dimming, u"%"_s, 5);
    QCheckBox *crossfade = new QCheckBox(tr("Enable background crossfade"), &dialog);
    crossfade->setChecked(options.background.crossfade);
    form.addRow(crossfade);
    for (QWidget *control : QList<QWidget*>{blur, dimming, crossfade}) {
      control->setEnabled(background->isChecked());
      QObject::connect(background, &QCheckBox::toggled, control, &QWidget::setEnabled);
    }

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel |
                                                   QDialogButtonBox::RestoreDefaults, &dialog);
    form.addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog, [=]() {
      const DynamicLyricsOptions defaults;
      font_size->setValue(defaults.font_size);
      opacity->setValue(defaults.opacity);
      spacing->setValue(defaults.spacing);
      auto_scroll->setChecked(defaults.auto_scroll);
      animate->setChecked(defaults.animate);
      duration->setValue(defaults.scroll_duration);
      background->setChecked(defaults.background.enabled);
      blur->setValue(defaults.background.blur);
      dimming->setValue(defaults.background.dimming);
      crossfade->setChecked(defaults.background.crossfade);
    });

    if (dialog.exec() != QDialog::Accepted) return;
    const DynamicLyricsOptions saved = options;
    options.font_size = font_size->value();
    options.opacity = opacity->value();
    options.spacing = spacing->value();
    options.auto_scroll = auto_scroll->isChecked();
    options.animate = animate->isChecked();
    options.scroll_duration = duration->value();
    const bool text_options_changed = options != saved;
    options.background = {background->isChecked(), blur->value(), dimming->value(), crossfade->isChecked()};
    {
      Settings settings;
      settings.beginGroup(ContextSettings::kSettingsGroup);
      options.Save(settings);
      settings.endGroup();
    }
    if (text_options_changed) ReloadSettings();
    else scrollarea_->SetOptions(options.background);
  });

  menu->popup(textedit_play_lyrics_->viewport()->mapToGlobal(pos));

}

void ContextView::AddActions() {

  action_show_album_ = new QAction(tr("Show album cover"), this);
  action_show_album_->setCheckable(true);
  action_show_album_->setChecked(true);

  action_show_data_ = new QAction(tr("Show song technical data"), this);
  action_show_data_->setCheckable(true);
  action_show_data_->setChecked(true);

  action_show_lyrics_ = new QAction(tr("Show song lyrics"), this);
  action_show_lyrics_->setCheckable(true);
  action_show_lyrics_->setChecked(true);

  action_search_lyrics_ = new QAction(tr("Automatically search for song lyrics"), this);
  action_search_lyrics_->setCheckable(true);
  action_search_lyrics_->setChecked(true);

  menu_options_->addAction(action_show_album_);
  menu_options_->addAction(action_show_data_);
  menu_options_->addAction(action_show_lyrics_);
  menu_options_->addAction(action_search_lyrics_);
  menu_options_->addSeparator();

  action_edit_lyrics_ = new QAction(IconLoader::Load(u"view-media-lyrics"_s), tr("Edit lyrics..."), this);
  menu_playing_->addAction(action_edit_lyrics_);
  QObject::connect(action_edit_lyrics_, &QAction::triggered, this, &ContextView::ActionEditLyrics);

  ReloadSettings();

  QObject::connect(action_show_album_, &QAction::triggered, this, &ContextView::ActionShowAlbum);
  QObject::connect(action_show_data_, &QAction::triggered, this, &ContextView::ActionShowData);
  QObject::connect(action_show_lyrics_, &QAction::triggered, this, &ContextView::ActionShowLyrics);
  QObject::connect(action_search_lyrics_, &QAction::triggered, this, &ContextView::ActionSearchLyrics);

}

void ContextView::ReloadSettings() {

  QString default_font;
  if (QFontDatabase::families().contains(QLatin1String(ContextSettings::kDefaultFontFamily))) {
    default_font = QLatin1String(ContextSettings::kDefaultFontFamily);
  }
  else {
    default_font = font().family();
  }

  Settings s;
  s.beginGroup(ContextSettings::kSettingsGroup);
  const int saved_lyrics_mode = s.value(
      ContextSettings::kLyricsDisplayMode,
      static_cast<int>(LyricsDisplayMode::Romaji)
  ).toInt();

  const auto new_lyrics_mode =
      static_cast<LyricsDisplayMode>(
          std::clamp(saved_lyrics_mode, 0, 2)
      );

  if (lyrics_display_mode_ != new_lyrics_mode) {
    lyrics_display_mode_ = new_lyrics_mode;
    synced_lyrics_shown_.clear();
  }
  title_fmt_ = s.value(ContextSettings::kSettingsTitleFmt, QLatin1String(ContextSettings::kDefaultTitleFmt)).toString();
  summary_fmt_ = s.value(ContextSettings::kSettingsSummaryFmt, QLatin1String(ContextSettings::kDefaultSummaryFmt)).toString();
  action_show_album_->setChecked(s.value(ContextSettings::kAlbum, ContextSettings::kDefaultAlbum).toBool());
  action_show_data_->setChecked(s.value(ContextSettings::kTechnicalData, ContextSettings::kDefaultTechnicalData).toBool());
  action_show_lyrics_->setChecked(s.value(ContextSettings::kSongLyrics, ContextSettings::kDefaultSongLyrics).toBool());
  action_search_lyrics_->setChecked(s.value(ContextSettings::kSearchLyrics, ContextSettings::kDefaultSearchLyrics).toBool());
  synced_lyrics_enabled_ = s.value(ContextSettings::kSyncedLyrics, ContextSettings::kDefaultSyncedLyrics).toBool();
  synced_lyrics_click_to_seek_ = s.value(ContextSettings::kSyncedLyricsClickToSeek, ContextSettings::kDefaultSyncedLyricsClickToSeek).toBool();
  // Font sizes which are not positive, for example from an edited configuration file, fall back to the defaults.
  qreal font_size_headline = s.value(ContextSettings::kFontSizeHeadline, ContextSettings::kDefaultFontSizeHeadline).toReal();
  if (font_size_headline <= 0) font_size_headline = ContextSettings::kDefaultFontSizeHeadline;
  qreal font_size_normal = s.value(ContextSettings::kFontSizeNormal, font().pointSizeF()).toReal();
  if (font_size_normal <= 0) font_size_normal = font().pointSizeF();
  font_headline_.setFamily(s.value(ContextSettings::kFontHeadline, default_font).toString());
  font_headline_.setPointSizeF(font_size_headline);
  font_nosong_.setFamily(font_headline_.family());
  font_nosong_.setPointSizeF(font_headline_.pointSizeF() * 1.6F);
  // Start from the widget font, so it is used as it is when there is no valid point size, a size from earlier settings is not kept.
  font_normal_ = font();
  font_normal_.setFamily(s.value(ContextSettings::kFontNormal, default_font).toString());
  // The default font can have a pixel size instead of a point size, then the point size is not positive either.
  if (font_size_normal > 0) font_normal_.setPointSizeF(font_size_normal);
  synced_lyrics_bold_ = s.value(ContextSettings::kSyncedLyricsBold, ContextSettings::kDefaultSyncedLyricsBold).toBool();
  synced_lyrics_italic_ = s.value(ContextSettings::kSyncedLyricsItalic, ContextSettings::kDefaultSyncedLyricsItalic).toBool();
  synced_lyrics_color_ = s.value(ContextSettings::kSyncedLyricsSystemColor, ContextSettings::kDefaultSyncedLyricsSystemColor).toBool()
                            ? QColor() : s.value(ContextSettings::kSyncedLyricsColor).value<QColor>();
  DynamicLyricsOptions dynamic_options;
  dynamic_options.Load(s);
  s.endGroup();

  // Finish old animations before applying new settings, including when paused.
  FinishSyncedLyricsTransition(textedit_play_lyrics_);
  lyrics_scroll_animation_->stop();
  dynamic_options.ApplyTo(textedit_play_lyrics_);
  scrollarea_->SetOptions(dynamic_options.background);
  lyrics_scroll_animation_->setDuration(dynamic_options.scroll_duration);
  UpdateFonts();

  // Reformat the existing synchronized blocks in place. Do not replace lyrics,
  // invalidate a pending romanization, or introduce new timestamp blocks.
  if (!synced_lyrics_lines_.isEmpty()) {
    const QTextCharFormat inactive_format = InactiveSyncedLyricsFormat(textedit_play_lyrics_);
    QTextDocument *document = textedit_play_lyrics_->document();
    QTextCursor batch(document);
    batch.beginEditBlock();
    for (qsizetype i = 0; i < synced_lyrics_lines_.size(); ++i) {
      const QTextBlock block = document->findBlockByNumber(static_cast<int>(i));
      if (!block.isValid()) break;
      QTextCursor cursor(block);
      QTextBlockFormat block_format = block.blockFormat();
      block_format.setBottomMargin(dynamic_options.spacing);
      cursor.setBlockFormat(block_format);
      if (block.length() > 1) {
        cursor.setPosition(block.position() + block.length() - 1, QTextCursor::KeepAnchor);
        cursor.setCharFormat(inactive_format);
      }
    }
    batch.endEditBlock();
    textedit_play_lyrics_->updateGeometry();
  }
  SetSyncedLyricsLineFormat(synced_lyrics_line_, true);

  if (widget_stacked_->currentWidget() == widget_stop_) {
    NoSong();
  }
  else {
    SetSong();
    // The changed settings can leave the song without lyrics to show, for example when synchronized lyrics are disabled.
    SearchLyrics();
  }

}

void ContextView::Playing() {

  // Reschedule right away when playback resumes, the timer is stopped while paused.
  // Deferred, the player emits Playing() before its state is updated, so it would still be paused here.
  if (!synced_lyrics_lines_.isEmpty()) {
    timer_synced_lyrics_->start(0);
  }

}

void ContextView::Paused() {

  // The position does not change while paused, Playing() reschedules when playback resumes.
  timer_synced_lyrics_->stop();

}

void ContextView::Stopped() {

  StopSyncedLyricsTransition(textedit_play_lyrics_);
  lyrics_scroll_animation_->stop();
  ++lyrics_render_generation_;
  CancelLyricsClick();
  DisableSeekToLine();

  song_playing_ = Song();
  widget_album_->set_song_playing(song_playing_);
  song_prev_ = Song();
  lyrics_.clear();
  synced_lyrics_.clear();
  fetched_lyrics_.clear();
  fetched_synced_lyrics_.clear();
  fetched_lyrics_provider_.clear();
  synced_lyrics_shown_.clear();
  synced_lyrics_lines_.clear();
  synced_lyrics_line_ = -1;
  timer_synced_lyrics_->stop();
  // Ignore a pending lyrics search, so a late result does not show lyrics or restart the timer with no song playing.
  lyrics_id_ = -1;
  image_original_ = QImage();
  scrollarea_->SetArtwork(QImage());
  widget_album_->SetImage();

}

void ContextView::Seeked(const qint64 microseconds) {

  // Update the active line right away from the seek position, seeking is asynchronous, so the engine can still report the position before seeking.
  if (!synced_lyrics_lines_.isEmpty()) {
    UpdateSyncedLyricsLine(microseconds / 1000 + synced_lyrics_offset_msec_);
  }

}

void ContextView::SongChanged(const Song &song) {

  if (song != song_playing_) scrollarea_->AwaitArtwork();

  // Changed lyrics, for example from editing the tags of the playing song, need a full update to be shown.
  if (widget_stacked_->currentWidget() == widget_play_ && song_playing_.is_valid() && song == song_playing_ && song.title() == song_playing_.title() && song.album() == song_playing_.album() && song.artist() == song_playing_.artist() && song.lyrics() == song_playing_.lyrics() && song.synced_lyrics() == song_playing_.synced_lyrics()) {
    UpdateSong(song);
  }
  else {
    CancelLyricsClick();
    DisableSeekToLine();
    // A pending conversion belongs to the previous song, even if the lyrics match.
    StopSyncedLyricsTransition(textedit_play_lyrics_);
    lyrics_scroll_animation_->stop();
    ++lyrics_render_generation_;
    synced_lyrics_shown_.clear();
    song_prev_ = song_playing_;
    song_playing_ = song;
    widget_album_->set_song_playing(song_playing_);
    lyrics_ = song.lyrics();
    synced_lyrics_ = song.synced_lyrics();
    fetched_lyrics_.clear();
    fetched_synced_lyrics_.clear();
    fetched_lyrics_provider_.clear();
    lyrics_id_ = -1;
    lyrics_tried_ = false;
    SetSong();
  }

  SearchLyrics();

}

void ContextView::SearchLyrics() {

  // Synchronized lyrics from the tags are only enough when they are valid LRC and shown, otherwise search for plain lyrics.
  // synced_lyrics_lines_ is only set by SetLyricsText() under those conditions.
  const bool have_lyrics = !lyrics_.isEmpty() || !synced_lyrics_lines_.isEmpty();
  if (!have_lyrics && (expanded_lyrics_ || action_show_lyrics_->isChecked()) && action_search_lyrics_->isChecked() && !song_playing_.artist().isEmpty() && !song_playing_.title().isEmpty() && !lyrics_tried_ && lyrics_id_ == -1) {
    lyrics_fetcher_->Clear();
    lyrics_tried_ = true;
    lyrics_id_ = static_cast<qint64>(lyrics_fetcher_->Search(song_playing_.effective_albumartist(), song_playing_.artist(), song_playing_.album(), song_playing_.title(), song_playing_.length_nanosec() / kNsecPerSec));
  }
  UpdateLyricsStatus();

}

void ContextView::FadeStopFinished() {

  // A song can start while fading to the stopped cover, before its own cover is loaded, the song is still shown then.
  if (song_playing_.is_valid()) return;

  widget_stacked_->setCurrentWidget(widget_stop_);
  NoSong();
  ResetSong();
  widget_stacked_->updateGeometry();

}

QString ContextView::DataLabelText(const int value, const QString &suffix) {
  return value <= 0 ? QString() : (QString::number(value) + QLatin1Char(' ') + suffix);
}

void ContextView::SetDataLabel(QLabel *title_label, QLabel *label, const QString &text) {

  // The title and value are hidden together when there is no value.
  if (text.isEmpty()) {
    title_label->hide();
    label->hide();
    label->clear();
  }
  else {
    title_label->show();
    label->show();
    label->setText(text);
  }

}

void ContextView::UpdateNoSong() {
  if (widget_stacked_->currentWidget() == widget_stop_) NoSong();
}

void ContextView::NoSong() {

  widget_album_->show();

  textedit_top_->setFont(font_nosong_);
  textedit_top_->SetText(tr("No song playing"));

  QString html;
  if (collectionview_->TotalSongs() == 1) html += tr("%1 song").arg(collectionview_->TotalSongs());
  else html += tr("%1 songs").arg(collectionview_->TotalSongs());
  html += "<br />"_L1;

  if (collectionview_->TotalArtists() == 1) html += tr("%1 artist").arg(collectionview_->TotalArtists());
  else html += tr("%1 artists").arg(collectionview_->TotalArtists());
  html += "<br />"_L1;

  if (collectionview_->TotalAlbums() == 1) html += tr("%1 album").arg(collectionview_->TotalAlbums());
  else html += tr("%1 albums").arg(collectionview_->TotalAlbums());
  html += "<br />"_L1;

  label_stop_summary_->setFont(font_normal_);
  label_stop_summary_->setText(html);

}

void ContextView::UpdateFonts() {

  for (QLabel *l : std::as_const(labels_play_all_)) {
    l->setFont(font_normal_);
  }
  QFont lyrics_font = font_normal_;
  const int size = DynamicLyricsOption(textedit_play_lyrics_, kDynamicFontSizeKey, kDynamicLyricsFontSize).toInt();
  lyrics_font.setPointSize(expanded_lyrics_ ? size + 3 : size);
  for (QTextEdit *e : std::as_const(textedit_play_)) {
    e->setFont(e == textedit_play_lyrics_ ? lyrics_font : font_normal_);
  }
  textedit_play_lyrics_->document()->setDefaultFont(lyrics_font);
  textedit_play_lyrics_->updateGeometry();

}

void ContextView::SetSong() {

  textedit_top_->setFont(font_headline_);
  textedit_top_->SetText(QStringLiteral("<b>%1</b><br />%2").arg(Utilities::ReplaceMessage(title_fmt_, song_playing_, u"<br />"_s, true), Utilities::ReplaceMessage(summary_fmt_, song_playing_, u"<br />"_s, true)));

  label_stop_summary_->clear();

  const bool show_album = expanded_lyrics_ || action_show_album_->isChecked();
  const bool widget_album_changed = !song_prev_.is_valid() || show_album != widget_album_->isVisibleTo(this);
  widget_album_->setVisible(show_album);
  if (widget_album_changed) Q_EMIT AlbumEnabledChanged();

  UpdateTechnicalDataVisibility();
  if (action_show_data_->isChecked()) {
    SetDataLabel(label_filetype_title_, label_filetype_, song_playing_.TextForFiletype());
    SetDataLabel(label_length_title_, label_length_, song_playing_.length_nanosec() <= 0 ? QString() : Utilities::PrettyTimeNanosec(song_playing_.length_nanosec()));
    SetDataLabel(label_samplerate_title_, label_samplerate_, DataLabelText(song_playing_.samplerate(), u"Hz"_s));
    SetDataLabel(label_bitdepth_title_, label_bitdepth_, DataLabelText(song_playing_.bitdepth(), u"Bit"_s));
    SetDataLabel(label_bitrate_title_, label_bitrate_, DataLabelText(song_playing_.bitrate(), tr("kbps")));
  }
  else {
    label_filetype_->clear();
    label_length_->clear();
    label_samplerate_->clear();
    label_bitdepth_->clear();
    label_bitrate_->clear();
  }

  SetLyricsText();

  widget_stacked_->setCurrentWidget(widget_play_);
  widget_stacked_->updateGeometry();

}

void ContextView::UpdateSong(const Song &song) {

  const QString top_text = QStringLiteral("<b>%1</b><br />%2").arg(Utilities::ReplaceMessage(title_fmt_, song, u"<br />"_s, true), Utilities::ReplaceMessage(summary_fmt_, song, u"<br />"_s, true));
  if (top_text != textedit_top_->Text()) {
    textedit_top_->SetText(top_text);
  }

  if (action_show_data_->isChecked()) {
    if (song.filetype() != song_playing_.filetype()) {
      SetDataLabel(label_filetype_title_, label_filetype_, song.TextForFiletype());
    }
    if (song.length_nanosec() != song_playing_.length_nanosec()) {
      SetDataLabel(label_length_title_, label_length_, song.length_nanosec() <= 0 ? QString() : Utilities::PrettyTimeNanosec(song.length_nanosec()));
    }
    if (song.samplerate() != song_playing_.samplerate()) {
      SetDataLabel(label_samplerate_title_, label_samplerate_, DataLabelText(song.samplerate(), u"Hz"_s));
    }
    if (song.bitdepth() != song_playing_.bitdepth()) {
      SetDataLabel(label_bitdepth_title_, label_bitdepth_, DataLabelText(song.bitdepth(), u"Bit"_s));
    }
    if (song.bitrate() != song_playing_.bitrate()) {
      SetDataLabel(label_bitrate_title_, label_bitrate_, DataLabelText(song.bitrate(), tr("kbps")));
    }
  }

  song_playing_ = song;
  widget_album_->set_song_playing(song_playing_);

  widget_stacked_->updateGeometry();

}

void ContextView::ResetSong() {

  StopSyncedLyricsTransition(textedit_play_lyrics_);
  lyrics_scroll_animation_->stop();
  ++lyrics_render_generation_;

  for (QLabel *l : std::as_const(labels_play_data_)) {
    l->clear();
  }

  for (QTextEdit *l : std::as_const(textedit_play_)) {
    l->clear();
  }

  widget_play_data_->hide();
  textedit_play_lyrics_->hide();
  timer_synced_lyrics_->stop();

}

void ContextView::UpdateLyrics(const quint64 id, const LyricsSearchResult &result) {

  if (static_cast<qint64>(id) != lyrics_id_) return;

  // Fetched lyrics are kept apart from the lyrics from the tags, so the tags are still used if the settings change.
  if (result.lyrics.isEmpty() && result.synced_lyrics.isEmpty()) {
    fetched_lyrics_ = "No lyrics found.\n"_L1;
    fetched_synced_lyrics_.clear();
    fetched_lyrics_provider_.clear();
  }
  else {
    fetched_lyrics_ = result.lyrics;
    fetched_synced_lyrics_ = result.synced_lyrics;
    fetched_lyrics_provider_ = result.provider;
    // Save the lyrics the song does not have yet, to the tags or the database depending on the collection settings.
    if (song_playing_.is_local_collection_song()) {
      Q_EMIT SaveLyrics(song_playing_, song_playing_.lyrics().isEmpty() ? result.lyrics : QString(), song_playing_.synced_lyrics().isEmpty() ? result.synced_lyrics : QString());
    }
  }
  lyrics_id_ = -1;

  SetLyricsText();
  UpdateLyricsStatus();

}

void ContextView::SetLyricsText() {

  if (!expanded_lyrics_ && !action_show_lyrics_->isChecked()) {
    StopSyncedLyricsTransition(textedit_play_lyrics_);
    lyrics_scroll_animation_->stop();
    ++lyrics_render_generation_;
    DisableSeekToLine();
    synced_lyrics_lines_.clear();
    synced_lyrics_line_ = -1;
    synced_lyrics_shown_.clear();
    timer_synced_lyrics_->stop();
    textedit_play_lyrics_->Clear();
    textedit_play_lyrics_->hide();
    return;
  }

  // Prefer synchronized lyrics from the tags over fetched ones, and fall back to plain lyrics if they are disabled or not valid LRC.
  const Utilities::LRCLines *lrc_lines = nullptr;
  QString synced_lyrics;
  QString synced_lyrics_provider;
  if (synced_lyrics_enabled_) {
    const std::optional<Utilities::LRCLines> &tag_lrc_lines = ParseSyncedLyrics(&parsed_tag_synced_lyrics_, synced_lyrics_);
    if (tag_lrc_lines.has_value() && !tag_lrc_lines->isEmpty()) {
      lrc_lines = &*tag_lrc_lines;
      synced_lyrics = synced_lyrics_;
      // Lyrics from the tags of a CUE track are for the whole media file, while the position is relative to the start of the track.
      synced_lyrics_offset_msec_ = song_playing_.beginning_nanosec() / kNsecPerMsec;
    }
    else {
      const std::optional<Utilities::LRCLines> &fetched_lrc_lines = ParseSyncedLyrics(&parsed_fetched_synced_lyrics_, fetched_synced_lyrics_);
      if (fetched_lrc_lines.has_value() && !fetched_lrc_lines->isEmpty()) {
        lrc_lines = &*fetched_lrc_lines;
        synced_lyrics = fetched_synced_lyrics_;
        synced_lyrics_provider = fetched_lyrics_provider_;
        // Fetched lyrics are for the track itself.
        synced_lyrics_offset_msec_ = 0;
      }
    }
  }

  if (lrc_lines) {
    // Only replace the text if the lyrics changed, so a selection in the lyrics is kept.
    const QString synced_lyrics_shown = synced_lyrics + u'\n' + synced_lyrics_provider;
    if (synced_lyrics_shown != synced_lyrics_shown_ || textedit_play_lyrics_->isHidden()) {
      synced_lyrics_shown_ = synced_lyrics_shown;
      synced_lyrics_lines_ = *lrc_lines;
      synced_lyrics_line_ = -1;
      SetSyncedLyricsText(synced_lyrics_provider);
      textedit_play_lyrics_->show();
    }
    UpdateSyncedLyricsPosition();
    return;
  }

  StopSyncedLyricsTransition(textedit_play_lyrics_);
  lyrics_scroll_animation_->stop();
  const quint64 render_generation = ++lyrics_render_generation_;

  DisableSeekToLine();
  synced_lyrics_lines_.clear();
  synced_lyrics_line_ = -1;
  synced_lyrics_shown_.clear();
  timer_synced_lyrics_->stop();

  QString text;
  QString footer;
  if (!lyrics_.isEmpty()) {
    text = lyrics_;
  }
  else if (!fetched_lyrics_.isEmpty()) {
    text = fetched_lyrics_;
    if (!fetched_lyrics_provider_.isEmpty()) {
      footer = "\n\n(Lyrics from "_L1 + fetched_lyrics_provider_ + ")\n"_L1;
    }
  }

  if (text.isEmpty()) {
    textedit_play_lyrics_->Clear();
    textedit_play_lyrics_->hide();
    return;
  }

  // Lyrics are plain text, rich text detection would render lyrics starting with something like a tag as HTML.
  textedit_play_lyrics_->SetPlainText(text + footer);
  textedit_play_lyrics_->show();

  if (lyrics_display_mode_ == LyricsDisplayMode::Original) return;

  // Use the same newline convention for the original and converted lyrics.
  text.replace(u"\r\n"_s, u"\n"_s);
  text.replace(u'\r', u'\n');
  text.replace(QChar(QChar::LineSeparator), u'\n');
  text.replace(QChar(QChar::ParagraphSeparator), u'\n');

  const auto display_mode = lyrics_display_mode_;
  const QString original_text = text;
  const QString displayed_text = textedit_play_lyrics_->toPlainText();
  const Song song_snapshot = song_playing_;

  LyricsRomanizer::Convert(this, original_text,
                           [this, original_text, displayed_text, footer, song_snapshot, display_mode, render_generation](QString romaji) {
    if (render_generation != lyrics_render_generation_ ||
        display_mode != lyrics_display_mode_ ||
        song_playing_ != song_snapshot ||
        !synced_lyrics_lines_.isEmpty() ||
        textedit_play_lyrics_->toPlainText() != displayed_text) {
      return;
    }

    const QStringList original_lines = original_text.split(u'\n', Qt::KeepEmptyParts);
    QStringList converted_lines = romaji.split(u'\n', Qt::KeepEmptyParts);
    // The command-line script may add a final newline when printing.
    if (converted_lines.size() == original_lines.size() + 1 && converted_lines.constLast().isEmpty()) {
      converted_lines.removeLast();
    }

    if (display_mode == LyricsDisplayMode::Romaji) {
      textedit_play_lyrics_->SetPlainText(converted_lines.join(u'\n') + footer);
    }
    else if (display_mode == LyricsDisplayMode::Both) {
      if (original_lines.size() != converted_lines.size()) return;

      QStringList display_lines;
      for (qsizetype i = 0; i < original_lines.size(); ++i) {
        display_lines.append(original_lines.at(i));
        if (!converted_lines.at(i).trimmed().isEmpty() && original_lines.at(i) != converted_lines.at(i)) {
          display_lines.append(converted_lines.at(i));
        }
      }
      textedit_play_lyrics_->SetPlainText(display_lines.join(u'\n') + footer);
    }
  });

}

const std::optional<Utilities::LRCLines> &ContextView::ParseSyncedLyrics(ParsedSyncedLyrics *parsed_synced_lyrics, const QString &synced_lyrics) {

  if (synced_lyrics != parsed_synced_lyrics->synced_lyrics) {
    parsed_synced_lyrics->synced_lyrics = synced_lyrics;
    parsed_synced_lyrics->lrc_lines = Utilities::ParseLRC(synced_lyrics);
  }

  return parsed_synced_lyrics->lrc_lines;

}

void ContextView::SetSyncedLyricsText(const QString &provider) {

  StopSyncedLyricsTransition(textedit_play_lyrics_);
  lyrics_scroll_animation_->stop();
  const quint64 render_generation = ++lyrics_render_generation_;

  CancelLyricsClick();
  DisableSeekToLine();

  // One block per line, so the block number is the line number when marking the active line.
  // Characters which insertText() turns into a new block are replaced, otherwise the block numbers would no longer match the lines.
  textedit_play_lyrics_->Clear();
  QTextCursor cursor(textedit_play_lyrics_->document());
  const QTextCharFormat char_format = InactiveSyncedLyricsFormat(textedit_play_lyrics_);
  // Space synchronized blocks without separating the original text and its romaji.
  QTextBlockFormat block_format;
  block_format.setBottomMargin(DynamicLyricsOption(textedit_play_lyrics_, kDynamicSpacingKey, kSyncedLyricsBlockSpacing).toInt());
  cursor.setBlockFormat(block_format);
  for (qsizetype i = 0; i < synced_lyrics_lines_.size(); ++i) {
    if (i > 0) cursor.insertBlock(block_format, char_format);
    QString text = synced_lyrics_lines_.at(i).text;
    for (const QChar c : {QChar(u'\r'), QChar(u'\n'), QChar(QChar::ParagraphSeparator), QChar(0xFDD0), QChar(0xFDD1)}) {
      text.replace(c, u' ');
    }
    cursor.insertText(text, char_format);
  }

  if (!provider.isEmpty()) {
    // Keep the provider attribution and its separator at their default formatting.
    cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
    cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
    cursor.insertText("(Lyrics from "_L1 + provider + u')', QTextCharFormat());
  }

  textedit_play_lyrics_->updateGeometry();
  UpdateLyricsCursor(textedit_play_lyrics_->viewport()->mapFromGlobal(QCursor::pos()));

  if (lyrics_display_mode_ == LyricsDisplayMode::Original) return;

  const auto display_mode = lyrics_display_mode_;
  // Japanese romanization for synchronized lyrics.
  QStringList original_lines;

  for (qsizetype i = 0; i < synced_lyrics_lines_.size(); ++i) {
    const QTextBlock block =
        textedit_play_lyrics_->document()->findBlockByNumber(
            static_cast<int>(i)
        );

    if (!block.isValid()) return;

    original_lines.append(block.text());
  }

  const QString original_text = original_lines.join(u'\n');

  const QString lyrics_snapshot = synced_lyrics_shown_;
  const Song song_snapshot = song_playing_;

  LyricsRomanizer::Convert(
      this, original_text,
      [this, original_lines, lyrics_snapshot, song_snapshot, display_mode, render_generation](const QString &romaji) {
        // Ignore outdated conversion results.
        if (render_generation != lyrics_render_generation_ ||
            display_mode != lyrics_display_mode_ ||
            song_playing_ != song_snapshot ||
            synced_lyrics_shown_ != lyrics_snapshot ||
            synced_lyrics_lines_.size() != original_lines.size()) {
          return;
        }

        QStringList converted_lines =
            romaji.split(u'\n', Qt::KeepEmptyParts);

        if (converted_lines.size() == original_lines.size() + 1 &&
            converted_lines.constLast().isEmpty()) {
          converted_lines.removeLast();
        }

        // Preserve the original number of synchronized lines.
        if (converted_lines.size() != original_lines.size()) {
          return;
        }

        // Verify that the original lyrics are still displayed.
        for (qsizetype i = 0; i < original_lines.size(); ++i) {
          const QTextBlock block =
              textedit_play_lyrics_->document()->findBlockByNumber(
                  static_cast<int>(i)
              );

          if (!block.isValid() ||
              block.text() != original_lines.at(i)) {
            return;
          }
        }

        FinishSyncedLyricsTransition(textedit_play_lyrics_);
        CancelLyricsClick();
        DisableSeekToLine();

        // Replace text without removing or inserting blocks.
        for (qsizetype i = 0; i < converted_lines.size(); ++i) {

          if (converted_lines.at(i) == original_lines.at(i) ||
              converted_lines.at(i).trimmed().isEmpty()) {
            continue;
          }

          const QTextBlock block =
              textedit_play_lyrics_->document()->findBlockByNumber(
                  static_cast<int>(i)
              );

          QString line = converted_lines.at(i);

          for (const QChar c : {
              QChar(u'\r'),
              QChar(u'\n'),
              QChar(QChar::ParagraphSeparator),
              QChar(0xFDD0),
              QChar(0xFDD1)
          }) {
            line.replace(c, u' ');
          }

          // A soft line break keeps both representations in the same QTextBlock.
          if (display_mode == LyricsDisplayMode::Both) {
            line = original_lines.at(i) + QChar(QChar::LineSeparator) + line;
          }

          QTextCursor line_cursor(block);

          line_cursor.setPosition(
              block.position() + block.length() - 1,
              QTextCursor::KeepAnchor
          );

          line_cursor.insertText(line, InactiveSyncedLyricsFormat(textedit_play_lyrics_));
        }

        // Restore the current synchronized line formatting.
        SetSyncedLyricsLineFormat(synced_lyrics_line_, true);

        textedit_play_lyrics_->updateGeometry();

        UpdateLyricsCursor(
            textedit_play_lyrics_->viewport()->mapFromGlobal(
                QCursor::pos()
            )
        );
      }
  );

}

std::optional<qsizetype> ContextView::SyncedLyricsLineAt(const QPoint position) const {

  if (synced_lyrics_lines_.isEmpty() || !textedit_play_lyrics_->viewport()->rect().contains(position)) return std::nullopt;

  const QPointF document_position = QPointF(position) + QPointF(textedit_play_lyrics_->horizontalScrollBar()->value(), textedit_play_lyrics_->verticalScrollBar()->value());
  const int text_position = textedit_play_lyrics_->document()->documentLayout()->hitTest(document_position, Qt::ExactHit);
  if (text_position < 0) return std::nullopt;

  const QTextBlock block = textedit_play_lyrics_->document()->findBlock(text_position);
  if (!block.isValid()) return std::nullopt;

  const qsizetype line = block.blockNumber();
  // Exclude the provider attribution and any blocks outside the synchronized lyrics.
  if (line < 0 || line >= synced_lyrics_lines_.size()) return std::nullopt;

  return line;

}

std::optional<quint64> ContextView::SyncedLyricsSeekPosition(const qsizetype line) const {

  if (!player_ || line < 0 || line >= synced_lyrics_lines_.size()) return std::nullopt;
  if (player_->GetState() != EngineBase::State::Playing && player_->GetState() != EngineBase::State::Paused) return std::nullopt;
  const PlaylistItemPtr item = player_->GetCurrentItem();
  if (!item || (item->options() & PlaylistItem::Option::SeekDisabled)) return std::nullopt;

  const qint64 length_nanosec = player_->engine()->length_nanosec();
  const qint64 position_msec = static_cast<qint64>(synced_lyrics_lines_.at(line).time) - synced_lyrics_offset_msec_;
  // Tagged CUE lyrics can include lines belonging to other tracks in the same media file.
  if (length_nanosec <= 0 || position_msec < 0 || position_msec > length_nanosec / kNsecPerMsec) return std::nullopt;

  return static_cast<quint64>(position_msec * kNsecPerMsec);

}

void ContextView::UpdateLyricsCursor(const QPoint position) {

  lyrics_cursor_shape_ = Qt::IBeamCursor;
  // Without seeking by clicking a line, the synchronized lyrics are like other text.
  if (!synced_lyrics_lines_.isEmpty() && synced_lyrics_click_to_seek_) {
    const std::optional<qsizetype> line = SyncedLyricsLineAt(position);
    lyrics_cursor_shape_ = line && SyncedLyricsSeekPosition(*line) ? Qt::PointingHandCursor : Qt::ArrowCursor;
  }
  if (textedit_play_lyrics_->viewport()->cursor().shape() != lyrics_cursor_shape_) {
    textedit_play_lyrics_->viewport()->setCursor(lyrics_cursor_shape_);
  }

}

void ContextView::SeekToSyncedLyricsLine(const qsizetype line) {

  const std::optional<quint64> position = SyncedLyricsSeekPosition(line);
  if (!position) return;

  // Return keyboard focus to the view so playback keys reach MainWindow instead of QTextEdit.
  setFocus(Qt::MouseFocusReason);
  player_->SeekToNanosec(*position);

}

void ContextView::DisableSeekToLine() {

  // The line number is only valid for the lyrics which were shown, the same line number in the lyrics of the next song would seek in that song.
  if (action_seek_to_line_) action_seek_to_line_->setEnabled(false);

}

void ContextView::CancelLyricsClick() {

  lyrics_click_.reset();

}

bool ContextView::eventFilter(QObject *watched, QEvent *event) {

  if (watched != textedit_play_lyrics_->viewport()) return QWidget::eventFilter(watched, event);
  // Stop motion before hit testing a click or starting a manual scroll/selection.
  if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::Wheel ||
      event->type() == QEvent::ContextMenu || event->type() == QEvent::Hide) {
    FinishSyncedLyricsTransition(textedit_play_lyrics_);
    lyrics_scroll_animation_->stop();
  }
  // QTextEdit changes its viewport cursor during mouse handling; retain the lyric hover cursor.
  if (event->type() == QEvent::CursorChange) {
    if (synced_lyrics_lines_.isEmpty() || !synced_lyrics_click_to_seek_) lyrics_cursor_shape_ = Qt::IBeamCursor;
    if (textedit_play_lyrics_->viewport()->cursor().shape() != lyrics_cursor_shape_) {
      textedit_play_lyrics_->viewport()->setCursor(lyrics_cursor_shape_);
    }
    return QWidget::eventFilter(watched, event);
  }
  if (synced_lyrics_lines_.isEmpty() || !synced_lyrics_click_to_seek_) {
    CancelLyricsClick();
    UpdateLyricsCursor(textedit_play_lyrics_->viewport()->mapFromGlobal(QCursor::pos()));
    return QWidget::eventFilter(watched, event);
  }

  switch (event->type()) {
    case QEvent::MouseButtonPress:{
      CancelLyricsClick();
      const QMouseEvent *mouse_event = static_cast<QMouseEvent*>(event);
      if (mouse_event->button() != Qt::LeftButton || mouse_event->modifiers() != Qt::NoModifier) break;

      const QPoint position = mouse_event->position().toPoint();
      const std::optional<qsizetype> line = SyncedLyricsLineAt(position);
      if (line && SyncedLyricsSeekPosition(*line)) lyrics_click_ = LyricsClick{position, *line};
      break;
    }

    case QEvent::MouseMove:{
      const QMouseEvent *mouse_event = static_cast<QMouseEvent*>(event);
      UpdateLyricsCursor(mouse_event->position().toPoint());
      if (!lyrics_click_) break;
      const QPoint distance = mouse_event->position().toPoint() - lyrics_click_->position;
      if (!mouse_event->buttons().testFlag(Qt::LeftButton) || mouse_event->modifiers() != Qt::NoModifier || distance.manhattanLength() >= QApplication::startDragDistance()) {
        CancelLyricsClick();
      }
      break;
    }

    case QEvent::MouseButtonRelease:{
      if (!lyrics_click_) break;
      const LyricsClick press = *lyrics_click_;
      CancelLyricsClick();
      const QMouseEvent *mouse_event = static_cast<QMouseEvent*>(event);
      if (mouse_event->button() != Qt::LeftButton || mouse_event->modifiers() != Qt::NoModifier || textedit_play_lyrics_->textCursor().hasSelection()) break;

      const QPoint position = mouse_event->position().toPoint();
      if ((position - press.position).manhattanLength() >= QApplication::startDragDistance()) break;
      const std::optional<qsizetype> line = SyncedLyricsLineAt(position);
      if (!line || *line != press.line) break;

      SeekToSyncedLyricsLine(*line);
      break;
    }

    case QEvent::Enter:{
      UpdateLyricsCursor(textedit_play_lyrics_->viewport()->mapFromGlobal(QCursor::pos()));
      break;
    }

    case QEvent::Wheel:
    case QEvent::Hide:
    case QEvent::Resize:
    case QEvent::UngrabMouse:{
      CancelLyricsClick();
      break;
    }

    default:
      break;
  }

  return QWidget::eventFilter(watched, event);

}

static qsizetype FirstLineForTimestamp(const Utilities::LRCLines &lines, qsizetype line) {

  while (line > 0 && lines.at(line - 1).time == lines.at(line).time) {
    --line;
  }
  return line;

}

// Animate only the foreground color; all lyrics inherit the same font metrics.
// This preserves block numbers, soft line breaks and stable wrapping.
static void ApplySyncedLyricsEmphasis(QTextEdit *editor, const Utilities::LRCLines &lines,
                                      const qsizetype line, const bool active, const qreal emphasis,
                                      const QColor &active_color) {

  if (line < 0 || line >= lines.size()) return;

  const qsizetype first_line = FirstLineForTimestamp(lines, line);
  const QTextBlock first_block = editor->document()->findBlockByNumber(static_cast<int>(first_line));
  const QTextBlock last_block = editor->document()->findBlockByNumber(static_cast<int>(line));
  if (!first_block.isValid() || !last_block.isValid()) return;

  QTextCursor cursor(first_block);
  cursor.setPosition(last_block.position() + last_block.length() - 1, QTextCursor::KeepAnchor);
  QTextCharFormat format;
  // Do not apply active-only size, bold or italic: they can alter line wrapping.

  if (!active && emphasis <= 0.0) {
    format.setForeground(InactiveSyncedLyricsFormat(editor).foreground());
  }
  else if (active && emphasis >= 1.0) {
    if (active_color.isValid()) format.setForeground(active_color);
  }
  else {
    const QColor dim = InactiveSyncedLyricsFormat(editor).foreground().color().toRgb();
    const QColor bright = (active_color.isValid() ? active_color : editor->palette().color(QPalette::Text)).toRgb();
    const auto mix = [emphasis](const qreal a, const qreal b) { return a + (b - a) * emphasis; };
    format.setForeground(QColor::fromRgbF(mix(dim.redF(), bright.redF()), mix(dim.greenF(), bright.greenF()),
                                         mix(dim.blueF(), bright.blueF()), mix(dim.alphaF(), bright.alphaF())));
  }

  cursor.setCharFormat(format);

}

void ContextView::SetSyncedLyricsLineFormat(const qsizetype line, const bool active) {

  ApplySyncedLyricsEmphasis(textedit_play_lyrics_, synced_lyrics_lines_, line, active,
                            active ? 1.0 : 0.0, synced_lyrics_color_);
  if (active) ScrollToSyncedLyricsLine(line);

}

void ContextView::ScrollToSyncedLyricsLine(const qsizetype line) {

  if (line < 0 || line >= synced_lyrics_lines_.size() ||
      !DynamicLyricsOption(textedit_play_lyrics_, kDynamicAutoScrollKey, true).toBool()) return;

  const qsizetype first_line = FirstLineForTimestamp(synced_lyrics_lines_, line);
  // Defer scrolling until the current document geometry is available.
  // Also handle asynchronous romanization, which can change block heights once.
  const quint64 render_generation = lyrics_render_generation_;
  QTimer::singleShot(0, this, [this, first_line, line, render_generation]() {
    if (render_generation != lyrics_render_generation_ || line != synced_lyrics_line_ ||
        !textedit_play_lyrics_->isVisible() ||
        !DynamicLyricsOption(textedit_play_lyrics_, kDynamicAutoScrollKey, true).toBool()) return;

    QAbstractScrollArea *area = LyricsScrollArea();
    QScrollBar *scrollbar = area->verticalScrollBar();
    // Do not interrupt a scrollbar drag or a pending click/text selection.
    if (scrollbar->isSliderDown() || lyrics_click_ || textedit_play_lyrics_->textCursor().hasSelection() ||
        QApplication::mouseButtons() != Qt::NoButton || QApplication::activePopupWidget() || QApplication::activeModalWidget()) return;

    const QTextDocument *document = textedit_play_lyrics_->document();
    const QTextBlock first_block = document->findBlockByNumber(static_cast<int>(first_line));
    const QTextBlock last_block = document->findBlockByNumber(static_cast<int>(line));
    if (!first_block.isValid() || !last_block.isValid()) return;

    const QAbstractTextDocumentLayout *document_layout = document->documentLayout();
    const QRectF active_rect = document_layout->blockBoundingRect(first_block).united(document_layout->blockBoundingRect(last_block));
    const int center_y = qRound(active_rect.center().y()) - textedit_play_lyrics_->verticalScrollBar()->value();
    const QPoint center = textedit_play_lyrics_->viewport()->mapTo(area->viewport(), QPoint(0, center_y));
    const int target = std::clamp(scrollbar->value() + center.y() - area->viewport()->height() / 2,
                                  scrollbar->minimum(), scrollbar->maximum());

    QPropertyAnimation *animation = lyrics_scroll_animation_;
    // A new timestamp or a changed romaji layout can retarget an ongoing animation.
    if (animation->state() == QAbstractAnimation::Running && animation->endValue().toInt() == target) return;
    animation->stop();
    if (scrollbar->value() != target) {
      animation->setStartValue(scrollbar->value());
      animation->setEndValue(target);
      animation->start();
    }

    UpdateLyricsCursor(textedit_play_lyrics_->viewport()->mapFromGlobal(QCursor::pos()));
  });

}

qint64 ContextView::SyncedLyricsPositionMsec() const {

  return (player_ ? player_->engine()->position_nanosec() / kNsecPerMsec : 0) + synced_lyrics_offset_msec_;

}

qsizetype ContextView::SyncedLyricsLine(const qint64 position_msec) const {

  // The active line is the last line which started at or before the current position, none before the first line.
  const Utilities::LRCLines::const_iterator it = std::upper_bound(synced_lyrics_lines_.cbegin(), synced_lyrics_lines_.cend(), position_msec, [](const qint64 position, const Utilities::LRCLine &lrc_line) { return position < static_cast<qint64>(lrc_line.time); });

  return std::distance(synced_lyrics_lines_.cbegin(), it) - 1;

}

void ContextView::UpdateSyncedLyricsPosition() {

  UpdateSyncedLyricsLine(SyncedLyricsPositionMsec());

}

void ContextView::UpdateSyncedLyricsLine(const qint64 position_msec) {

  // While hidden, nothing is updated, showEvent() updates the active line when the view is shown again.
  if (synced_lyrics_lines_.isEmpty() || !isVisible() || textedit_play_lyrics_->isHidden()) return;

  const qsizetype line = SyncedLyricsLine(position_msec);

  // Only animate the previous and new active timestamp groups.
  if (line != synced_lyrics_line_) {
    FinishSyncedLyricsTransition(textedit_play_lyrics_);
    const qsizetype previous = synced_lyrics_line_;
    if (line < 0) lyrics_scroll_animation_->stop();
    SetSyncedLyricsLineFormat(previous, false);
    SetSyncedLyricsLineFormat(line, true);
    synced_lyrics_line_ = line;

    QVariantAnimation *animation = SyncedLyricsTransition(textedit_play_lyrics_);
    if (animation && textedit_play_lyrics_->isVisible() &&
        DynamicLyricsOption(textedit_play_lyrics_, kDynamicAnimateKey, true).toBool() &&
        !lyrics_click_ && !textedit_play_lyrics_->textCursor().hasSelection() &&
        !LyricsScrollArea()->verticalScrollBar()->isSliderDown() &&
        QApplication::mouseButtons() == Qt::NoButton && !QApplication::activePopupWidget() && !QApplication::activeModalWidget()) {
      QObject::disconnect(animation, nullptr, this, nullptr);
      const quint64 render_generation = lyrics_render_generation_;
      const auto apply = [this, previous, line, render_generation](const qreal progress) {
        if (render_generation != lyrics_render_generation_ || line != synced_lyrics_line_) return;
        ApplySyncedLyricsEmphasis(textedit_play_lyrics_, synced_lyrics_lines_, previous, false, 1.0 - progress,
                                  synced_lyrics_color_);
        ApplySyncedLyricsEmphasis(textedit_play_lyrics_, synced_lyrics_lines_, line, true, progress,
                                  synced_lyrics_color_);
      };
      QObject::connect(animation, &QVariantAnimation::valueChanged, this, [apply](const QVariant &value) {
        apply(value.toDouble());
      });
      apply(0.0);
      animation->start();
    }
  }

  // Only while playing, the position does not change otherwise, Playing() and Seeked() update the active line when that changes.
  if (!player_ || player_->GetState() != EngineBase::State::Playing) {
    timer_synced_lyrics_->stop();
    return;
  }

  // Wake up exactly when the next line starts instead of polling, but check at least regularly in case a position change is missed.
  qint64 next_update_msec = kSyncedLyricsMaxUpdateTimeMs;
  if (line + 1 < synced_lyrics_lines_.size()) {
    next_update_msec = std::clamp(static_cast<qint64>(synced_lyrics_lines_.at(line + 1).time) - position_msec, 1LL, kSyncedLyricsMaxUpdateTimeMs);
  }
  timer_synced_lyrics_->start(static_cast<int>(next_update_msec));

}

void ContextView::AlbumCoverLoaded(const Song &song, const QImage &image, const bool has_artwork) {

  if (!song_playing_.is_valid() || song != song_playing_) return;
  if (image != image_original_) {
    widget_album_->SetImage(image);
    image_original_ = image;
  }
  scrollarea_->SetArtwork(has_artwork ? image_original_ : QImage());

}

void ContextView::ActionShowAlbum() {

  Settings s;
  s.beginGroup(ContextSettings::kSettingsGroup);
  s.setValue(ContextSettings::kAlbum, action_show_album_->isChecked());
  s.endGroup();

  if (song_playing_.is_valid()) SetSong();

}

void ContextView::ActionShowData() {

  Settings s;
  s.beginGroup(ContextSettings::kSettingsGroup);
  s.setValue(ContextSettings::kTechnicalData, action_show_data_->isChecked());
  s.endGroup();

  if (song_playing_.is_valid()) SetSong();

}

void ContextView::ActionShowLyrics() {

  Settings s;
  s.beginGroup(ContextSettings::kSettingsGroup);
  s.setValue(ContextSettings::kSongLyrics, action_show_lyrics_->isChecked());
  s.endGroup();

  if (song_playing_.is_valid()) SetSong();

  SearchLyrics();

}

void ContextView::ActionSearchLyrics() {

  Settings s;
  s.beginGroup(ContextSettings::kSettingsGroup);
  s.setValue(ContextSettings::kSearchLyrics, action_search_lyrics_->isChecked());
  s.endGroup();

  if (song_playing_.is_valid()) SetSong();

  SearchLyrics();

}
