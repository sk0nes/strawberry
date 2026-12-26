// SPDX-License-Identifier: GPL-3.0-or-later
#include "gtest_include.h"

#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QMessageBox>
#include <QSqlError>
#include <QTemporaryDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTableView>
#include <QTest>
#include <QTreeWidget>
#include <QUrlQuery>
#include "collection/collectionbackend.h"
#include "constants/timeconstants.h"
#include "core/memorydatabase.h"
#include "core/networkaccessmanager.h"
#include "lyrics/letraslyricsprovider.h"
#include "lyrics/locallyrics.h"
#include "lyrics/lrcliblyricsprovider.h"
#include "lyrics/lyricsproviders.h"
#include "lyrics/ovhlyricsprovider.h"
#include "lyrics/songlyricscomlyricsprovider.h"
#include "lyricsmanager/lyricsmanager.h"
#include "lyricsmanager/lyricspreview.h"
#include "lyricsmanager/lyricsscanner.h"

using namespace Qt::Literals::StringLiterals;

namespace {

using Confidence = LyricsMatch::Confidence;

LyricsAvailability::Result Selection() {
  CollectionLyricsTrack track;
  track.artist = u"歌手 & A+"_s;
  track.title = u"カタカナ"_s;
  track.album = u"Album"_s;
  track.length = 190 * kNsecPerSec;
  track.id = 1;
  return {track, LyricsAvailability::State::Missing, LyricsAvailability::State::Missing};
}

QJsonObject Record(int id = 42) {
  const auto track = Selection().track;
  return {{"id"_L1, id}, {"trackName"_L1, track.title}, {"artistName"_L1, track.artist},
          {"albumName"_L1, track.album}, {"duration"_L1, 190.5}, {"instrumental"_L1, false},
          {"plainLyrics"_L1, u"テスト"_s}, {"syncedLyrics"_L1, u"[00:03]テスト"_s}};
}

TEST(LyricsMatchTest, NormalizationSimilarityAndVersions) {
  auto track = Selection().track;
  LyricsMatch::Recording rec;
  rec.fields.artist = u"歌手 ＆ a+"_s;
  rec.fields.title = u"ｶﾀｶﾅ"_s;
  rec.fields.album = u" ALBUM "_s;
  rec.fields.lyrics = u"テスト"_s;
  rec.duration = 192;
  const auto confidence = [&]() { return LyricsMatch::Evaluate(track, rec).confidence; };
  EXPECT_EQ(Confidence::High, confidence());
  rec.duration = 192.1;
  EXPECT_EQ(Confidence::Uncertain, confidence());
  rec.duration = 195;
  EXPECT_EQ(Confidence::Uncertain, confidence());
  rec.duration = 195.1;
  EXPECT_EQ(Confidence::Rejected, confidence());
  rec.duration = 0;
  EXPECT_EQ(Confidence::Uncertain, confidence());
  rec.duration = 190;
  rec.fields.album.clear();
  EXPECT_EQ(Confidence::Uncertain, confidence());
  rec.fields.album = u"Another album"_s;
  EXPECT_EQ(Confidence::Uncertain, confidence());
  rec.fields.album = u"Album (2024 Remastered)"_s;
  EXPECT_EQ(Confidence::Rejected, confidence());
  rec.fields.album = track.album;
  track.title = u"An exceptionally long example recording title"_s;
  for (const auto &suffix : {u" (Live)"_s, u" ライブ"_s, u" (Instrumental)"_s, u" (Demo)"_s, u" (Acoustic)"_s, u" (Remix)"_s}) {
    rec.fields.title = track.title + suffix;
    EXPECT_EQ(Confidence::Rejected, confidence());
  }
  rec.fields.title = track.title + u"s"_s;
  EXPECT_EQ(Confidence::Uncertain, confidence());
  rec.fields.title = track.title;
  rec.fields.artist = u"Unrelated"_s;
  EXPECT_EQ(Confidence::Rejected, confidence());
  track.artist.clear();
  EXPECT_EQ(Confidence::Rejected, confidence());
}

// No transport is opened. Test code controls when each reply completes,
// including late finished signals after an abort.
class Reply : public QNetworkReply {
 public:
  explicit Reply(const QNetworkRequest &request, QObject *parent) : QNetworkReply(parent) {
    setRequest(request);
    setUrl(request.url());
    open(QIODevice::ReadOnly);
  }
  bool aborted = false;
  void abort() override { aborted = true; }

  void Complete(int status, const QByteArray &body, NetworkError error = NoError) {
    body_ = body;
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
    if (status == 429) setRawHeader("Retry-After", "12");
    if (error != NoError) setError(error, u"Test network failure"_s);
    setFinished(true);
    Q_EMIT finished();
  }

 protected:
  qint64 readData(char *data, qint64 max_size) override {
    if (body_.isEmpty()) return -1;
    const auto size = qMin<qint64>(max_size, body_.size());
    std::copy_n(body_.constData(), size, data);
    body_.remove(0, size);
    return size;
  }

 private:
  QByteArray body_;
};

class Network : public NetworkAccessManager {
 public:
  QList<QNetworkRequest> requests;
  QPointer<Reply> current;

 protected:
  QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *) override {
    EXPECT_EQ(GetOperation, op);
    requests.append(request);
    current = new Reply(request, this);
    return current;
  }
};

class LookupTest : public ::testing::Test {
 protected:
  SharedPtr<Network> network = std::make_shared<Network>();
  LrcLibLookup lookup{network};
  QSignalSpy done{&lookup, &LrcLibLookup::Finished};
  QList<LyricsMatch> matches;
  QString error;

  void SetUp() override {
    QObject::connect(&lookup, &LrcLibLookup::Finished, &lookup, [this](const auto &results, const QString &message) {
      matches = results;
      error = message;
    });
  }

  bool Finished() { return !done.isEmpty() || done.wait(3000); }
  bool Fallback() { return QTest::qWaitFor([this]() { return network->requests.size() == 2; }, 3000); }
};

