// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricsmanagermodel.h"

#include <algorithm>
#include <utility>
#include <QCoreApplication>
#include "utilities/timeutils.h"

using namespace Qt::Literals::StringLiterals;
using LyricsAvailability::State;
using LyricsAvailability::Group;

QString LyricsManagerModel::Status(State state, Song::StorageType storage) {
  switch (state) {
    case State::Present:
      switch (storage) {
        case Song::StorageType::Tag: return tr("Embedded");
        case Song::StorageType::Database: return tr("Database");
        case Song::StorageType::File: return tr("LRC file");
        default: break;
      }
      break;
    case State::Missing: return tr("Missing");
    case State::Cleared: return tr("Cleared");
    case State::Whitespace: return tr("Whitespace only");
    case State::Invalid: return tr("Invalid LRC");
    case State::EmptyTimed: return tr("Empty timed lines");
    case State::Inconsistent: return tr("Inconsistent storage");
    case State::Unknown: break;
  }
  return tr("Unknown");
}

int LyricsManagerModel::rowCount(const QModelIndex &parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int LyricsManagerModel::columnCount(const QModelIndex &parent) const {
  return parent.isValid() ? 0 : ColumnCount;
}

QVariant LyricsManagerModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
  switch (section) {
    case Artist: return tr("Artist");
    case Title: return tr("Title");
    case Album: return tr("Album");
    case Duration: return tr("Duration");
    case Plain: return tr("Plain lyrics");
    case Synced: return tr("Synchronized lyrics");
    case Warnings: return tr("Warnings");
    default: return {};
  }
}

QVariant LyricsManagerModel::data(const QModelIndex &index, int role) const {

  if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::UserRole && role != Qt::ToolTipRole)) return {};
  const auto &result = Row(index.row());
  const auto &track = result.track;
  if (role == Qt::ToolTipRole) return track.url.toDisplayString(QUrl::PreferLocalFile);
  switch (index.column()) {
    case Artist: return track.artist;
    case Title: return track.title;
    case Album: return track.album;
    case Duration:
      if (role == Qt::UserRole) return track.length;
      return track.length > 0 ? Utilities::PrettyTimeNanosec(track.length) : tr("Unknown");
    case Plain: return Status(result.plain, track.plain_storage);
    case Synced: return Status(result.synced, track.synced_storage);
    case Warnings: {
      QStringList warnings;
      if (track.unavailable) warnings << tr("Unavailable");
      if (!track.cue_path.isEmpty()) warnings << tr("CUE track");
      if (track.artist.trimmed().isEmpty() || track.title.trimmed().isEmpty() || track.album.trimmed().isEmpty()) warnings << tr("Incomplete metadata");
      if (track.length <= 0) warnings << tr("Unknown duration");
      if (result.Protected()) warnings << tr("Protected");
      if (result.NeedsReview()) warnings << tr("Check lyrics");
      return warnings.join(u", "_s);
    }
    default: return {};
  }

}

void LyricsManagerModel::Clear() {
  beginResetModel();
  rows_.clear();
  positions_.clear();
  counts_.fill(0);
  endResetModel();
}

void LyricsManagerModel::Apply(const QList<Result> &rows, const QList<int> &removed) {

  // A page of new rows is inserted together. Refreshes replace by ID even
  // when the proxy is sorted, or several tracks share a title or media URL.
  QList<Result> added;
  for (const Result &result : rows) {
    const int pos = positions_.value(result.track.id, -1);
    if (pos < 0) {
      added.append(result);
      continue;
    }
    --counts_[static_cast<size_t>(Row(pos).SummaryGroup())];
    rows_[pos] = result;
    ++counts_[static_cast<size_t>(result.SummaryGroup())];
    Q_EMIT dataChanged(index(pos, 0), index(pos, ColumnCount - 1));
  }

  if (!removed.isEmpty()) {
    QList<int> positions;
    for (int id : removed) {
      if (positions_.contains(id)) positions.append(positions_.take(id));
    }
    std::sort(positions.begin(), positions.end(), std::greater<int>());
    for (int pos : std::as_const(positions)) {
      beginRemoveRows({}, pos, pos);
      --counts_[static_cast<size_t>(Row(pos).SummaryGroup())];
      rows_.removeAt(pos);
      endRemoveRows();
    }
    if (!positions.isEmpty()) {
      for (int pos = positions.last(); pos < rowCount(); ++pos) positions_[Row(pos).track.id] = pos;
    }
  }

  if (added.isEmpty()) return;
  beginInsertRows({}, rowCount(), rowCount() + static_cast<int>(added.size()) - 1);
  for (const Result &result : std::as_const(added)) {
    positions_.insert(result.track.id, rowCount());
    ++counts_[static_cast<size_t>(result.SummaryGroup())];
    rows_.append(result);
  }
  endInsertRows();

}

LyricsManagerFilter::LyricsManagerFilter(LyricsManagerModel *model, QObject *parent)
    : QSortFilterProxyModel(parent), model_(model) {
  setSourceModel(model);
  setSortRole(Qt::UserRole);
  setSortCaseSensitivity(Qt::CaseInsensitive);
}

void LyricsManagerFilter::SetFilter(Filter filter) {
  filter_ = filter;
  invalidate();
}

void LyricsManagerFilter::SetSearch(const QString &text) {
  search_ = text.trimmed();
  invalidate();
}

bool LyricsManagerFilter::filterAcceptsRow(int row, const QModelIndex &) const {

  const auto &result = model_->Row(row);
  const auto &track = result.track;
  if (!search_.isEmpty() && !track.artist.contains(search_, Qt::CaseInsensitive) &&
      !track.title.contains(search_, Qt::CaseInsensitive) && !track.album.contains(search_, Qt::CaseInsensitive)) return false;

  if (filter_ == All) return true;
  if (track.unavailable) return filter_ == Unavailable;
  switch (filter_) {
    case MissingAll: return result.SummaryGroup() == Group::MissingAll;
    case MissingSynced: return result.synced == State::Missing;
    case MissingPlain: return result.plain == State::Missing;
    case PlainOnly: return result.SummaryGroup() == Group::PlainOnly;
    case SyncedOnly: return result.SummaryGroup() == Group::SyncedOnly;
    case Complete: return result.SummaryGroup() == Group::Complete;
    case Protected: return result.Protected();
    case Invalid: return result.Invalid();
    case Review: return result.NeedsReview();
    default: return false;
  }

}
