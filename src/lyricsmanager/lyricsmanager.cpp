// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricsmanager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTableView>
#include <QVBoxLayout>

#include "core/iconloader.h"
#include "core/settings.h"
#include "lyrics/locallyrics.h"
#include "lyricsmanagermodel.h"
#include "lyricsscanner.h"
#include "lyricspreview.h"

using namespace Qt::Literals::StringLiterals;

LyricsManager::LyricsManager(SharedPtr<CollectionBackend> backend, SharedPtr<NetworkAccessManager> network, QWidget *parent,
                             SharedPtr<LyricsProviders> providers)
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
      import_(new QPushButton(tr("Import lyrics"), this)),
      preview_(new LyricsPreview(std::move(network), scanner_, this, std::move(providers))) {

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
  auto *sources = new QHBoxLayout;
  source_ = new QComboBox(this);
  source_->setObjectName(u"lyricsSource"_s);
  prefer_synced_ = new QCheckBox(tr("Prefer synchronized lyrics"), this);
  auto *order = new QPushButton(tr("Provider order…"), this);
  Settings settings;
  priority_ = settings.value(u"LyricsManager/priority"_s).toStringList();
  prefer_synced_->setChecked(settings.value(u"LyricsManager/prefer_synced"_s, true).toBool());
  sources->addWidget(new QLabel(tr("Find lyrics with"), this));
  sources->addWidget(source_);
  sources->addWidget(order);
  sources->addWidget(prefer_synced_);
  sources->addStretch();
  layout->addLayout(sources);
  connect(order, &QPushButton::clicked, this, &LyricsManager::EditPriority);
  connect(prefer_synced_, &QCheckBox::toggled, this, [](bool checked) {
    Settings().setValue(u"LyricsManager/prefer_synced"_s, checked);
  });
  connect(source_, &QComboBox::currentIndexChanged, this, [this](int index) {
    prefer_synced_->setEnabled(index == 0);
  });
  RefreshSources();
  connect(scanner_, &LyricsScanner::Reset, this, &LyricsManager::RefreshSources);
  edit_->setToolTip(tr("Open the lyrics editor to import a TXT or LRC file or paste lyrics."));
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  auto *imports = new QMenu(import_);
  imports->addAction(tr("Open TXT file…"), this, [this]() { Import(false, false); });
  imports->addAction(tr("Open LRC file…"), this, [this]() { Import(false, true); });
  imports->addAction(tr("Paste plain lyrics…"), this, [this]() { Import(true, false); });
  imports->addAction(tr("Paste synchronized lyrics…"), this, [this]() { Import(true, true); });
  import_->setMenu(imports);
  buttons->addButton(import_, QDialogButtonBox::ActionRole);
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
    if (rows.size() != 1) return;
    LyricsLookup::Options options;
    options.priority = priority_;
    options.prefer_synced = prefer_synced_->isChecked();
    options.all = source_->currentIndex() == 1;
    if (source_->currentIndex() > 1) options.provider = source_->currentData().toString();
    preview_->Open(model_->Row(filter_->mapToSource(rows.first()).row()), options);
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

void LyricsManager::RefreshSources() {
  const auto previous = source_->currentData();
  source_->clear();
  source_->addItem(tr("Automatic"), u""_s);
  source_->addItem(tr("All eligible providers"), u"*"_s);
  auto *model = qobject_cast<QStandardItemModel*>(source_->model());
  for (const auto &source : preview_->Sources(priority_)) {
    const auto description = source.unavailable.isEmpty()
        ? (source.synced ? tr("Plain and synchronized") : tr("Plain only")) : source.unavailable;
    source_->addItem(tr("%1 — %2").arg(source.name, description), source.name);
    model->item(source_->count() - 1)->setEnabled(source.unavailable.isEmpty());
  }
  const int index = source_->findData(previous);
  if (index >= 0) source_->setCurrentIndex(index);
}

void LyricsManager::EditPriority() {
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Lyrics Manager provider order"));
  auto *layout = new QVBoxLayout(&dialog);
  layout->addWidget(new QLabel(tr("Automatic search follows this order. Playback settings stay unchanged."), &dialog));
  auto *list = new QListWidget(&dialog);
  for (const auto &source : preview_->Sources(priority_)) {
    list->addItem(source.name);
    if (!source.unavailable.isEmpty()) list->item(list->count() - 1)->setToolTip(source.unavailable);
  }
  list->setCurrentRow(0);
  layout->addWidget(list);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  for (int delta : {-1, 1}) {
    auto *move = buttons->addButton(delta < 0 ? tr("Move up") : tr("Move down"), QDialogButtonBox::ActionRole);
    connect(move, &QPushButton::clicked, list, [list, delta]() {
      const int row = list->currentRow();
      if (row < 0 || row + delta < 0 || row + delta >= list->count()) return;
      list->insertItem(row + delta, list->takeItem(row));
      list->setCurrentRow(row + delta);
    });
  }
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) return;
  priority_.clear();
  for (int i = 0; i < list->count(); ++i) priority_ << list->item(i)->text();
  Settings().setValue(u"LyricsManager/priority"_s, priority_);
  RefreshSources();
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
    import_->setEnabled(false);
    find_->setEnabled(false);
    edit_->setEnabled(false);
    details_->setText(tr("Select a track to inspect its indexed lyrics. Cleared fields are protected."));
    return;
  }
  const auto index = filter_->mapToSource(rows.first());
  const auto &result = model_->Row(index.row());
  const auto &track = result.track;
  import_->setEnabled(LyricsPersistence::Supported(result, Song::StorageType::Database) &&
                      (result.plain == LyricsAvailability::State::Missing || result.synced == LyricsAvailability::State::Missing));
  find_->setEnabled(LyricsMatch::Eligible(result));
  find_->setToolTip(find_->isEnabled() ? tr("Send track metadata to the selected providers to preview lyrics.")
                                       : tr("Requires an available track, artist and title, with no protected or unknown fields."));
  edit_->setEnabled(!track.unavailable && track.cue_path.isEmpty() && track.url.isLocalFile());
  details_->setText(tr("%1 · Plain — %2 · Synchronized — %3")
      .arg(track.url.toDisplayString(QUrl::PreferLocalFile), index.siblingAtColumn(LyricsManagerModel::Plain).data().toString(),
           index.siblingAtColumn(LyricsManagerModel::Synced).data().toString()));

}