TEST_F(LookupTest, ExactOneRequestNoPersistence) {
  lookup.Start(Selection());
  lookup.Start(Selection());
  ASSERT_EQ(1, network->requests.size());
  const auto request = network->requests.first();
  EXPECT_EQ(u"lrclib.net"_s, request.url().host());
  EXPECT_EQ(u"/api/get"_s, request.url().path());
  EXPECT_FALSE(request.attribute(QNetworkRequest::CacheSaveControlAttribute).toBool());
  EXPECT_TRUE(request.rawHeader("User-Agent").contains("Strawberry"));
  const QUrlQuery query(request.url());
  EXPECT_EQ(Selection().track.artist, query.queryItemValue(u"artist_name"_s, QUrl::FullyDecoded));
  EXPECT_EQ(Selection().track.title, query.queryItemValue(u"track_name"_s, QUrl::FullyDecoded));
  EXPECT_EQ(u"Album"_s, query.queryItemValue(u"album_name"_s));
  EXPECT_EQ(u"190"_s, query.queryItemValue(u"duration"_s));
  network->current->Complete(200, QJsonDocument(Record()).toJson());
  ASSERT_TRUE(Finished());
  EXPECT_TRUE(error.isEmpty());
  ASSERT_EQ(1, matches.size());
  EXPECT_EQ(42, matches.first().recording.id);
  EXPECT_EQ(0.5, matches.first().difference.value_or(-1));
  EXPECT_EQ(Confidence::High, matches.first().confidence);
  EXPECT_TRUE(matches.first().plain && matches.first().synced);
  EXPECT_EQ(1, network->requests.size());
}

TEST_F(LookupTest, FallbackDeduplicatesAndRanks) {
  lookup.Start(Selection());
  auto wrong = Record(17);
  wrong["trackName"_L1] = u"カタカナ (Live)"_s;
  network->current->Complete(200, QJsonDocument(wrong).toJson());
  ASSERT_TRUE(Fallback());
  const auto url = network->requests.last().url();
  EXPECT_EQ(u"/api/search"_s, url.path());
  EXPECT_EQ(2, QUrlQuery(url).queryItems().size());
  auto invalid = Record(23);
  invalid["syncedLyrics"_L1] = u"not timed"_s;
  auto synced_only = Record();
  synced_only["plainLyrics"_L1] = QJsonValue::Null;
  network->current->Complete(200, QJsonDocument(QJsonArray{wrong, invalid, synced_only, synced_only}).toJson());
  ASSERT_TRUE(Finished());
  ASSERT_EQ(3, matches.size());
  EXPECT_EQ(Confidence::High, matches[0].confidence);
  EXPECT_TRUE(matches[0].synced && !matches[0].plain);
  EXPECT_EQ(Confidence::Uncertain, matches[1].confidence);
  EXPECT_TRUE(!matches[1].synced && matches[1].plain);
  EXPECT_EQ(Confidence::Rejected, matches[2].confidence);
}

TEST_F(LookupTest, UncertainExactSurvivesFallbackFailure) {
  lookup.Start(Selection());
  auto item = Record();
  item["syncedLyrics"_L1] = u"[00:00]  "_s;
  network->current->Complete(200, QJsonDocument(item).toJson());
  ASSERT_TRUE(Fallback());
  network->current->Complete(503, {});
  ASSERT_TRUE(Finished());
  ASSERT_EQ(1, matches.size());
  EXPECT_TRUE(matches.first().plain && !matches.first().synced);
  EXPECT_EQ(Confidence::Uncertain, matches.first().confidence);
  EXPECT_TRUE(error.contains(u"503"_s));
}

TEST_F(LookupTest, EmptyFallback) {
  auto selection = Selection();
  selection.track.length = -1;
  selection.track.album.clear();
  lookup.Start(selection);
  ASSERT_EQ(2, QUrlQuery(network->requests.first().url()).queryItems().size());
  network->current->Complete(404, "not found", QNetworkReply::ContentNotFoundError);
  ASSERT_TRUE(Fallback());
  network->current->Complete(200, "[]");
  ASSERT_TRUE(Finished());
  EXPECT_TRUE(error.isEmpty() && matches.isEmpty());
}

TEST_F(LookupTest, Instrumental) {
  lookup.Start(Selection());
  auto item = Record();
  item["instrumental"_L1] = true;
  item["syncedLyrics"_L1] = QJsonValue::Null;
  item["plainLyrics"_L1] = QJsonValue::Null;
  network->current->Complete(200, QJsonDocument(item).toJson());
  ASSERT_TRUE(Finished());
  ASSERT_EQ(1, matches.size());
  EXPECT_TRUE(matches.first().recording.instrumental);
  EXPECT_EQ(Confidence::Rejected, matches.first().confidence);
  EXPECT_EQ(1, network->requests.size());
}

TEST_F(LookupTest, MalformedAndNetworkFailures) {
  for (const auto &body : {"bad", "[]", "{}", R"({"trackName":"T","artistName":"A","plainLyrics":42})"}) {
    done.clear();
    lookup.Start(Selection());
    network->current->Complete(200, body);
    ASSERT_TRUE(Finished());
    EXPECT_FALSE(error.isEmpty());
    EXPECT_TRUE(matches.isEmpty());
  }
  lookup.Start(Selection());
  network->current->Complete(0, {}, QNetworkReply::HostNotFoundError);
  EXPECT_TRUE(error.contains(u"Test network failure"_s));
  lookup.Start(Selection());
  network->current->Complete(500, "<html>");
  EXPECT_TRUE(error.contains(u"500"_s));
  lookup.Start(Selection());
  network->current->Complete(429, "rate limited");
  const auto count = network->requests.size();
  lookup.Start(Selection());
  EXPECT_EQ(count, network->requests.size());
  EXPECT_TRUE(error.contains(u"rate limit"_s));
}

