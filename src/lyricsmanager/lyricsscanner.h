// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QFuture>
#include <QObject>
#include <QSet>
#include "includes/shared_ptr.h"
#include "lyricspersistence.h"

class CollectionBackend;

class LyricsScanner : public QObject {
  Q_OBJECT

 public:
  explicit LyricsScanner(SharedPtr<CollectionBackend> backend, QObject *parent = nullptr);

  void Start();
  void Cancel();
  struct Review {
    CollectionLyricsPage::Entry entry;
    LyricsAvailability::Result selection;
  };
  QFuture<Review> Recheck(int id);
  QFuture<LyricsPersistence::Result> Save(const LyricsPersistence::Request &request);
  void RequestEdit(const CollectionLyricsTrack &track);

 Q_SIGNALS:
  void Reset();
  void Results(const QList<LyricsAvailability::Result> &rows, const QList<int> &removed);
  void Progress(int scanned, int total);
  void Finished();
  void Failed(const QString &message);
  void EditReady(const Song &song);
  void EditUnavailable();

 private:
  void Changed(const SongList &songs);
  void Next();

  SharedPtr<CollectionBackend> backend_;
  // Workers keep only a weak reference, so closing or rescanning also
  // stops an in-progress classification without waiting on the GUI thread.
  struct Generation {};
  SharedPtr<Generation> generation_;
  bool scanning_ = false;
  bool busy_ = false;
  int after_ = 0;
  int upper_ = -1;
  int total_ = 0;
  int scanned_ = 0;
  QSet<int> pending_;
};
