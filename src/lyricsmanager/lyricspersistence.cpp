// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricspersistence.h"

#include <QDateTime>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include "collection/collectionbackend.h"
#include "core/database.h"
#include "core/scopedtransaction.h"
#include "utilities/fileutils.h"
#include "utilities/lrcutils.h"

using namespace Qt::Literals::StringLiterals;

namespace LyricsPersistence {

static QString tr(const char *text) {
  return QCoreApplication::translate("LyricsPersistence", text);
}

bool Supported(const LyricsAvailability::Result &selection, Song::StorageType destination) {
  const auto &track = selection.track;
  return destination == Song::StorageType::Database && track.id > 0 &&
         track.source == Song::Source::Collection && track.url.isLocalFile() &&
         LyricsMatch::Eligible(selection) && !selection.NeedsReview();
}

Result Save(CollectionBackend &backend, const Request &request) {
  using State = LyricsAvailability::State;
  const auto &expected = request.expected;
  const auto &track = expected.track;
  const auto selection = LyricsAvailability::Classify(expected);
  if ((!request.plain && !request.synced) || !Supported(selection, request.destination) ||
      (request.plain && selection.plain != State::Missing) ||
      (request.synced && selection.synced != State::Missing)) {
    return {Status::Skipped, tr("Only missing lyrics on eligible collection tracks can be saved to the database.")};
  }

  // Never trust the preview's cached label or its enabled controls.
  const auto match = LyricsMatch::Evaluate(track, request.recording);
  if (match.confidence == LyricsMatch::Confidence::Rejected ||
      (match.confidence == LyricsMatch::Confidence::Uncertain && !request.confirmed_uncertain) ||
      (request.plain && !match.plain) || (request.synced && !match.synced)) {
    return {Status::Skipped, tr("The recording or selected lyrics are invalid or need confirmation.")};
  }
  const QFileInfo file(track.url.toLocalFile());
  if (!file.isFile() || !file.isReadable()) {
    return {Status::Error, tr("The audio file is missing or unreadable. No lyrics were saved.")};
  }

  // Match the watcher and CueParser time units. A sidecar can appear
  // between indexing and review, before the watcher has delivered its update.
  qint64 mtime = file.lastModified().toSecsSinceEpoch();
  if (!track.cue_path.isEmpty()) {
    const QFileInfo cue(track.cue_path);
    if (!cue.isFile() || !cue.isReadable()) {
      return {Status::Error, tr("The CUE sheet is missing or unreadable.")};
    }
    mtime = qMax(mtime, cue.lastModified().toSecsSinceEpoch());
  }
  else if (request.synced && Utilities::FileMtimeMsec(Utilities::LRCFilename(file.filePath())) != track.lrc_mtime) {
    return {Status::Conflict, tr("The LRC file changed. Update the collection before saving.")};
  }
  if ((track.mtime > 0 && mtime != track.mtime) || (track.size > 0 && track.size != file.size())) {
    return {Status::Conflict, tr("The media changed. Update the collection before saving.")};
  }

  const auto database = backend.db();
  QMutexLocker lock(database->Mutex());
  auto db = database->Connect();
  ScopedTransaction transaction(&db);
  if (!transaction.started()) return {Status::Error, transaction.error()};

  // ReadLyricsPage uses this thread's connection and the recursive database
  // mutex. SQLite cannot upgrade a stale read snapshot to a writer.
  const auto page = backend.ReadLyricsPage(0, 0, {track.id});
  if (!page.error.isEmpty()) return {Status::Error, page.error};
  const Result conflict{Status::Conflict, tr("Track or lyrics changed. Review the track again before saving.")};
  if (page.entries.size() != 1 || page.entries.first() != expected) return conflict;

  // Unlike the playback save, this must check both fields in one statement
  // and fail closed even for an empty field with an unexpected owner.
  QStringList assignments, conditions;
  const auto add = [&](const QString &column) {
    assignments << column + u" = :" + column << column + u"_storage_type = :database";
    conditions << QStringLiteral("(%1 IS NULL OR %1 = '') AND %1_storage_type = :none").arg(column);
  };
  if (request.plain) add(u"lyrics"_s);
  if (request.synced) add(u"synced_lyrics"_s);
  QSqlQuery query(db);
  if (!query.prepare(QStringLiteral("UPDATE %1 SET %2 WHERE ROWID = :id AND source = :source AND unavailable = 0 "
                                   "AND url = :url AND beginning = :beginning AND IFNULL(cue_path, '') = :cue AND %3")
                     .arg(backend.songs_table(), assignments.join(u", "_s), conditions.join(u" AND "_s)))) {
    return {Status::Error, query.lastError().text()};
  }
  query.bindValue(u":id"_s, track.id);
  query.bindValue(u":source"_s, static_cast<int>(Song::Source::Collection));
  query.bindValue(u":url"_s, track.url.toString(QUrl::FullyEncoded));
  query.bindValue(u":beginning"_s, track.beginning);
  query.bindValue(u":cue"_s, track.cue_path.isEmpty() ? u""_s : track.cue_path);
  query.bindValue(u":none"_s, static_cast<int>(Song::StorageType::None));
  query.bindValue(u":database"_s, static_cast<int>(Song::StorageType::Database));
  const auto &fields = request.recording.fields;
  if (request.plain) query.bindValue(u":lyrics"_s, fields.lyrics);
  if (request.synced) query.bindValue(u":synced_lyrics"_s, fields.synced_lyrics);
  if (!query.exec()) return {Status::Error, query.lastError().text()};
  if (query.numRowsAffected() != 1) return conflict;

  const Song saved = backend.GetSongById(track.id);
  if (!saved.is_valid() ||
      saved.lyrics() != (request.plain ? fields.lyrics : expected.plain) ||
      saved.synced_lyrics() != (request.synced ? fields.synced_lyrics : expected.synced) ||
      saved.lyrics_storage_type() != (request.plain ? Song::StorageType::Database : track.plain_storage) ||
      saved.synced_lyrics_storage_type() != (request.synced ? Song::StorageType::Database : track.synced_storage)) {
    return {Status::Error, tr("Could not verify the database update. No lyrics were saved.")};
  }
  if (!transaction.Commit()) return {Status::Error, transaction.error()};
  lock.unlock();
  // Neither field should be copied to tags, regardless of playback preferences.
  Q_EMIT backend.SongsLyricsChanged({saved}, false, false);
  return {Status::Saved, tr("Lyrics saved to the collection database.")};
}

}  // namespace LyricsPersistence