TEST_F(LookupTest, CancelDuringReplyFallbackAndParsing) {
  lookup.Start(Selection());
  auto *old = network->current.data();
  lookup.Cancel();
  EXPECT_TRUE(old->aborted);
  lookup.Start(Selection());
  old->Complete(200, QJsonDocument(Record()).toJson());
  network->current->Complete(404, {});
  lookup.Cancel();
  QTest::qWait(450);
  EXPECT_EQ(2, network->requests.size());
  lookup.Start(Selection());
  network->current->Complete(200, QJsonDocument(Record()).toJson());
  lookup.Cancel();
  lookup.Start(Selection());
  network->current->Complete(200, QJsonDocument(Record(99)).toJson());
  ASSERT_TRUE(Finished());
  EXPECT_EQ(1, done.count());
  ASSERT_EQ(1, matches.size());
  EXPECT_EQ(99, matches.first().recording.id);
}

TEST_F(LookupTest, NoRequestForIneligible) {
  auto selection = Selection();
  selection.plain = LyricsAvailability::State::Cleared;
  lookup.Start(selection);
  selection = Selection();
  selection.synced = LyricsAvailability::State::Cleared;
  lookup.Start(selection);
  selection = Selection();
  selection.track.unavailable = true;
  lookup.Start(selection);
  selection = Selection();
  selection.track.title = u"Unknown Title"_s;
  lookup.Start(selection);
  EXPECT_TRUE(network->requests.isEmpty());
}

TEST(LyricsPreviewTest, SelectionCancellationAndReadOnlyCollection) {
  auto database = std::make_shared<MemoryDatabase>(nullptr);
  auto backend = std::make_shared<CollectionBackend>();
  backend->Init(database, nullptr, Song::Source::Collection, u"songs"_s);
  QSqlQuery query(database->Connect());
  ASSERT_TRUE(query.exec(u"INSERT INTO songs(url,source,artist,title,album,length,lyrics,lyrics_storage_type,unavailable) VALUES "
      "('file:///1',2,'歌手 & A+','カタカナ','Album',190000000000,'Existing',1,0),"
      "('file:///2',2,'Artist','Title','Album',100000000000,NULL,0,0),"
      "('file:///3',2,'Artist','Protected','Album',100000000000,NULL,1,0),"
      "('file:///4',2,'Artist','Unavailable','Album',100000000000,NULL,0,1)"_s));
  auto network = std::make_shared<Network>();
  LyricsManager manager(backend, network);
  manager.show();
  auto *scanner = manager.findChild<LyricsScanner*>();
  auto *preview = manager.findChild<LyricsPreview*>();
  auto *table = manager.findChild<QTableView*>();
  auto *results = manager.findChild<QTreeWidget*>();
  QPushButton *find = nullptr;
  QPushButton *cancel = nullptr;
  for (auto *button : manager.findChildren<QPushButton*>()) {
    if (button->text().startsWith(u"Find Lyrics"_s)) find = button;
    if (button->text() == u"Cancel search"_s) cancel = button;
  }
  ASSERT_TRUE(scanner && preview && table && results && find && cancel);
  QSignalSpy done(scanner, &LyricsScanner::Finished);
  scanner->Start();
  ASSERT_TRUE(done.wait());
  table->selectRow(2);
  EXPECT_FALSE(find->isEnabled());
  table->selectRow(3);
  EXPECT_FALSE(find->isEnabled());
  table->selectRow(1);
  ASSERT_TRUE(find->isEnabled());
  EXPECT_TRUE(network->requests.isEmpty());

  // Simulate a clear on the backend before its notification reaches the model.
  ASSERT_TRUE(query.exec(u"UPDATE songs SET lyrics_storage_type=1 WHERE ROWID=2"_s));
  ASSERT_TRUE(query.exec(u"PRAGMA query_only=ON"_s));
  find->click();
  ASSERT_TRUE(QTest::qWaitFor([&]() { return cancel->isHidden(); }));
  EXPECT_TRUE(network->requests.isEmpty());
  table->selectRow(0);
  EXPECT_FALSE(preview->isVisible());
  find->click();
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->requests.size() == 1; }));
  auto *old = network->current.data();
  table->selectRow(1);
  EXPECT_TRUE(old->aborted);
  EXPECT_FALSE(preview->isVisible());
  old->Complete(200, QJsonDocument(Record(18)).toJson());
  table->selectRow(0);
  find->click();
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->requests.size() == 2; }));
  cancel->click();
  EXPECT_TRUE(network->current->aborted);
  find->click();
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->requests.size() == 3; }));
  network->current->Complete(200, QJsonDocument(Record()).toJson());
  ASSERT_TRUE(QTest::qWaitFor([&]() { return results->topLevelItemCount() == 1; }));
  EXPECT_EQ(u"42"_s, results->topLevelItem(0)->text(8));
  EXPECT_EQ(u"High"_s, results->topLevelItem(0)->text(0));
  EXPECT_EQ(u"0.50 s"_s, results->topLevelItem(0)->text(5));
  const auto panes = preview->findChildren<QPlainTextEdit*>();
  ASSERT_EQ(2, panes.size());
  for (auto *pane : panes) {
    EXPECT_TRUE(pane->isReadOnly());
    EXPECT_TRUE(pane->toPlainText().contains(u"テスト"_s));
  }
  EXPECT_EQ(u"Existing"_s, backend->GetSongById(1).lyrics());
  EXPECT_TRUE(backend->GetSongById(1).synced_lyrics().isEmpty());
  preview->close();
  EXPECT_EQ(0, results->topLevelItemCount());
  for (auto *pane : panes) EXPECT_TRUE(pane->toPlainText().isEmpty());
  find->click();
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->requests.size() == 4; }));
  manager.close();
  EXPECT_FALSE(preview->isVisible());
  EXPECT_TRUE(network->current->aborted);
}

using LyricsPersistence::Status;

class LyricsSaveTest : public ::testing::Test {
 protected:
  QTemporaryDir dir;
  QString path = dir.filePath(u"曲 1.mp3"_s);
  SharedPtr<Database> database;
  SharedPtr<CollectionBackend> backend;
  LyricsPersistence::Request request;

