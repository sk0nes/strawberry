// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricspreview.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QStandardItemModel>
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

LyricsPreview::LyricsPreview(SharedPtr<NetworkAccessManager> network, LyricsScanner *scanner, QWidget *parent, SharedPtr<LyricsProviders> providers)
    : QDialog(parent),
      lookup_(new LyricsLookup(std::move(network), std::move(providers), this)),
      scanner_(scanner),
      track_(new QLabel(this)),
      status_(new QLabel(this)),
      table_(new QTreeWidget(this)),
      reasons_(new QLabel(this)),
      tabs_(new QTabWidget(this)),
      plain_(new QPlainTextEdit(tabs_)),
      synced_(new QPlainTextEdit(tabs_)) {

  setWindowTitle(tr("Find Lyrics"));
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
                           tr("Difference"), tr("Plain"), tr("Synced"), tr("Record ID"), tr("Provider")});
  table_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table_->header()->setStretchLastSection(false);
  table_->header()->moveSection(9, 0);
  for (int column : {1, 2, 3}) table_->header()->setSectionResizeMode(column, QHeaderView::Stretch);
  layout->addWidget(table_, 2);
  layout->addWidget(reasons_);
  plain_->setReadOnly(true);
  synced_->setReadOnly(true);
  tabs_->addTab(plain_, tr("Plain lyrics"));
  tabs_->addTab(synced_, tr("Synchronized lyrics"));
  layout->addWidget(tabs_, 3);

  auto *options = new QHBoxLayout;
  save_plain_ = new QCheckBox(tr("Plain lyrics"), this);
  save_synced_ = new QCheckBox(tr("Synchronized lyrics"), this);
  auto *destination = new QComboBox(this);
  destination->addItems({tr("Collection database"), tr("Embedded tags"), tr("LRC sidecar")});
  destination->setToolTip(tr("Only the database supports a conditional save that protects existing lyrics."));
  auto *model = qobject_cast<QStandardItemModel*>(destination->model());
  model->item(1)->setEnabled(false);
  model->item(2)->setEnabled(false);
  options->addWidget(save_plain_);
  options->addWidget(save_synced_);
  options->addStretch();
  options->addWidget(new QLabel(tr("Save to"), this));
  options->addWidget(destination);
  layout->addLayout(options);
  auto *hint = new QLabel(tr("Only missing fields can be filled. Lyrics stay in this collection. Audio files and LRC files are unchanged."), this);
  hint->setWordWrap(true);
  layout->addWidget(hint);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  save_ = buttons->addButton(tr("Save Lyrics"), QDialogButtonBox::ActionRole);
  save_->setAutoDefault(false);
  connect(save_, &QPushButton::clicked, this, &LyricsPreview::Save);
  connect(save_plain_, &QCheckBox::toggled, this, &LyricsPreview::UpdateSaveButton);
  connect(save_synced_, &QCheckBox::toggled, this, &LyricsPreview::UpdateSaveButton);
  cancel_ = buttons->addButton(tr("Cancel search"), QDialogButtonBox::ActionRole);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
  connect(cancel_, &QPushButton::clicked, this, &QDialog::close);
  connect(lookup_, &LyricsLookup::Progress, status_, &QLabel::setText);
  connect(lookup_, &LyricsLookup::Finished, this, &LyricsPreview::ShowResults);
  connect(table_, &QTreeWidget::currentItemChanged, this, &LyricsPreview::ShowCandidate);
}

void LyricsPreview::Open(const LyricsAvailability::Result &selection, const LyricsLookup::Options &options,
                         const std::optional<LyricsSearchResult> &local) {
  if (isVisible()) {
    raise();
    activateWindow();
    return;
  }
  const auto &target = selection.track;
  const auto duration = target.length > 0 ? tr("%1 s").arg(double(target.length) / kNsecPerSec, 0, 'f', 1) : tr("Unknown duration");
  track_->setText(tr("%1 — %2 · %3 · %4").arg(target.artist, target.title, target.album, duration));
  status_->setText(tr("Checking collection metadata…"));
  save_plain_->setEnabled(false);
  save_synced_->setEnabled(false);
  save_->setEnabled(false);
  cancel_->show();
  show();
  // A collection update may still be queued when the user clicks Find.
  auto *watcher = new QFutureWatcher<LyricsScanner::Review>(this);
  connect(watcher, &QFutureWatcher<LyricsScanner::Review>::finished, this,
          [this, watcher, target, options, local, generation = ++generation_]() {
    watcher->deleteLater();
    if (generation != generation_ || watcher->isCanceled()) return;
    const auto review = watcher->result();
    const auto &current = review.selection;
    if (current.track != target || !LyricsMatch::Eligible(current)) {
      ShowResults({}, tr("Cannot verify the selected track. Rescan the collection and check its lyrics status."));
      return;
    }
    expected_ = review.entry;
    selection_ = current;
    if (local) {
      LyricsMatch::Recording recording;
      recording.fields = *local;
      ShowResults({LyricsMatch::Evaluate(current.track, recording)}, {});
    }
    else lookup_->Start(current, options);
  });
  watcher->setFuture(scanner_->Recheck(target.id));
}

