// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricspreview.h"

#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include "constants/timeconstants.h"
#include "lyricsscanner.h"

using namespace Qt::Literals::StringLiterals;

LyricsPreview::LyricsPreview(SharedPtr<NetworkAccessManager> network, LyricsScanner *scanner, QWidget *parent)
    : QDialog(parent),
      lookup_(new LrcLibLookup(std::move(network), this)),
      scanner_(scanner),
      track_(new QLabel(this)),
      status_(new QLabel(this)),
      table_(new QTreeWidget(this)),
      reasons_(new QLabel(this)),
      tabs_(new QTabWidget(this)),
      plain_(new QPlainTextEdit(tabs_)),
      synced_(new QPlainTextEdit(tabs_)) {

  setWindowTitle(tr("Find Lyrics — LRCLIB"));
  resize(1020, 610);
  auto *layout = new QVBoxLayout(this);
  for (auto *label : {track_, status_, reasons_}) {
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  }
  layout->addWidget(track_);
  layout->addWidget(status_);
  table_->setRootIsDecorated(false);
  table_->setAlternatingRowColors(true);
  table_->setHeaderLabels({tr("Confidence"), tr("Artist"), tr("Title"), tr("Album"), tr("Duration"),
                           tr("Difference"), tr("Plain"), tr("Synced"), tr("LRCLIB ID")});
  table_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table_->header()->setStretchLastSection(false);
  for (int column : {1, 2, 3}) table_->header()->setSectionResizeMode(column, QHeaderView::Stretch);
  layout->addWidget(table_, 2);
  layout->addWidget(reasons_);
  plain_->setReadOnly(true);
  synced_->setReadOnly(true);
  tabs_->addTab(plain_, tr("Plain lyrics"));
  tabs_->addTab(synced_, tr("Synchronized lyrics"));
  layout->addWidget(tabs_, 3);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  cancel_ = buttons->addButton(tr("Cancel search"), QDialogButtonBox::ActionRole);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
  connect(cancel_, &QPushButton::clicked, this, &QDialog::close);
  connect(lookup_, &LrcLibLookup::Progress, status_, &QLabel::setText);
  connect(lookup_, &LrcLibLookup::Finished, this, &LyricsPreview::ShowResults);
  connect(table_, &QTreeWidget::currentItemChanged, this, &LyricsPreview::ShowCandidate);
}

void LyricsPreview::Open(const LyricsAvailability::Result &selection) {
  if (isVisible()) {
    raise();
    activateWindow();
    return;
  }
  const auto &target = selection.track;
  const auto duration = target.length > 0 ? tr("%1 s").arg(double(target.length) / kNsecPerSec, 0, 'f', 1) : tr("Unknown duration");
  track_->setText(tr("%1 — %2 · %3 · %4").arg(target.artist, target.title, target.album, duration));
  status_->setText(tr("Checking collection metadata…"));
  cancel_->show();
  show();
  // A collection update may still be queued when the user clicks Find.
  auto *watcher = new QFutureWatcher<LyricsAvailability::Result>(this);
  connect(watcher, &QFutureWatcher<LyricsAvailability::Result>::finished, this,
          [this, watcher, target, generation = ++generation_]() {
    watcher->deleteLater();
    if (generation != generation_ || watcher->isCanceled()) return;
    const auto current = watcher->result();
    if (current.track != target || !LyricsMatch::Eligible(current)) {
      ShowResults({}, tr("Cannot verify the selected track. Rescan the collection and check its lyrics status."));
      return;
    }
    lookup_->Start(current);
  });
  watcher->setFuture(scanner_->Recheck(target.id));
}

void LyricsPreview::ShowResults(const QList<LyricsMatch> &matches, const QString &error) {
  cancel_->hide();
  if (!error.isEmpty()) status_->setText(error);
  else if (matches.isEmpty()) status_->setText(tr("No LRCLIB results for this track."));
  else if (matches.size() == 1) status_->setText(tr("Read-only preview · One candidate"));
  else status_->setText(tr("Read-only preview · %1 candidates · Select a recording to inspect the match.").arg(matches.size()));

  matches_ = matches;
  for (const auto &match : matches_) {
    const auto &r = match.recording;
    const QString duration = r.duration > 0 ? tr("%1 s").arg(r.duration, 0, 'f', 1) : tr("Unknown");
    const QString difference = match.difference ? tr("%1 s").arg(*match.difference, 0, 'f', 2) : tr("Unknown");
    const auto synced = match.synced ? tr("Yes") : r.fields.synced_lyrics.isEmpty() ? tr("No") : tr("Invalid");
    auto *item = new QTreeWidgetItem(table_, {match.Label(), r.fields.artist, r.fields.title, r.fields.album, duration,
                                            difference, match.plain ? tr("Yes") : tr("No"), synced,
                                            r.id ? QString::number(r.id) : tr("Unknown")});
    item->setToolTip(0, match.reasons.join(u" · "_s).toHtmlEscaped());
    for (int column : {1, 2, 3}) item->setToolTip(column, item->text(column).toHtmlEscaped());
  }
  if (!matches_.isEmpty()) table_->setCurrentItem(table_->topLevelItem(0));
}

void LyricsPreview::ShowCandidate() {
  const int index = table_->indexOfTopLevelItem(table_->currentItem());
  if (index < 0 || index >= matches_.size()) return;
  const auto &match = matches_.at(index);
  const auto &fields = match.recording.fields;
  reasons_->setText(match.reasons.join(u" · "_s));
  plain_->setPlainText(match.plain ? fields.lyrics : tr("No plain lyrics."));
  synced_->setPlainText(match.synced ? fields.synced_lyrics : tr("No valid synchronized lyrics."));
  tabs_->setCurrentIndex(match.synced ? 1 : 0);
}

void LyricsPreview::hideEvent(QHideEvent *event) {
  ++generation_;
  lookup_->Cancel();
  matches_.clear();
  table_->clear();
  reasons_->clear();
  plain_->clear();
  synced_->clear();
  QDialog::hideEvent(event);
}