  void TearDown() override { if (database) database->Close(); }

  void Connect() {
    database = std::make_shared<Database>(nullptr, nullptr, dir.filePath(u"test.db"_s));
    backend = std::make_shared<CollectionBackend>();
    backend->Init(database, nullptr, Song::Source::Collection, u"songs"_s);
  }

  void Exec(const QString &sql) {
    QSqlQuery query(database->Connect());
    ASSERT_TRUE(query.exec(sql)) << query.lastError().text().toStdString();
  }

  void SetUp() override {
    ASSERT_TRUE(dir.isValid());
    ASSERT_TRUE(QFile::copy(u":/audio/strawberry.mp3"_s, path));
    Connect();
    QSqlQuery query(database->Connect());
    ASSERT_TRUE(query.prepare(u"INSERT INTO songs(url,source,artist,title,album,length,lyrics,synced_lyrics) "
                             "VALUES (?,2,'歌手 & A+','カタカナ','Album',190000000000,NULL,'')"_s));
    query.addBindValue(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
    ASSERT_TRUE(query.exec());
    request.expected = backend->ReadLyricsPage(0, 0, {1}).entries.first();
    request.recording.fields = LrcLibLyricsProvider::ReadFields(Record());
    request.recording.duration = 190;
    request.plain = request.synced = true;
  }

  Status Save() { return LyricsPersistence::Save(*backend, request).status; }
};

TEST_F(LyricsSaveTest, BothPersistAcrossReopenAndNotifyOnlyAfterCommit) {
  QSignalSpy updates(backend.get(), &CollectionBackend::SongsLyricsChanged);
  EXPECT_EQ(Status::Saved, Save());
  ASSERT_EQ(1, updates.size());
  EXPECT_FALSE(updates.first()[1].toBool());
  EXPECT_FALSE(updates.first()[2].toBool());
  EXPECT_EQ(Status::Conflict, Save());
  EXPECT_EQ(1, updates.size());
  backend.reset();
  database->Close();
  database.reset();
  Connect();
  const auto song = backend->GetSongById(1);
  EXPECT_EQ(request.recording.fields.lyrics, song.lyrics());
  EXPECT_EQ(request.recording.fields.synced_lyrics, song.synced_lyrics());
  EXPECT_EQ(Song::StorageType::Database, song.lyrics_storage_type());
  EXPECT_EQ(Song::StorageType::Database, song.synced_lyrics_storage_type());
}

TEST_F(LyricsSaveTest, IndependentFieldsAndExistingData) {
  request.synced = false;
  ASSERT_EQ(Status::Saved, Save());
  EXPECT_TRUE(backend->GetSongById(1).synced_lyrics().isEmpty());
  request.expected = backend->ReadLyricsPage(0, 0, {1}).entries.first();
  request.recording.fields.lyrics = u"Replacement"_s;
  EXPECT_EQ(Status::Skipped, Save());
  request.plain = false;
  request.synced = true;
  ASSERT_EQ(Status::Saved, Save());
  EXPECT_EQ(u"テスト"_s, backend->GetSongById(1).lyrics());
  EXPECT_EQ(request.recording.fields.synced_lyrics, backend->GetSongById(1).synced_lyrics());
}

TEST_F(LyricsSaveTest, StaleIdentityOwnershipAndReusedRowId) {
  QSignalSpy changes(backend.get(), &CollectionBackend::SongsLyricsChanged);
  Exec(u"CREATE TEMP TABLE original AS SELECT * FROM songs"_s);
  for (const auto &change : {u"lyrics_storage_type=1", u"synced_lyrics_storage_type=1", u"lyrics=' '",
                             u"synced_lyrics='new', synced_lyrics_storage_type=2", u"unavailable=1",
                             u"source=1", u"url='file:///other'", u"beginning=20", u"cue_path='album.cue'",
                             u"title='other'", u"artist='other'", u"album='other'", u"length=30", u"mtime=12"}) {
    Exec(u"UPDATE songs SET "_s + change);
    EXPECT_EQ(Status::Conflict, Save());
    Exec(u"DELETE FROM songs"_s);
    Exec(u"INSERT INTO songs SELECT * FROM original"_s);
  }
  Exec(u"DELETE FROM songs"_s);
  EXPECT_EQ(Status::Conflict, Save());
  Exec(u"INSERT INTO songs SELECT * FROM original"_s);
  Exec(u"UPDATE songs SET ctime=456"_s);
  EXPECT_EQ(Status::Conflict, Save());
  Exec(u"UPDATE songs SET lyrics_storage_type=1"_s);
  request.expected = backend->ReadLyricsPage(0, 0, {1}).entries.first();
  EXPECT_EQ(Status::Skipped, Save());
  EXPECT_TRUE(changes.isEmpty());
}

TEST_F(LyricsSaveTest, ConcurrentEditorWinsBeforeQueuedWrite) {
  LyricsScanner scanner(backend);
  auto future = scanner.Save(request);
  Exec(u"UPDATE songs SET lyrics='Edited',lyrics_storage_type=1"_s);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return future.isFinished(); }));
  EXPECT_EQ(Status::Conflict, future.result().status);
  EXPECT_EQ(u"Edited"_s, backend->GetSongById(1).lyrics());
  EXPECT_TRUE(backend->GetSongById(1).synced_lyrics().isEmpty());
}

TEST_F(LyricsSaveTest, InvalidAndUnconfirmedCandidates) {
  request.recording.fields.synced_lyrics = u"[00:00] "_s;
  request.confirmed_uncertain = true;
  EXPECT_EQ(Status::Skipped, Save());
  request.recording.fields.synced_lyrics = u"invalid"_s;
  EXPECT_EQ(Status::Skipped, Save());
  request.synced = false;
  request.recording.instrumental = true;
  EXPECT_EQ(Status::Skipped, Save());
  request.recording.instrumental = false;
  request.recording.duration = 210;
  EXPECT_EQ(Status::Skipped, Save());
  request.recording.duration = 193;
  request.confirmed_uncertain = false;
  EXPECT_EQ(Status::Skipped, Save());
  request.confirmed_uncertain = true;
  EXPECT_EQ(Status::Saved, Save());
}

