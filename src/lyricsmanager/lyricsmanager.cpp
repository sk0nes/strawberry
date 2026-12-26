// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricsmanager.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>

#include "core/iconloader.h"
#include "lyricsmanagermodel.h"
#include "lyricsscanner.h"
#include "lyricspreview.h"

using namespace Qt::Literals::StringLiterals;

LyricsManager::LyricsManager(SharedPtr<CollectionBackend> backend, SharedPtr<NetworkAccessManager> network, QWidget *parent)
    : QDialog(parent),
      scanner_(new LyricsScanner(std::move(backend), this)),
      model_(new LyricsManagerModel(this)),
      filter_(new LyricsManagerFilter(model_, this)),
      table_(new QTableView(this)),
      summary_(new QLabel(this)),
      details_(new QLabel(this)),
      status_(new QLabel(tr("Scan the indexed collection to check lyrics availability."), this)),
      progress_(new QProgressBar(this)),
      edit_(new QPushButton(tr("Edit Lyrics…"), this)),
      cancel_(new QPushButton(tr("Cancel"), this)),
      find_(new QPushButton(tr("Find Lyrics…"), this)),
      preview_(new LyricsPreview(std::move(network), scanner_, this)) {

  setWindowTitle(tr("Lyrics Manager"));
  setWindowIcon(IconLoader::Load(u"view-media-lyrics"_s));
  resize(1080, 620);

  auto *layout = new QVBoxLayout(this);
  auto *controls = new QHBoxLayout;
  auto *scan = new QPushButton(tr("Scan Collection"), this);
  cancel_->setEnabled(false);
  progress_->hide();
  controls->addWidget(scan);
  controls->addWidget(cancel_);
  controls->addWidget(progress_, 1);
  controls->addWidget(status_, 2);
  status_->setTextFormat(Qt::PlainText);
  status_->setWordWrap(true);
  layout->addLayout(controls);

  summary_->setWordWrap(true);
  layout->addWidget(summary_);
  auto *filters = new QHBoxLayout;
  auto *availability = new QComboBox(this);
  using Filter = LyricsManagerFilter;
  availability->addItem(tr("All tracks"), Filter::All);
  availability->addItem(tr("Missing all lyrics"), Filter::MissingAll);
  availability->addItem(tr("Missing synchronized lyrics"), Filter::MissingSynced);
  availability->addItem(tr("Missing plain lyrics"), Filter::MissingPlain);
  availability->addItem(tr("Plain only"), Filter::PlainOnly);
  availability->addItem(tr("Synchronized only"), Filter::SyncedOnly);
  availability->addItem(tr("Complete"), Filter::Complete);
  availability->addItem(tr("Protected or cleared"), Filter::Protected);
  availability->addItem(tr("Invalid lyrics"), Filter::Invalid);
  availability->addItem(tr("Needs review"), Filter::Review);
  availability->addItem(tr("Unavailable"), Filter::Unavailable);
  auto *search = new QLineEdit(this);
  search->setPlaceholderText(tr("Search artist, title or album"));
  search->setClearButtonEnabled(true);
  auto *filter_label = new QLabel(tr("&Show"), this);
  filter_label->setBuddy(availability);
  filters->addWidget(filter_label);
  filters->addWidget(availability);
  filters->addWidget(search, 1);
  filters->addWidget(new QLabel(tr("Filters may overlap"), this));
  layout->addLayout(filters);

  table_->setModel(filter_);
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setSelectionMode(QAbstractItemView::SingleSelection);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setAlternatingRowColors(true);
  table_->verticalHeader()->hide();
  table_->horizontalHeader()->setStretchLastSection(true);
  table_->horizontalHeader()->setDefaultSectionSize(145);
  table_->setColumnWidth(LyricsManagerModel::Duration, 90);
  table_->setColumnWidth(LyricsManagerModel::Synced, 185);
  table_->sortByColumn(-1, Qt::AscendingOrder);
  table_->setSortingEnabled(true);
  layout->addWidget(table_, 1);

  details_->setTextFormat(Qt::PlainText);
  details_->setWordWrap(true);
  details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(details_);
  auto *feedback = new QLabel(this);
  feedback->setTextFormat(Qt::PlainText);
  feedback->setWordWrap(true);
  feedback->hide();
  layout->addWidget(feedback);
  connect(preview_, &LyricsPreview::SaveFeedback, this, [feedback](const QString &message) {
    feedback->setText(message);
    feedback->show();
  });
  connect(scanner_, &LyricsScanner::Reset, feedback, &QLabel::hide);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  buttons->addButton(find_, QDialogButtonBox::ActionRole);
  buttons->addButton(edit_, QDialogButtonBox::ActionRole);
  layout->addWidget(buttons);
  for (auto *button : findChildren<QPushButton*>()) button->setAutoDefault(false);

  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
  connect(scan, &QPushButton::clicked, scanner_, &LyricsScanner::Start);
  connect(cancel_, &QPushButton::clicked, this, [this]() {
    scanner_->Cancel();
    model_->Clear();
    progress_->hide();
    cancel_->setEnabled(false);
    status_->setText(tr("Scan cancelled."));
    UpdateSummary();
  });
  connect(scanner_, &LyricsScanner::Reset, this, [this]() {
    model_->Clear();
    cancel_->setEnabled(true);
    status_->setText(tr("Scanning indexed lyrics…"));
    progress_->setRange(0, 0);
    progress_->show();
    UpdateSummary();
  });
  connect(scanner_, &LyricsScanner::Progress, this, [this](int scanned, int total) {
    progress_->setRange(0, qMax(1, total));
    progress_->setValue(qMin(scanned, total));
    status_->setText(tr("%1 of %2 tracks scanned").arg(scanned).arg(total));
  });
  connect(scanner_, &LyricsScanner::Results, this, [this](const auto &rows, const auto &removed) {
    model_->Apply(rows, removed);
    UpdateSummary();
  });
  connect(scanner_, &LyricsScanner::Finished, this, [this]() {
    cancel_->setEnabled(false);
    progress_->hide();
    status_->setText(tr("Scan complete · %1 tracks").arg(model_->rowCount()));
  });
  connect(scanner_, &LyricsScanner::Failed, this, [this](const QString &error) {
    cancel_->setEnabled(false);
    progress_->hide();
    model_->Clear();
    UpdateSummary();
    status_->setText(tr("Collection query failed. %1").arg(error));
  });
  connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
    filter_->SetSearch(text);
    UpdateSummary();
  });
  connect(availability, &QComboBox::currentIndexChanged, this, [this, availability]() {
    filter_->SetFilter(static_cast<Filter::Filter>(availability->currentData().toInt()));
    UpdateSummary();
  });
  connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, &LyricsManager::UpdateSelection);
  connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, preview_, &QDialog::close);
  connect(model_, &QAbstractItemModel::modelReset, preview_, &QDialog::close);
  connect(model_, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex &first, const QModelIndex &last) {
    const int row = filter_->mapToSource(table_->currentIndex()).row();
    if (row >= first.row() && row <= last.row()) preview_->close();
  });
  connect(find_, &QPushButton::clicked, this, [this]() {
    const auto rows = table_->selectionModel()->selectedRows();
    if (rows.size() == 1) preview_->Open(model_->Row(filter_->mapToSource(rows.first()).row()));
  });
  connect(edit_, &QPushButton::clicked, this, &LyricsManager::EditSelected);
  connect(table_, &QTableView::doubleClicked, this, &LyricsManager::EditSelected);
  connect(scanner_, &LyricsScanner::EditReady, this, [this](const Song &song) {
    const auto rows = table_->selectionModel()->selectedRows();
    if (!rows.isEmpty() && model_->Row(filter_->mapToSource(rows.first()).row()).track.id == song.id()) Q_EMIT EditLyrics(song);
  });
  connect(scanner_, &LyricsScanner::EditUnavailable, this, [this]() {
    status_->setText(tr("This track has changed or cannot be edited."));
  });
  UpdateSummary();

}

