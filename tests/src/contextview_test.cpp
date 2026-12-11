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
#include <QStackedWidget>
#include <QScrollArea>
#include <QTextCursor>
#include <QTextEdit>
#include <QTest>

#include "includes/shared_ptr.h"
#include "core/song.h"
#include "core/settings.h"
#include "constants/contextsettings.h"
#include "collection/collectionview.h"
#include "covermanager/albumcoverchoicecontroller.h"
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

  const QPoint sample = editor->viewport()->mapTo(&context_view_, QPoint(editor->viewport()->width() - 8, 8));
  ASSERT_TRUE(context_view_.rect().contains(sample));
  const auto pixel = [&]() {
    const QPixmap pixmap = context_view_.grab();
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