TEST_F(LyricsSaveTest, CueDatabaseOnlyPreservesFilesAndOtherTracks) {
  QFile cue(dir.filePath(u"album.cue"_s));
  ASSERT_TRUE(cue.open(QIODevice::WriteOnly));
  cue.close();
  QSqlQuery update(database->Connect());
  ASSERT_TRUE(update.prepare(u"UPDATE songs SET cue_path=?,filetype=0"_s));
  update.addBindValue(cue.fileName());
  ASSERT_TRUE(update.exec());
  Exec(u"INSERT INTO songs (url, source, beginning, cue_path) SELECT url,source,1000,cue_path FROM songs"_s);
  request.expected = backend->ReadLyricsPage(0, 0, {1}).entries.first();
  QFile audio(path);
  ASSERT_TRUE(audio.open(QIODevice::ReadOnly));
  const auto before = audio.readAll();
  audio.close();
  QFile sidecar(dir.filePath(u"曲 1.lrc"_s));
  ASSERT_TRUE(sidecar.open(QIODevice::WriteOnly));
  sidecar.write("keep");
  sidecar.close();
  for (auto storage : {Song::StorageType::Tag, Song::StorageType::File, Song::StorageType::None}) {
    request.destination = storage;
    EXPECT_EQ(Status::Skipped, Save());
  }
  request.destination = Song::StorageType::Database;
  EXPECT_EQ(Status::Saved, Save());
  EXPECT_TRUE(backend->GetSongById(2).lyrics().isEmpty());
  ASSERT_TRUE(audio.open(QIODevice::ReadOnly));
  EXPECT_EQ(before, audio.readAll());
  ASSERT_TRUE(sidecar.open(QIODevice::ReadOnly));
  EXPECT_EQ("keep", sidecar.readAll());
}

TEST_F(LyricsSaveTest, UnindexedMediaAndSidecarChanges) {
  QFile sidecar(dir.filePath(u"曲 1.LRC"_s));
  ASSERT_TRUE(sidecar.open(QIODevice::WriteOnly));
  sidecar.write("[00:01]external");
  sidecar.close();
  EXPECT_EQ(Status::Conflict, Save());
  request.synced = false;
  Exec(u"UPDATE songs SET filesize=1"_s);
  request.expected = backend->ReadLyricsPage(0, 0, {1}).entries.first();
  EXPECT_EQ(Status::Conflict, Save());
  EXPECT_TRUE(backend->GetSongById(1).lyrics().isEmpty());
}

TEST_F(LyricsSaveTest, FailureRollsBackBothFields) {
  QSignalSpy updates(backend.get(), &CollectionBackend::SongsLyricsChanged);
  Exec(u"PRAGMA query_only=ON"_s);
  EXPECT_EQ(Status::Error, Save());
  Exec(u"PRAGMA query_only=OFF"_s);
  // Simulate a storage failure that silently drops the second field.
  Exec(u"CREATE TEMP TRIGGER lose_synced AFTER UPDATE OF synced_lyrics ON songs "
       "BEGIN UPDATE songs SET synced_lyrics=NULL WHERE ROWID=NEW.ROWID; END"_s);
  EXPECT_EQ(Status::Error, Save());
  EXPECT_EQ(request.expected, backend->ReadLyricsPage(0, 0, {1}).entries.first());
  ASSERT_TRUE(QFile::remove(path));
  EXPECT_EQ(Status::Error, Save());
  EXPECT_TRUE(updates.isEmpty());
}

TEST_F(LyricsSaveTest, HighConfidenceNeedsClickAndPreservesChoicesOnRetry) {
  auto network = std::make_shared<Network>();
  LyricsScanner scanner(backend);
  LyricsPreview preview(network, &scanner, nullptr);
  preview.Open(LyricsAvailability::Classify(request.expected));
  auto *results = preview.findChild<QTreeWidget*>();
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->current != nullptr; }));
  network->current->Complete(200, QJsonDocument(Record()).toJson());
  ASSERT_TRUE(QTest::qWaitFor([&]() { return results->topLevelItemCount() == 1; }));
  EXPECT_EQ(request.expected, backend->ReadLyricsPage(0, 0, {1}).entries.first());
  QPushButton *save = nullptr;
  for (auto *button : preview.findChildren<QPushButton*>()) {
    if (button->text() == u"Save Lyrics"_s) save = button;
  }
  ASSERT_TRUE(save);
  for (auto *box : preview.findChildren<QCheckBox*>()) {
    box->setChecked(false);
  }
  EXPECT_FALSE(save->isEnabled());
  for (auto *box : preview.findChildren<QCheckBox*>()) {
    if (box->text() == u"Plain lyrics"_s) box->setChecked(true);
  }
  QSignalSpy feedback(&preview, &LyricsPreview::SaveFeedback);
  Exec(u"PRAGMA query_only=ON"_s);
  save->click();
  EXPECT_FALSE(save->isEnabled());
  ASSERT_TRUE(feedback.wait());
  EXPECT_TRUE(preview.isVisible());
  Exec(u"PRAGMA query_only=OFF"_s);
  save->click();
  ASSERT_TRUE(feedback.wait());
  EXPECT_FALSE(preview.isVisible());
  EXPECT_EQ(request.recording.fields.lyrics, backend->GetSongById(1).lyrics());
  EXPECT_TRUE(backend->GetSongById(1).synced_lyrics().isEmpty());
}

