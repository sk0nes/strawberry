/*
 * Strawberry Music Player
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

#ifndef CONTEXTBACKGROUND_H
#define CONTEXTBACKGROUND_H

#include <QImage>
#include <QPixmap>
#include <QScrollArea>
#include <QTimer>
#include <QVariantAnimation>

class ContextBackground : public QScrollArea {
 public:
  struct Options {
    bool enabled = false;
    int blur = 24;
    int dimming = 70;
    bool crossfade = true;
    bool operator==(const Options &) const = default;
  };

  explicit ContextBackground(QWidget *parent);
  void SetOptions(const Options &options);
  void AwaitArtwork();
  void SetArtwork(const QImage &image);

 protected:
  void paintEvent(QPaintEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;

 private:
  void UpdateBackground();
  void SetBackground(const QPixmap &pixmap);
  void DrawLayers(QPainter &painter, const QRect &target, const QRectF &source) const;
  void FinishFade();

  Options options_;
  QImage artwork_;
  bool processing_ = false;
  qint64 cached_key_ = 0;
  int cached_blur_ = 0;
  QPixmap cached_;
  QPixmap previous_;
  QPixmap current_;
  QVariantAnimation fade_;
  QTimer artwork_timeout_;
};

#endif  // CONTEXTBACKGROUND_H
