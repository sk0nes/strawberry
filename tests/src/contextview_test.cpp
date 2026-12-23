/*
 * Strawberry Music Player
 * Copyright 2026, Jonas Kvinge <jonas@jkvinge.net>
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

#include "gtest_include.h"

#include <QString>
#include <QUrl>
#include <QImage>
#include <QColor>
#include <QLabel>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QPropertyAnimation>
#include <QTextCursor>
#include <QTextEdit>
#include <QTest>

#include "includes/shared_ptr.h"
#include "core/song.h"
#include "core/settings.h"
#include "constants/contextsettings.h"
#include "collection/collectionview.h"
#include "covermanager/albumcoverchoicecontroller.h"
#include "lyrics/lyricsfetcher.h"
#include "lyrics/lyricsproviders.h"
#include "context/contextview.h"

using std::make_shared;
using namespace Qt::Literals::StringLiterals;

namespace {

class ContextViewTest : public ::testing::Test {
 protected:
  void SetUp() override {
    context_view_.Init(&collectionview_, &album_cover_choice_controller_, SharedPtr<Player>(), make_shared<LyricsProviders>());
    widget_stacked_ = context_view_.findChild<QStackedWidget*>();
  }

  CollectionView collectionview_;
  AlbumCoverChoiceController album_cover_choice_controller_;
  ContextView context_view_;
  QStackedWidget *widget_stacked_ = nullptr;
};

Song SongWithUrl(const QString &url) {

  Song song(Song::Source::LocalFile);
  song.set_url(QUrl(url));
  song.set_valid(true);
  return song;

}

QImage Cover() {

  QImage image(100, 100, QImage::Format_RGB32);
  image.fill(QColor(Qt::red));
  return image;

}

// Regression test: when a song started while fading to the stopped cover, and its cover was not loaded yet, the stopped view was shown when the fade finished.
TEST_F(ContextViewTest, SongStartedWhileFadingToStoppedIsStillShown) {

  ASSERT_NE(nullptr, widget_stacked_);
  QWidget *widget_stop = widget_stacked_->widget(0);
  QWidget *widget_play = widget_stacked_->widget(1);

  const Song first_song = SongWithUrl(u"file:///first.flac"_s);
  context_view_.SongChanged(first_song);
  context_view_.AlbumCoverLoaded(first_song, Cover());
  ASSERT_EQ(widget_play, widget_stacked_->currentWidget());

  // Stopping fades to the stopped cover, and the next song starts before the fade finished.
  context_view_.Stopped();
  context_view_.SongChanged(SongWithUrl(u"file:///second.flac"_s));
  ASSERT_EQ(widget_play, widget_stacked_->currentWidget());

  // The fade takes a second.
  QTest::qWait(1500);
  EXPECT_EQ(widget_play, widget_stacked_->currentWidget());
  EXPECT_NE(widget_stop, widget_stacked_->currentWidget());

}

// The stopped view is still shown when the fade to the stopped cover finishes without a song playing.
TEST_F(ContextViewTest, StoppedIsShownWhenFadeFinishes) {

  ASSERT_NE(nullptr, widget_stacked_);
  QWidget *widget_stop = widget_stacked_->widget(0);

  const Song song = SongWithUrl(u"file:///first.flac"_s);
  context_view_.SongChanged(song);
  context_view_.AlbumCoverLoaded(song, Cover());

  context_view_.Stopped();
  EXPECT_TRUE(QTest::qWaitFor([this, widget_stop]() { return widget_stacked_->currentWidget() == widget_stop; }, 5000));

}

TEST_F(ContextViewTest, ExpandedLyricsKeepsDocumentAndFollowsPlayback) {

  ASSERT_NE(nullptr, widget_stacked_);
  auto *editor = widget_stacked_->findChild<QTextEdit*>();
  auto *status = widget_stacked_->findChild<QLabel*>(u"lyrics-status"_s);
  ASSERT_NE(nullptr, editor);
  ASSERT_NE(nullptr, status);
  context_view_.show();

  Song song = SongWithUrl(u"file:///plain.flac"_s);
  song.set_lyrics(u"First line\nSecond line"_s);
  context_view_.SongChanged(song);
  ASSERT_TRUE(context_view_.album_widget()->isVisible());
  QTextCursor selection(editor->document());
  selection.select(QTextCursor::WordUnderCursor);
  editor->setTextCursor(selection);
  QSignalSpy changes(editor, &QTextEdit::textChanged);
  context_view_.Paused();
  context_view_.SetExpandedLyrics(true);
  EXPECT_TRUE(context_view_.album_widget()->isVisible());
  EXPECT_FALSE(status->isVisible());
  EXPECT_TRUE(editor->isVisible());
  EXPECT_EQ(selection.selectedText(), editor->textCursor().selectedText());
  context_view_.SetExpandedLyrics(false);
  EXPECT_TRUE(context_view_.album_widget()->isVisible());
  EXPECT_TRUE(changes.isEmpty());

  context_view_.SetExpandedLyrics(true);
  context_view_.SongChanged(SongWithUrl(u"file:///missing.flac"_s));
  EXPECT_FALSE(editor->isVisible());
  EXPECT_TRUE(status->isVisible());
  EXPECT_TRUE(context_view_.album_widget()->isVisible());

  Song synced = SongWithUrl(u"file:///timed.flac"_s);
  synced.set_synced_lyrics(u"[00:00.00]First\n[00:02.00]Second"_s);
  editor->setProperty("dynamic_lyrics_animate", false);
  context_view_.SongChanged(synced);
  EXPECT_FALSE(status->isVisible());
  ASSERT_TRUE(editor->isVisible());
  const QString text = editor->toPlainText();
  EXPECT_TRUE(text.contains(u"First"_s));
  EXPECT_TRUE(text.contains(u"Second"_s));
  context_view_.Paused();
  QTextCursor line(editor->document());
  line.setPosition(1);
  const QBrush active = line.charFormat().foreground();
  line.movePosition(QTextCursor::NextBlock);
  const QBrush inactive = line.charFormat().foreground();
  ASSERT_NE(active, inactive);
  context_view_.Seeked(2000000);
  EXPECT_EQ(active, line.charFormat().foreground());
  context_view_.SetExpandedLyrics(false);
  EXPECT_EQ(active, line.charFormat().foreground());
  line.setPosition(1);
  EXPECT_EQ(inactive, line.charFormat().foreground());
  EXPECT_EQ(text, editor->toPlainText());
  EXPECT_TRUE(context_view_.album_widget()->isVisible());

  context_view_.SetExpandedLyrics(true);
  context_view_.Stopped();
  ASSERT_TRUE(QTest::qWaitFor([this]() { return widget_stacked_->currentIndex() == 0; }));
  EXPECT_TRUE(context_view_.album_widget()->isVisible());
  context_view_.SetExpandedLyrics(false);
  EXPECT_TRUE(context_view_.album_widget()->isVisible());

}

TEST_F(ContextViewTest, ExpandedLyricsPreservesHiddenSidebarLyricsPreference) {

  Settings settings;
  settings.beginGroup(ContextSettings::kSettingsGroup);
  settings.setValue(ContextSettings::kSongLyrics, false);
  settings.setValue(ContextSettings::kAlbum, false);
  context_view_.ReloadSettings();
  settings.remove(ContextSettings::kSongLyrics);
  settings.remove(ContextSettings::kAlbum);

  Song song = SongWithUrl(u"file:///hidden.flac"_s);
  song.set_lyrics(u"Local lyrics"_s);
  context_view_.SongChanged(song);
  context_view_.show();
  auto *editor = widget_stacked_->findChild<QTextEdit*>();
  ASSERT_NE(nullptr, editor);
  EXPECT_FALSE(editor->isVisible());
  context_view_.SetExpandedLyrics(true);
  EXPECT_TRUE(editor->isVisible());
  EXPECT_EQ(song.lyrics(), editor->toPlainText());
  QSignalSpy changes(editor, &QTextEdit::textChanged);
  context_view_.SetExpandedLyrics(false);
  EXPECT_FALSE(editor->isVisible());
  context_view_.SetExpandedLyrics(true);
  EXPECT_TRUE(editor->isVisible());
  EXPECT_TRUE(changes.isEmpty());
  context_view_.SetExpandedLyrics(false);
  Song next = SongWithUrl(u"file:///next.flac"_s);
  next.set_lyrics(u"New lyrics"_s);
  context_view_.SongChanged(next);
  context_view_.SetExpandedLyrics(true);
  EXPECT_EQ(next.lyrics(), editor->toPlainText());
  context_view_.SetExpandedLyrics(false);
  EXPECT_FALSE(context_view_.album_widget()->isVisible());
  EXPECT_FALSE(settings.contains(ContextSettings::kSongLyrics));

}

TEST_F(ContextViewTest, ExpandedLayoutPinsArtworkAndRestoresSidebar) {

  auto *editor = widget_stacked_->findChild<QTextEdit*>();
  auto *area = context_view_.findChild<QScrollArea*>();
  auto *album = context_view_.album_widget();
  ASSERT_NE(nullptr, editor);
  ASSERT_NE(nullptr, area);
  Song song = SongWithUrl(u"file:///columns.flac"_s);
  song.set_title(u"A long afternoon"_s);
  song.set_artist(u"Artist"_s);
  song.set_album(u"Album"_s);
  song.set_lyrics(u"A line of plain lyrics\n"_s.repeated(100));
  context_view_.SongChanged(song);
  context_view_.resize(340, 600);
  context_view_.show();
  auto *metadata = area->widget()->findChild<QTextEdit*>(QString(), Qt::FindDirectChildrenOnly);
  ASSERT_NE(nullptr, metadata);
  ASSERT_TRUE(metadata->toPlainText().contains(song.title()));
  QScrollBar *outer = area->verticalScrollBar();
  QScrollBar *inner = editor->verticalScrollBar();
  const auto bounds = [this](const QWidget *widget) {
    return QRect(widget->mapTo(&context_view_, QPoint()), widget->size());
  };
  ASSERT_TRUE(QTest::qWaitFor([&]() { return outer->maximum() > 0; }));
  const QFont original_font = editor->font();
  const QRect original_cover = bounds(album);
  outer->setValue(outer->maximum());

  context_view_.SetExpandedLyrics(true);
  context_view_.resize(1600, 760);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return inner->maximum() > 0 && outer->maximum() == 0 && editor->width() <= 720; }));
  EXPECT_GT(editor->font().pointSize(), original_font.pointSize());
  EXPECT_GT(editor->width(), 500);
  EXPECT_EQ(album->width(), album->height());
  const QRect cover = bounds(album);
  const QRect info = bounds(metadata);
  EXPECT_LT(cover.right(), bounds(editor).left());
  EXPECT_LT(cover.bottom(), info.top());
  EXPECT_TRUE(context_view_.rect().contains(cover));
  inner->setValue(inner->maximum());
  QCoreApplication::processEvents();
  EXPECT_EQ(cover, bounds(album));
  EXPECT_EQ(info, bounds(metadata));

  context_view_.resize(400, 420);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return bounds(album).bottom() < bounds(editor).top() && outer->maximum() == 0; }));
  EXPECT_LT(bounds(album).right(), bounds(metadata).left());
  EXPECT_GT(editor->width(), 300);
  EXPECT_GT(editor->height(), 200);
  EXPECT_TRUE(context_view_.rect().contains(bounds(editor)));
  EXPECT_EQ(0, outer->maximum());

  context_view_.resize(340, 600);
  context_view_.SetExpandedLyrics(false);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return outer->maximum() > 0 && bounds(album) == original_cover; }));
  EXPECT_EQ(original_font, editor->font());
  EXPECT_EQ(Qt::ScrollBarAlwaysOff, editor->verticalScrollBarPolicy());
  EXPECT_EQ(Qt::ScrollBarAsNeeded, area->verticalScrollBarPolicy());
  EXPECT_EQ(0, inner->value());
  EXPECT_EQ(song.lyrics(), editor->toPlainText());

}

TEST_F(ContextViewTest, ExpandedSyncedLyricsScrollInsideEditor) {

  auto *editor = widget_stacked_->findChild<QTextEdit*>();
  auto *area = context_view_.findChild<QScrollArea*>();
  auto *animation = context_view_.findChild<QPropertyAnimation*>(u"synced-lyrics-scroll-animation"_s);
  ASSERT_NE(nullptr, editor);
  ASSERT_NE(nullptr, area);
  ASSERT_NE(nullptr, animation);
  Song song = SongWithUrl(u"file:///scroll.flac"_s);
  QString lyrics;
  for (int i = 0; i < 60; ++i) {
    lyrics += u"[00:%1]Line %1\n"_s.arg(i, 2, 10, u'0');
  }
  song.set_synced_lyrics(lyrics);
  context_view_.resize(980, 570);
  context_view_.SetExpandedLyrics(true);
  context_view_.SongChanged(song);
  context_view_.show();
  QScrollBar *bar = editor->verticalScrollBar();
  ASSERT_TRUE(QTest::qWaitFor([bar]() { return bar->maximum() > 0; }));
  EXPECT_EQ(bar, animation->targetObject());
  const QRect cover = context_view_.album_widget()->geometry();
  context_view_.Paused();
  context_view_.Seeked(30000000);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return animation->state() == QAbstractAnimation::Running; }));
  ASSERT_TRUE(QTest::qWaitFor([&]() { return animation->state() == QAbstractAnimation::Stopped; }));
  EXPECT_GT(bar->value(), 0);
  EXPECT_EQ(cover, context_view_.album_widget()->geometry());
  EXPECT_EQ(0, area->verticalScrollBar()->value());
  QTextCursor line(editor->document());
  line.movePosition(QTextCursor::NextBlock, QTextCursor::MoveAnchor, 30);
  EXPECT_TRUE(editor->viewport()->rect().contains(editor->cursorRect(line).center()));
  // Resizing while paused should keep the same timestamp in view after reflow.
  context_view_.resize(400, 320);
  ASSERT_TRUE(QTest::qWaitFor([&]() {
    return editor->viewport()->height() < 300 && editor->viewport()->rect().contains(editor->cursorRect(line).center());
  }));
  context_view_.SetExpandedLyrics(false);
  EXPECT_EQ(area->verticalScrollBar(), animation->targetObject());
  EXPECT_EQ(60, editor->document()->blockCount());

}

TEST_F(ContextViewTest, ExpandedLyricsReusesPendingSearch) {

  auto *fetcher = context_view_.findChild<LyricsFetcher*>();
  ASSERT_NE(nullptr, fetcher);
  QSignalSpy fetched(fetcher, &LyricsFetcher::LyricsFetched);
  Song song = SongWithUrl(u"file:///search.flac"_s);
  song.set_artist(u"Artist"_s);
  song.set_title(u"Title"_s);
  context_view_.SongChanged(song);
  // The search is queued. Switch modes before the empty provider list returns.
  context_view_.SetExpandedLyrics(true);
  context_view_.SetExpandedLyrics(false);
  context_view_.SetExpandedLyrics(true);
  ASSERT_TRUE(QTest::qWaitFor([&fetched]() { return !fetched.isEmpty(); }));
  context_view_.SetExpandedLyrics(false);
  context_view_.SetExpandedLyrics(true);
  QCoreApplication::processEvents();
  ASSERT_EQ(1, fetched.count());
  EXPECT_EQ(1ULL, fetched.first().first().toULongLong());

}

// Sample inside the editor: a painted viewport can still be completely hidden
// behind the scroll content or the text editor's own background.
TEST_F(ContextViewTest, ArtworkShowsBehindLyricsAndPlaceholderRestoresTheme) {

  Settings settings;
  settings.beginGroup(ContextSettings::kSettingsGroup);
  settings.setValue("dynamic_lyrics_album_background", true);
  settings.setValue("dynamic_lyrics_background_dimming", 0);
  context_view_.ReloadSettings();
  settings.remove("dynamic_lyrics_album_background");
  settings.remove("dynamic_lyrics_background_dimming");

  context_view_.setStyleSheet(u"#context-widget-scrollarea { background-color: white; }"_s);
  Song song = SongWithUrl(u"file:///lyrics.flac"_s);
  song.set_lyrics(u"First line\nSecond line"_s);
  context_view_.SongChanged(song);
  context_view_.resize(320, 720);
  context_view_.show();
  auto *editor = widget_stacked_->findChild<QTextEdit*>();
  ASSERT_NE(nullptr, editor);
  auto *area = context_view_.findChild<QScrollArea*>(u"context-scrollarea"_s);
  ASSERT_NE(nullptr, area);
  area->ensureWidgetVisible(editor);

  const auto pixel = [&]() {
    const QPixmap pixmap = context_view_.grab();
    const QPoint sample = editor->viewport()->mapTo(&context_view_, QPoint(editor->viewport()->width() - 8, 8));
    EXPECT_TRUE(context_view_.rect().contains(sample));
    return pixmap.toImage().pixelColor(sample * pixmap.devicePixelRatio());
  };
  QTextCursor selection(editor->document());
  selection.select(QTextCursor::WordUnderCursor);
  editor->setTextCursor(selection);
  const QRect geometry = editor->geometry();
  const QColor theme = pixel();
  const QImage cover = Cover();
  context_view_.AlbumCoverLoaded(song, cover);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return pixel() == QColor(Qt::red); }));

  EXPECT_EQ(selection.selectedText(), editor->textCursor().selectedText());
  EXPECT_EQ(geometry, editor->geometry());
  context_view_.SetExpandedLyrics(true);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return pixel() == QColor(Qt::red); }));
  context_view_.SetExpandedLyrics(false);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return pixel() == QColor(Qt::red); }));

  // A non-null loader placeholder can even have the same pixels as the cover.
  context_view_.AlbumCoverLoaded(song, cover, false);
  EXPECT_TRUE(QTest::qWaitFor([&]() { return pixel() == theme; }));

  Song next = SongWithUrl(u"file:///other.flac"_s);
  next.set_lyrics(song.lyrics());
  context_view_.AlbumCoverLoaded(song, cover);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return pixel() == QColor(Qt::red); }));
  context_view_.SongChanged(next);
  context_view_.AlbumCoverLoaded(song, cover);
  EXPECT_TRUE(QTest::qWaitFor([&]() { return pixel() == theme; }));

}

}  // namespace