TEST_F(LyricsSaveTest, PreviewConfirmationAndFilteredRefresh) {
  auto network = std::make_shared<Network>();
  LyricsManager manager(backend, network);
  manager.show();
  auto *scanner = manager.findChild<LyricsScanner*>();
  auto *preview = manager.findChild<LyricsPreview*>();
  auto *table = manager.findChild<QTableView*>();
  auto *results = manager.findChild<QTreeWidget*>();
  auto *filter = manager.findChild<QComboBox*>(QString(), Qt::FindDirectChildrenOnly);
  ASSERT_TRUE(scanner && preview && table && results && filter);
  QSignalSpy done(scanner, &LyricsScanner::Finished);
  QSignalSpy feedback(preview, &LyricsPreview::SaveFeedback);
  scanner->Start();
  ASSERT_TRUE(done.wait());
  filter->setCurrentIndex(1);
  table->selectRow(0);
  preview->Open(LyricsAvailability::Classify(request.expected));
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->current != nullptr; }));
  network->current->Complete(404, {});
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->requests.size() == 2; }));
  auto uncertain = Record();
  uncertain["duration"_L1] = 194;
  auto rejected = Record(9);
  rejected["instrumental"_L1] = true;
  network->current->Complete(200, QJsonDocument(QJsonArray{uncertain, rejected}).toJson());
  ASSERT_TRUE(QTest::qWaitFor([&]() { return results->topLevelItemCount() == 2; }));
  QPushButton *save = nullptr;
  for (auto *button : preview->findChildren<QPushButton*>()) {
    if (button->text() == u"Save Lyrics"_s) save = button;
  }
  ASSERT_TRUE(save);
  results->setCurrentItem(results->topLevelItem(1));
  EXPECT_FALSE(save->isEnabled());
  results->setCurrentItem(results->topLevelItem(0));
  ASSERT_TRUE(save->isEnabled());
  for (auto *box : preview->findChildren<QCheckBox*>()) {
    if (box->text() == u"Plain lyrics"_s) box->setChecked(false);
  }
  const auto answer = [preview, save](QMessageBox::StandardButton response) {
    QTimer::singleShot(0, preview, [preview, response]() {
      auto *prompt = preview->findChild<QMessageBox*>();
      ASSERT_TRUE(prompt);
      prompt->button(response)->click();
    });
    save->click();
  };
  answer(QMessageBox::No);
  EXPECT_TRUE(feedback.isEmpty());
  EXPECT_TRUE(backend->GetSongById(1).synced_lyrics().isEmpty());
  answer(QMessageBox::Yes);
  ASSERT_TRUE(QTest::qWaitFor([&]() { return !feedback.isEmpty() && table->model()->rowCount() == 0; }));
  EXPECT_TRUE(backend->GetSongById(1).lyrics().isEmpty());
  EXPECT_EQ(request.recording.fields.synced_lyrics, backend->GetSongById(1).synced_lyrics());
  EXPECT_FALSE(preview->isVisible());
}

class MultiProviderTest : public ::testing::Test {
 protected:
  SharedPtr<Network> network = std::make_shared<Network>();
  SharedPtr<LyricsProviders> providers = std::make_shared<LyricsProviders>();
  LyricsLookup lookup{network, providers};
  LyricsLookup::Options options;
  QList<LyricsMatch> matches;
  QString report;
  QSignalSpy done{&lookup, &LyricsLookup::Finished};

  void SetUp() override {
    providers->AddProvider(new OVHLyricsProvider(network));
    providers->AddProvider(new LrcLibLyricsProvider(network));
    providers->AddProvider(new SongLyricsComLyricsProvider(network));
    QObject::connect(&lookup, &LyricsLookup::Finished, &lookup, [this](const auto &results, const QString &summary) {
      matches = results;
      report = summary;
    });
  }

  bool Finished() { return !done.isEmpty() || done.wait(3000); }
  bool Requests(int count) { return QTest::qWaitFor([&]() { return network->requests.size() == count; }, 3000); }
  void Plain() { network->current->Complete(200, R"({"lyrics":"テスト"})"); }
};

TEST_F(MultiProviderTest, ExplicitPlainOnlyHasNoFabricatedEvidence) {
  options.provider = u"Lyrics.ovh"_s;
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(1));
  EXPECT_EQ(u"api.lyrics.ovh"_s, network->current->url().host());
  EXPECT_FALSE(network->requests.first().attribute(QNetworkRequest::CacheSaveControlAttribute).toBool());
  Plain();
  ASSERT_TRUE(Finished());
  ASSERT_EQ(1, matches.size());
  const auto &m = matches.first();
  EXPECT_EQ(Confidence::Uncertain, m.confidence);
  EXPECT_TRUE(m.plain && !m.synced);
  EXPECT_EQ(options.provider, m.recording.fields.provider);
  EXPECT_TRUE(m.recording.fields.artist.isEmpty() && m.recording.fields.title.isEmpty());
  EXPECT_FALSE(m.difference.has_value());
  auto recording = m.recording;
  recording.fields.title = u"Other (Live)"_s;
  EXPECT_EQ(Confidence::Rejected, LyricsMatch::Evaluate(Selection().track, recording).confidence);
  EXPECT_EQ(1, network->requests.size());
}

TEST_F(MultiProviderTest, DefaultExactStopsAndMissingPlainFallsBack) {
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(1));
  EXPECT_EQ(u"lrclib.net"_s, network->current->url().host());
  network->current->Complete(200, QJsonDocument(Record()).toJson());
  ASSERT_TRUE(Finished());
  ASSERT_EQ(1, matches.size());
  EXPECT_EQ(u"LrcLib"_s, matches.first().recording.fields.provider);
  EXPECT_EQ(1, network->requests.size());
  done.clear();
  auto selection = Selection();
  selection.synced = LyricsAvailability::State::Present;
  selection.track.synced_storage = Song::StorageType::Database;
  lookup.Start(selection, options);
  auto synced = Record();
  synced["plainLyrics"_L1] = QJsonValue::Null;
  network->current->Complete(200, QJsonDocument(synced).toJson());
  ASSERT_TRUE(Requests(3));
  Plain();
  ASSERT_TRUE(Finished());
  EXPECT_EQ(2, matches.size());
  EXPECT_EQ(3, network->requests.size());
}