void LyricsManager::Import(bool paste, bool synced) {
  if (preview_->isVisible()) {
    preview_->raise();
    preview_->activateWindow();
    return;
  }
  const auto rows = table_->selectionModel()->selectedRows();
  if (rows.size() != 1) return;
  const QPersistentModelIndex index = rows.first();
  const auto selected = model_->Row(filter_->mapToSource(index).row());
  if ((synced ? selected.synced : selected.plain) != LyricsAvailability::State::Missing) {
    QMessageBox::information(this, tr("Import lyrics"), tr("Only a missing lyrics field can be filled."));
    return;
  }
  LocalLyrics imported;
  if (paste) {
    bool ok = false;
    const auto text = QInputDialog::getMultiLineText(this, tr("Import lyrics"),
        synced ? tr("Paste timestamped LRC text") : tr("Paste plain lyrics"), {}, &ok);
    if (!ok) return;
    imported = LocalLyrics::Validate(text, synced);
  }
  else {
    const auto filename = QFileDialog::getOpenFileName(this, tr("Import lyrics"), {},
        synced ? tr("LRC files (*.lrc *.LRC)") : tr("Text files (*.txt *.TXT)"));
    if (filename.isEmpty()) return;
    imported = LocalLyrics::Read(filename, synced);
  }
  if (!index.isValid() || !table_->selectionModel()->isSelected(index)) return;
  if (!imported.error.isEmpty()) {
    QMessageBox::warning(this, tr("Could not import lyrics"), imported.error);
    return;
  }
  LyricsSearchResult fields;
  fields.provider = paste ? tr("Pasted text") : synced ? tr("Local LRC") : tr("Local TXT");
  if (synced) fields.synced_lyrics = imported.text;
  else fields.lyrics = imported.text;
  preview_->Open(selected, {}, fields);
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
