// SPDX-License-Identifier: GPL-3.0-or-later
#include "gtest_include.h"

#include <algorithm>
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

}  // namespace