TEST_F(MultiProviderTest, PrioritySyncedPreferenceAndDuplicateAttribution) {
  options.priority = {u"Lyrics.ovh"_s, u"Lyrics.ovh"_s};
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(1));
  Plain();
  ASSERT_TRUE(Requests(2));
  network->current->Complete(200, QJsonDocument(Record()).toJson());
  ASSERT_TRUE(Finished());
  ASSERT_EQ(2, matches.size());
  EXPECT_EQ(Confidence::High, matches.first().confidence);
  EXPECT_TRUE(matches.first().reasons.join(u' ').contains(u"Lyrics.ovh"_s));
  EXPECT_EQ(u"Lyrics.ovh"_s, matches.last().recording.fields.provider);
  done.clear();
  options.prefer_synced = false;
  lookup.Start(Selection(), options);
  Plain();
  ASSERT_TRUE(Finished());
  EXPECT_EQ(3, network->requests.size());
  EXPECT_EQ(1, matches.size());
}

TEST_F(MultiProviderTest, AllUsesNativeHtmlAndSkipsDisabled) {
  options.all = true;
  providers->ProviderByName(u"Lyrics.ovh"_s)->set_enabled(false);
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(1));
  network->current->Complete(200, QJsonDocument(Record()).toJson());
  ASSERT_TRUE(Requests(2));
  EXPECT_EQ(u"www.songlyrics.com"_s, network->current->url().host());
  network->current->Complete(200, R"(<div id="songLyricsDiv" class="lyrics">Test<br>line</div>)");
  ASSERT_TRUE(Finished());
  ASSERT_EQ(2, matches.size());
  EXPECT_EQ(u"songlyrics.com"_s, matches.last().recording.fields.provider);
  EXPECT_EQ(u"Test\nline"_s, matches.last().recording.fields.lyrics);
  EXPECT_FALSE(providers->ProviderByName(u"Lyrics.ovh"_s)->is_enabled());
}

TEST_F(MultiProviderTest, UnsupportedAndDisabledNeverIssueRequests) {
  auto *lrclib = providers->ProviderByName(u"LrcLib"_s);
  lrclib->set_enabled(false);
  options.provider = lrclib->name();
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Finished());
  EXPECT_TRUE(report.contains(u"disabled"_s));
  options.provider.clear();
  auto selection = Selection();
  selection.plain = LyricsAvailability::State::Present;
  lookup.Start(selection, options);
  EXPECT_TRUE(report.contains(u"No enabled"_s));
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(1));
  EXPECT_EQ(u"api.lyrics.ovh"_s, network->current->url().host());
  EXPECT_FALSE(lrclib->is_enabled());
  lookup.Cancel();
}

TEST_F(MultiProviderTest, NetworkAccessAndRateFailuresAreScoped) {
  options.provider = u"Lyrics.ovh"_s;
  lookup.Start(Selection(), options);
  network->current->Complete(401, {}, QNetworkReply::AuthenticationRequiredError);
  EXPECT_TRUE(report.contains(u"Authentication"_s));
  lookup.Start(Selection(), options);
  network->current->Complete(0, {}, QNetworkReply::HostNotFoundError);
  EXPECT_TRUE(report.contains(u"Network"_s));
  lookup.Start(Selection(), options);
  network->current->Complete(404, {}, QNetworkReply::ContentNotFoundError);
  EXPECT_TRUE(report.contains(u"No results"_s));
  lookup.Start(Selection(), options);
  network->current->Complete(429, {});
  EXPECT_TRUE(report.contains(u"Rate limited"_s));
  lookup.Start(Selection(), options);
  EXPECT_EQ(4, network->requests.size());
  options.provider.clear();
  options.priority = {u"Lyrics.ovh"_s};
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(5));
  EXPECT_EQ(u"lrclib.net"_s, network->current->url().host());
}

TEST_F(MultiProviderTest, CancelDuringTransitionAndIgnoreStaleReply) {
  options.priority = {u"Lyrics.ovh"_s};
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(1));
  network->current->Complete(503, {});
  lookup.Cancel();
  QCoreApplication::processEvents();
  EXPECT_EQ(1, network->requests.size());
  options.provider = u"Lyrics.ovh"_s;
  lookup.Start(Selection(), options);
  auto *old = network->current.data();
  lookup.Start(Selection(), options);
  ASSERT_TRUE(old->aborted);
  old->Complete(200, R"({"lyrics":"old"})");
  EXPECT_TRUE(done.isEmpty());
  Plain();
  ASSERT_TRUE(Finished());
  ASSERT_EQ(1, matches.size());
  EXPECT_EQ(u"テスト"_s, matches.first().recording.fields.lyrics);
}

TEST_F(LyricsSaveTest, NativeProviderPreviewRequiresConfirmationAndSavesOnlyText) {
  auto network = std::make_shared<Network>();
  auto providers = std::make_shared<LyricsProviders>();
  providers->AddProvider(new OVHLyricsProvider(network));
  LyricsScanner scanner(backend);
  LyricsPreview preview(network, &scanner, nullptr, providers);
  preview.Open(LyricsAvailability::Classify(request.expected));
  ASSERT_TRUE(QTest::qWaitFor([&]() { return network->current != nullptr; }));
  network->current->Complete(200, R"({"lyrics":"テスト"})");
  auto *table = preview.findChild<QTreeWidget*>();
  ASSERT_EQ(1, table->topLevelItemCount());
  EXPECT_EQ(u"Lyrics.ovh"_s, table->topLevelItem(0)->text(9));
  EXPECT_EQ(u"Uncertain"_s, table->topLevelItem(0)->text(0));
  request.recording = LyricsMatch::Recording();
  request.recording.fields.provider = u"Lyrics.ovh"_s;
  request.recording.fields.lyrics = u"テスト"_s;
  request.synced = false;
  EXPECT_EQ(Status::Skipped, Save());
  request.confirmed_uncertain = true;
  EXPECT_EQ(Status::Saved, Save());
  EXPECT_EQ(Status::Conflict, Save());
  EXPECT_TRUE(backend->GetSongById(1).synced_lyrics().isEmpty());
}