void LyricsManager::UpdateSummary() {

  UpdateSelection();
  using Group = LyricsAvailability::Group;
  summary_->setText(tr("Each track counted once · Missing all %1 · Plain only %2 · Synchronized only %3 · Complete %4 · Protected %5 · Review %6 · Unavailable %7 · Showing %8 of %9")
      .arg(model_->Count(Group::MissingAll)).arg(model_->Count(Group::PlainOnly)).arg(model_->Count(Group::SyncedOnly))
      .arg(model_->Count(Group::Complete)).arg(model_->Count(Group::Protected)).arg(model_->Count(Group::Review))
      .arg(model_->Count(Group::Unavailable)).arg(filter_->rowCount()).arg(model_->rowCount()));

}

void LyricsManager::UpdateSelection() {

  const auto rows = table_->selectionModel()->selectedRows();
  if (rows.isEmpty()) {
    find_->setEnabled(false);
    edit_->setEnabled(false);
    details_->setText(tr("Select a track to inspect its indexed lyrics. Cleared fields are protected."));
    return;
  }
  const auto index = filter_->mapToSource(rows.first());
  const auto &result = model_->Row(index.row());
  const auto &track = result.track;
  find_->setEnabled(LyricsMatch::Eligible(result));
  find_->setToolTip(find_->isEnabled() ? tr("Send this track’s metadata to LRCLIB to preview lyrics.")
                                       : tr("Requires an available track, artist and title, with no protected or unknown fields."));
  edit_->setEnabled(!track.unavailable && track.cue_path.isEmpty() && track.url.isLocalFile());
  details_->setText(tr("%1 · Plain — %2 · Synchronized — %3")
      .arg(track.url.toDisplayString(QUrl::PreferLocalFile), index.siblingAtColumn(LyricsManagerModel::Plain).data().toString(),
           index.siblingAtColumn(LyricsManagerModel::Synced).data().toString()));

}

void LyricsManager::EditSelected() {
  const auto rows = table_->selectionModel()->selectedRows();
  if (!edit_->isEnabled() || rows.isEmpty()) return;
  scanner_->RequestEdit(model_->Row(filter_->mapToSource(rows.first()).row()).track);
}

void LyricsManager::hideEvent(QHideEvent *event) {
  scanner_->Cancel();
  cancel_->setEnabled(false);
  model_->Clear();
  UpdateSummary();
  progress_->hide();
  status_->setText(tr("Scan the indexed collection to check lyrics availability."));
  QDialog::hideEvent(event);
}
