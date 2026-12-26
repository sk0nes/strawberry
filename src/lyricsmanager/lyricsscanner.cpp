// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricsscanner.h"

#include <QFutureWatcher>
#include <QPromise>
#include "collection/collectionbackend.h"

namespace {

// Run operations on the backend's own thread and connection. Neither the queued
// operation nor the pool continuation needs a pointer to the dialog or scanner.
template<typename Operation>
auto OnBackend(CollectionBackend *backend, Operation operation) {
  using Value = decltype(operation(backend));
  auto promise = std::make_shared<QPromise<Value>>();
  promise->start();
  auto future = promise->future();
  QMetaObject::invokeMethod(backend, [promise, backend, operation]() {
    promise->addResult(operation(backend));
    promise->finish();
  }, Qt::QueuedConnection);
  return future;
}

struct Batch {
  QList<LyricsAvailability::Result> rows;
  QList<int> removed;
  int upper;
  int total;
  QString error;
};

}  // namespace

LyricsScanner::LyricsScanner(SharedPtr<CollectionBackend> backend, QObject *parent)
    : QObject(parent), backend_(std::move(backend)) {

  QObject::connect(backend_.get(), &CollectionBackend::SongsAdded, this, &LyricsScanner::Changed);
  QObject::connect(backend_.get(), &CollectionBackend::SongsChanged, this, &LyricsScanner::Changed);
  QObject::connect(backend_.get(), &CollectionBackend::SongsLyricsChanged, this, &LyricsScanner::Changed);
  QObject::connect(backend_.get(), &CollectionBackend::SongsDeleted, this, &LyricsScanner::Changed);
  QObject::connect(backend_.get(), &CollectionBackend::DatabaseReset, this, [this]() {
    if (generation_) Start();
  });

}

void LyricsScanner::Start() {

  Cancel();
  generation_ = std::make_shared<Generation>();
  scanning_ = true;
  upper_ = -1;
  after_ = total_ = scanned_ = 0;
  Q_EMIT Reset();
  Next();

}

void LyricsScanner::Cancel() {

  generation_.reset();
  scanning_ = busy_ = false;
  pending_.clear();

}

void LyricsScanner::Changed(const SongList &songs) {

  if (!generation_) return;
  // SongsDeleted also means marked unavailable. Re-read the affected IDs
  // after any older page in flight, including changes during classification.
  for (const Song &song : songs) pending_.insert(song.id());
  if (!busy_) Next();

}

void LyricsScanner::Next() {

  if (!generation_ || busy_ || (!scanning_ && pending_.isEmpty())) return;
  QList<int> ids;
  if (!scanning_) {
    while (!pending_.isEmpty() && ids.size() < CollectionLyricsPage::kLimit) {
      ids.append(*pending_.begin());
      pending_.erase(pending_.begin());
    }
  }

  busy_ = true;
  const std::weak_ptr<Generation> generation = generation_;
  auto future = OnBackend(backend_.get(), [ids, generation, after = after_, upper = upper_](CollectionBackend *backend) {
    if (generation.expired()) return CollectionLyricsPage{};
    return backend->ReadLyricsPage(after, upper, ids);
  }).then(QtFuture::Launch::Async, [ids, generation](const CollectionLyricsPage &page) {
    Batch batch{{}, {}, page.upper, page.total, page.error};
    QSet<int> removed(ids.cbegin(), ids.cend());
    batch.rows.reserve(page.entries.size());
    for (const auto &entry : page.entries) {
      if (generation.expired()) break;
      batch.rows.append(LyricsAvailability::Classify(entry));
      removed.remove(entry.track.id);
    }
    batch.removed = removed.values();
    return batch;
  });

  auto *watcher = new QFutureWatcher<Batch>(this);
  QObject::connect(watcher, &QFutureWatcher<Batch>::finished, this, [this, watcher, generation]() {
    watcher->deleteLater();
    if (generation.expired() || watcher->isCanceled()) return;
    const auto batch = watcher->result();
    if (!batch.error.isEmpty()) {
      Cancel();
      Q_EMIT Failed(batch.error);
      return;
    }

    if (scanning_) {
      if (upper_ < 0) total_ = batch.total;
      upper_ = batch.upper;
      if (!batch.rows.isEmpty()) after_ = batch.rows.last().track.id;
      scanned_ += static_cast<int>(batch.rows.size());
      scanning_ = batch.rows.size() == CollectionLyricsPage::kLimit && after_ < upper_;
      Q_EMIT Progress(scanned_, total_);
    }
    if (generation.expired()) return;
    Q_EMIT Results(batch.rows, batch.removed);
    if (generation.expired()) return;
    busy_ = false;
    if (!scanning_ && pending_.isEmpty()) Q_EMIT Finished();
    else Next();
  });
  watcher->setFuture(future);

}

QFuture<LyricsScanner::Review> LyricsScanner::Recheck(int id) {
  return OnBackend(backend_.get(), [id](CollectionBackend *backend) {
    return backend->ReadLyricsPage(0, 0, {id});
  }).then(QtFuture::Launch::Async, [](const CollectionLyricsPage &page) {
    if (!page.error.isEmpty() || page.entries.size() != 1) return Review{};
    return Review{page.entries.first(), LyricsAvailability::Classify(page.entries.first())};
  });
}

QFuture<LyricsPersistence::Result> LyricsScanner::Save(const LyricsPersistence::Request &request) {
  return OnBackend(backend_.get(), [request](CollectionBackend *backend) {
    return LyricsPersistence::Save(*backend, request);
  });
}

void LyricsScanner::RequestEdit(const CollectionLyricsTrack &track) {

  if (!generation_) return;
  const std::weak_ptr<Generation> generation = generation_;
  auto *watcher = new QFutureWatcher<Song>(this);
  QObject::connect(watcher, &QFutureWatcher<Song>::finished, this, [this, watcher, track, generation]() {
    watcher->deleteLater();
    if (generation.expired() || watcher->isCanceled()) return;
    const Song song = watcher->result();
    if (song.id() == track.id && song.url() == track.url && song.beginning_nanosec() == track.beginning &&
        song.cue_path() == track.cue_path && song.is_local_collection_song() && !song.unavailable() && song.IsEditable()) {
      Q_EMIT EditReady(song);
    }
    else {
      Q_EMIT EditUnavailable();
    }
  });
  watcher->setFuture(OnBackend(backend_.get(), [id = track.id, generation](CollectionBackend *backend) {
    if (generation.expired()) return Song();
    return backend->GetSongById(id);
  }));

}