TEST_F(MultiProviderTest, LetrasVersionEvidenceWithoutArtist) {
  providers->AddProvider(new LetrasLyricsProvider(network));
  options.provider = u"letras.mus.br"_s;
  auto selection = Selection();
  selection.track.title = u"Example"_s;
  lookup.Start(selection, options);
  ASSERT_TRUE(Requests(1));
  network->current->Complete(200, R"html(<script>{"track_name":"Example (Live)"}</script><div class="lyric-original">text</div>)html");
  ASSERT_TRUE(Finished());
  ASSERT_EQ(1, matches.size());
  EXPECT_EQ(u"Example (Live)"_s, matches.first().recording.fields.title);
  EXPECT_EQ(Confidence::Rejected, matches.first().confidence);
}

TEST_F(MultiProviderTest, AuthenticationIsCheckedBeforeDispatch) {
  class RequiresLogin : public OVHLyricsProvider {
   public:
    using OVHLyricsProvider::OVHLyricsProvider;
    bool authentication_required() const override { return true; }
  };
  auto isolated = std::make_shared<LyricsProviders>();
  isolated->AddProvider(new RequiresLogin(network));
  LyricsLookup restricted(network, isolated);
  QSignalSpy results(&restricted, &LyricsLookup::Finished);
  options.provider = u"Lyrics.ovh"_s;
  restricted.Start(Selection(), options);
  ASSERT_EQ(1, results.size());
  EXPECT_TRUE(results.first().last().toString().contains(u"Authentication"_s));
  EXPECT_TRUE(network->requests.isEmpty());
}

TEST_F(LyricsSaveTest, LocalImportAndPasteAreOfflineAndReviewed) {
  QFile file(dir.filePath(u"import.lrc"_s));
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  file.write(u"[00:01]日本語\r\n"_s.toUtf8());
  file.close();
  const auto imported = LocalLyrics::Read(file.fileName(), true);
  ASSERT_TRUE(imported.error.isEmpty());
  EXPECT_EQ(u"[00:01]日本語\n"_s, imported.text);
  EXPECT_FALSE(LocalLyrics::Read(file.fileName(), false).error.isEmpty());
  EXPECT_FALSE(LocalLyrics::Validate(u"bad"_s, true).error.isEmpty());
  EXPECT_FALSE(LocalLyrics::Validate(u" "_s, false).error.isEmpty());
  EXPECT_EQ(u"Plain\ntext"_s, LocalLyrics::Validate(u"Plain\rtext"_s, false).text);
  auto network = std::make_shared<Network>();
  LyricsScanner scanner(backend);
  LyricsPreview preview(network, &scanner, nullptr);
  LyricsSearchResult fields;
  fields.provider = u"Local LRC"_s;
  fields.synced_lyrics = imported.text;
  preview.Open(LyricsAvailability::Classify(request.expected), {}, fields);
  auto *table = preview.findChild<QTreeWidget*>();
  ASSERT_TRUE(QTest::qWaitFor([&]() { return table->topLevelItemCount() == 1; }));
  EXPECT_EQ(u"Uncertain"_s, table->topLevelItem(0)->text(0));
  EXPECT_EQ(fields.provider, table->topLevelItem(0)->text(9));
  EXPECT_TRUE(network->requests.isEmpty());
  EXPECT_EQ(request.expected, backend->ReadLyricsPage(0, 0, {1}).entries.first());
  request.recording = LyricsMatch::Recording();
  request.recording.fields = fields;
  request.plain = false;
  EXPECT_EQ(Status::Skipped, Save());
  request.confirmed_uncertain = true;
  EXPECT_EQ(Status::Saved, Save());
  EXPECT_EQ(imported.text, backend->GetSongById(1).synced_lyrics());
}

TEST_F(MultiProviderTest, DisabledDuringExactFallback) {
  options.provider = u"LrcLib"_s;
  lookup.Start(Selection(), options);
  ASSERT_TRUE(Requests(1));
  network->current->Complete(404, {});
  providers->ProviderByName(options.provider)->set_enabled(false);
  ASSERT_TRUE(Finished());
  EXPECT_EQ(1, network->requests.size());
  EXPECT_TRUE(report.contains(u"disabled"_s));
}

TEST_F(LyricsSaveTest, SourceSelectorRestrictsDispatchAndScanRemainsOffline) {
  auto network = std::make_shared<Network>();
  auto providers = std::make_shared<LyricsProviders>();
  providers->AddProvider(new LrcLibLyricsProvider(network));
  providers->AddProvider(new OVHLyricsProvider(network));
  LyricsManager manager(backend, network, nullptr, providers);
  manager.show();
  auto *scanner = manager.findChild<LyricsScanner*>();
  auto *source = manager.findChild<QComboBox*>(u"lyricsSource"_s);
  auto *table = manager.findChild<QTableView*>();
  ASSERT_TRUE(scanner && source && table);
  QSignalSpy done(scanner, &LyricsScanner::Finished);
  scanner->Start();
  ASSERT_TRUE(done.wait());
  table->selectRow(0);
  EXPECT_EQ(0, source->currentIndex());
  const int ovh = source->findData(u"Lyrics.ovh"_s);
  ASSERT_GT(ovh, 1);
  source->setCurrentIndex(ovh);
  EXPECT_TRUE(network->requests.isEmpty());
  for (auto *button : manager.findChildren<QPushButton*>()) {
    if (button->text().startsWith(u"Find Lyrics"_s)) button->click();
  }
  ASSERT_TRUE(QTest::qWaitFor([&]() { return !network->requests.isEmpty(); }));
  EXPECT_EQ(u"api.lyrics.ovh"_s, network->current->url().host());
  network->current->Complete(404, {});
  QCoreApplication::processEvents();
  EXPECT_EQ(1, network->requests.size());
}

}  // namespace