void LyricsPreview::ShowResults(const QList<LyricsMatch> &matches, const QString &error) {
  cancel_->hide();
  if (!error.isEmpty()) status_->setText(error);
  else if (matches.isEmpty()) status_->setText(tr("No results for this track."));
  else if (matches.size() == 1) status_->setText(tr("One candidate"));
  else status_->setText(tr("%1 candidates · Select a recording to inspect the match.").arg(matches.size()));

  matches_ = matches;
  for (const auto &match : matches_) {
    const auto &r = match.recording;
    const QString duration = r.duration > 0 ? tr("%1 s").arg(r.duration, 0, 'f', 1) : tr("Unknown");
    const QString difference = match.difference ? tr("%1 s").arg(*match.difference, 0, 'f', 2) : tr("Unknown");
    const auto synced = match.synced ? tr("Yes") : r.fields.synced_lyrics.isEmpty() ? tr("No") : tr("Invalid");
    const auto display = [](const QString &text) { return text.isEmpty() ? tr("Unknown") : text; };
    auto *item = new QTreeWidgetItem(table_, {match.Label(), display(r.fields.artist), display(r.fields.title),
                                            display(r.fields.album), duration, difference, match.plain ? tr("Yes") : tr("No"),
                                            synced, r.id ? QString::number(r.id) : tr("Unknown"), r.fields.provider});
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

  const bool allowed = !saving_ && match.confidence != LyricsMatch::Confidence::Rejected &&
                       !match.recording.instrumental && LyricsPersistence::Supported(selection_, Song::StorageType::Database);
  save_plain_->setEnabled(allowed && match.plain && selection_.plain == LyricsAvailability::State::Missing);
  save_synced_->setEnabled(allowed && match.synced && selection_.synced == LyricsAvailability::State::Missing);
  save_plain_->setChecked(save_plain_->isEnabled());
  save_synced_->setChecked(save_synced_->isEnabled());
  UpdateSaveButton();
}

void LyricsPreview::UpdateSaveButton() {
  save_->setEnabled(!saving_ && (save_plain_->isChecked() || save_synced_->isChecked()));
}

void LyricsPreview::Save() {
  const int index = table_->indexOfTopLevelItem(table_->currentItem());
  if (saving_ || index < 0 || index >= matches_.size()) return;
  const auto match = matches_.at(index);
  const auto generation = generation_;
  LyricsPersistence::Request request{expected_, match.recording, save_plain_->isChecked(), save_synced_->isChecked()};
  if (match.confidence == LyricsMatch::Confidence::Uncertain) {
    if (QMessageBox::question(this, tr("Uncertain recording"),
                              tr("The recording may differ. Save the selected lyrics anyway?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes ||
        generation != generation_ || table_->currentIndex().row() != index) return;
    request.confirmed_uncertain = true;
  }

  saving_ = true;
  const bool allow_plain = save_plain_->isEnabled();
  const bool allow_synced = save_synced_->isEnabled();
  save_->setEnabled(false);
  save_plain_->setEnabled(false);
  save_synced_->setEnabled(false);
  table_->setEnabled(false);
  status_->setText(tr("Saving lyrics…"));
  auto *watcher = new QFutureWatcher<LyricsPersistence::Result>(this);
  connect(watcher, &QFutureWatcherBase::finished, this,
          [this, watcher, generation, allow_plain, allow_synced, title = expected_.track.title]() {
    watcher->deleteLater();
    if (watcher->isCanceled()) return;
    const auto result = watcher->result();
    // A successful targeted refresh may already have filtered the row away.
    const auto message = result.status == LyricsPersistence::Status::Error
        ? tr("Save failed. %1").arg(result.message) : result.message;
    Q_EMIT SaveFeedback(tr("%1 — %2").arg(title, message));
    if (generation != generation_) return;
    if (result.status == LyricsPersistence::Status::Saved || result.status == LyricsPersistence::Status::Conflict) {
      close();
      return;
    }
    saving_ = false;
    table_->setEnabled(true);
    status_->setText(message);
    // Preserve the user's choices across a retry.
    save_plain_->setEnabled(allow_plain);
    save_synced_->setEnabled(allow_synced);
    UpdateSaveButton();
  });
  watcher->setFuture(scanner_->Save(request));
}

void LyricsPreview::hideEvent(QHideEvent *event) {
  ++generation_;
  lookup_->Cancel();
  saving_ = false;
  expected_ = {};
  selection_ = {};
  save_plain_->setChecked(false);
  save_synced_->setChecked(false);
  table_->setEnabled(true);
  matches_.clear();
  table_->clear();
  reasons_->clear();
  plain_->clear();
  synced_->clear();
  QDialog::hideEvent(event);
}
