// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <QAbstractTableModel>
#include <QCoreApplication>
#include <QHash>
#include <QSortFilterProxyModel>
#include "lyricsavailability.h"

class LyricsManagerModel : public QAbstractTableModel {
  Q_DECLARE_TR_FUNCTIONS(LyricsManagerModel)

 public:
  using Result = LyricsAvailability::Result;
  using Group = LyricsAvailability::Group;
  enum Column { Artist, Title, Album, Duration, Plain, Synced, Warnings, ColumnCount };

  using QAbstractTableModel::QAbstractTableModel;
  int rowCount(const QModelIndex &parent = {}) const override;
  int columnCount(const QModelIndex &parent = {}) const override;
  QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
  const Result &Row(int row) const { return rows_.at(row); }
  int Count(Group group) const { return counts_[static_cast<size_t>(group)]; }
  void Clear();
  void Apply(const QList<Result> &rows, const QList<int> &removed);

 private:
  static QString Status(LyricsAvailability::State state, Song::StorageType storage);
  QList<Result> rows_;
  QHash<int, int> positions_;
  std::array<int, static_cast<size_t>(Group::Count)> counts_{};
};

class LyricsManagerFilter : public QSortFilterProxyModel {
 public:
  enum Filter { All, MissingAll, MissingSynced, MissingPlain, PlainOnly, SyncedOnly,
                Complete, Protected, Invalid, Review, Unavailable };

  explicit LyricsManagerFilter(LyricsManagerModel *model, QObject *parent);
  void SetFilter(Filter filter);
  void SetSearch(const QString &text);

 protected:
  bool filterAcceptsRow(int row, const QModelIndex &parent) const override;

 private:
  LyricsManagerModel *model_;
  Filter filter_ = All;
  QString search_;
};
