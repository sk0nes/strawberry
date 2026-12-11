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

#include <algorithm>

#include <QtConcurrentRun>
#include <QFutureWatcher>
#include <QPainter>

#include "includes/qt_blurimage.h"
#include "contextbackground.h"

using namespace Qt::Literals::StringLiterals;

namespace {
// A square texture allows center cropping for any viewport without reprocessing
// the cover when the splitter moves or a scrollbar appears.
constexpr int kTextureSize = 512;

QImage PrepareBackground(const QImage &artwork, const int blur) {

  const int side = std::min(artwork.width(), artwork.height());
  const QRect crop((artwork.width() - side) / 2, (artwork.height() - side) / 2, side, side);
  QImage scaled(kTextureSize, kTextureSize, QImage::Format_RGB32);
  scaled.fill(Qt::gray);  // Back transparent artwork with a neutral color.
  QPainter painter(&scaled);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.drawImage(scaled.rect(), artwork, crop);
  painter.end();
  if (blur == 0) return scaled;

  QImage result(scaled.size(), QImage::Format_RGB32);
  result.fill(Qt::gray);
  QPainter blur_painter(&result);
  qt_blurImage(&blur_painter, scaled, blur, true, false);
  blur_painter.end();
  return result;

}
}  // namespace

ContextBackground::ContextBackground(QWidget *parent) : QScrollArea(parent) {

  artwork_timeout_.setSingleShot(true);
  artwork_timeout_.setInterval(500);
  QObject::connect(&artwork_timeout_, &QTimer::timeout, this, &ContextBackground::UpdateBackground);

  fade_.setDuration(350);
  fade_.setEasingCurve(QEasingCurve::InOutSine);
  fade_.setStartValue(0.0);
  fade_.setEndValue(1.0);
  QObject::connect(&fade_, &QVariantAnimation::valueChanged, viewport(), qOverload<>(&QWidget::update));
  QObject::connect(&fade_, &QVariantAnimation::finished, this, &ContextBackground::FinishFade);

}

void ContextBackground::SetOptions(const Options &options) {

  if (options_ == options) return;
  options_ = options;
  if (!options_.crossfade && fade_.state() == QAbstractAnimation::Running) FinishFade();
  if (!options_.enabled) cached_ = QPixmap();
  UpdateBackground();
  if (!current_.isNull() || !previous_.isNull()) viewport()->update();

}

void ContextBackground::AwaitArtwork() {

  // Keep the outgoing picture briefly for a direct crossfade. A slow cover
  // lookup falls back to the theme, and a same-album track can reuse the cache.
  artwork_ = QImage();
  if (!current_.isNull() && isVisible()) artwork_timeout_.start();
  else UpdateBackground();

}

void ContextBackground::SetArtwork(const QImage &image) {

  if (!artwork_timeout_.isActive() && artwork_.cacheKey() == image.cacheKey()) return;
  artwork_timeout_.stop();
  artwork_ = image;
  UpdateBackground();

}

void ContextBackground::UpdateBackground() {

  if (options_.enabled && artwork_timeout_.isActive()) return;
  if (!options_.enabled || artwork_.isNull()) {
    SetBackground(QPixmap());
    return;
  }
  if (!isVisible()) return;

  const qint64 key = artwork_.cacheKey();
  const int blur = options_.blur;
  if (!cached_.isNull() && cached_key_ == key && cached_blur_ == blur) {
    SetBackground(cached_);
    return;
  }
  // Coalesce rapid track/setting changes into the latest request. The worker
  // only owns an implicitly shared image, so it can safely outlive the widget.
  if (processing_) return;
  processing_ = true;
  auto *watcher = new QFutureWatcher<QImage>(this);
  QObject::connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, key, blur]() {
    processing_ = false;
    watcher->deleteLater();
    if (options_.enabled && artwork_.cacheKey() == key && options_.blur == blur) {
      cached_key_ = key;
      cached_blur_ = blur;
      cached_ = QPixmap::fromImage(watcher->result());
      SetBackground(cached_);
    }
    else {
      UpdateBackground();
    }
  });
  watcher->setFuture(QtConcurrent::run(PrepareBackground, artwork_, blur));

}

void ContextBackground::DrawLayers(QPainter &painter, const QRect &target, const QRectF &source) const {

  const qreal progress = fade_.state() == QAbstractAnimation::Running ? fade_.currentValue().toReal() : 1.0;
  if (!previous_.isNull()) {
    painter.setOpacity(current_.isNull() ? 1.0 - progress : 1.0);
    painter.drawPixmap(target, previous_, source);
  }
  if (!current_.isNull()) {
    painter.setOpacity(progress);
    painter.drawPixmap(target, current_, source);
  }

}

void ContextBackground::SetBackground(const QPixmap &pixmap) {

  const bool animate = options_.enabled && options_.crossfade && isVisible();
  if (current_.cacheKey() == pixmap.cacheKey()) {
    if (!animate && !previous_.isNull()) FinishFade();
    return;
  }

  if (animate && fade_.state() == QAbstractAnimation::Running) {
    // Retarget from the visible blend. Allocate once on interruption only.
    QPixmap blend(kTextureSize, kTextureSize);
    blend.fill(Qt::transparent);
    QPainter painter(&blend);
    DrawLayers(painter, blend.rect(), blend.rect());
    painter.end();
    previous_ = blend;
  }
  else {
    previous_ = current_;
  }
  fade_.stop();
  current_ = pixmap;
  if (animate || !current_.isNull()) {
    // The stock stylesheet fills the content widget and QTextEdit viewports.
    if (widget()->styleSheet().isEmpty()) {
      widget()->setStyleSheet(u"#context-widget-scrollarea, ResizableTextEdit { background-color: transparent; }"_s);
    }
  }
  if (animate) {
    fade_.start();
  }
  else {
    FinishFade();
  }
  viewport()->update();

}

void ContextBackground::FinishFade() {

  fade_.stop();
  previous_ = QPixmap();
  if (current_.isNull()) widget()->setStyleSheet(QString());
  viewport()->update();

}

void ContextBackground::paintEvent(QPaintEvent *event) {

  QScrollArea::paintEvent(event);
  if (previous_.isNull() && current_.isNull()) return;
  const QRect target = viewport()->rect();
  if (target.isEmpty()) return;
  QSizeF crop = target.size();
  crop.scale(kTextureSize, kTextureSize, Qt::KeepAspectRatio);
  const QRectF source((kTextureSize - crop.width()) / 2, (kTextureSize - crop.height()) / 2, crop.width(), crop.height());

  QPainter painter(viewport());
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  DrawLayers(painter, target, source);
  painter.setOpacity(options_.dimming / 100.0);
  painter.fillRect(target, palette().color(QPalette::Base));

}

void ContextBackground::showEvent(QShowEvent *event) {

  QScrollArea::showEvent(event);
  UpdateBackground();

}

void ContextBackground::hideEvent(QHideEvent *event) {

  if (fade_.state() == QAbstractAnimation::Running) FinishFade();
  QScrollArea::hideEvent(event);

}
