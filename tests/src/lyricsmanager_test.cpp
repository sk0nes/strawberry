// SPDX-License-Identifier: GPL-3.0-or-later
#include "gtest_include.h"

#include <QAbstractItemModelTester>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QSqlError>
#include <QSqlQuery>
#include <QTableView>
#include <QTest>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include "collection/collectionbackend.h"
#include "core/memorydatabase.h"
#include "lyricsmanager/lyricsmanager.h"
#include "lyricsmanager/lyricsmanagermodel.h"
#include "lyricsmanager/lyricsscanner.h"

using namespace Qt::Literals::StringLiterals;

namespace {

using namespace LyricsAvailability;
using Storage = Song::StorageType;

TEST(LyricsAvailabilityTest, ContentAndOwnership) {
  EXPECT_EQ(State::Missing, Classify(QString(), Storage::None, false));
  EXPECT_EQ(State::Cleared, Classify(QString(), Storage::Database, true));
  EXPECT_EQ(State::Cleared, Classify(u""_s, Storage::Database, false));
  EXPECT_EQ(State::Whitespace, Classify(u" \n　"_s, Storage::Tag, false));
  EXPECT_EQ(State::Whitespace, Classify(u"\t"_s, Storage::None, true));
  EXPECT_EQ(State::Present, Classify(u"君の名前を呼ぶ"_s, Storage::Tag, false));
  EXPECT_EQ(State::Present, Classify(u"[00:02.1]世界"_s, Storage::File, true));
  EXPECT_EQ(State::Invalid, Classify(u"[00:65]bad"_s, Storage::Tag, true));
  EXPECT_EQ(State::Invalid, Classify(u"[ar:artist]"_s, Storage::Database, true));
  EXPECT_EQ(State::EmptyTimed, Classify(u"[00:00]\n[00:15.00] "_s, Storage::Database, true));
  EXPECT_EQ(State::Inconsistent, Classify(u"text"_s, Storage::None, false));
  EXPECT_EQ(State::Inconsistent, Classify(QString(), Storage::Tag, true));
  EXPECT_EQ(State::Inconsistent, Classify(u"text"_s, Storage::File, false));
  EXPECT_EQ(State::Inconsistent, Classify(u"[00:00]text"_s, Storage::File, true, true));
  EXPECT_EQ(State::Unknown, Classify(QString(), static_cast<Storage>(77), true));
}

class LyricsManagerTest : public ::testing::Test {
 protected:
  SharedPtr<MemoryDatabase> database = std::make_shared<MemoryDatabase>(nullptr);
  SharedPtr<CollectionBackend> backend = std::make_shared<CollectionBackend>();
  LyricsScanner scanner{backend};
  LyricsManagerModel model;

  void SetUp() override {
    backend->Init(database, nullptr, Song::Source::Collection, u"songs"_s);
    QObject::connect(&scanner, &LyricsScanner::Reset, &model, &LyricsManagerModel::Clear);
    QObject::connect(&scanner, &LyricsScanner::Results, &model, &LyricsManagerModel::Apply);
  }

  void Exec(const QString &sql) {
    QSqlQuery query(database->Connect());
    ASSERT_TRUE(query.exec(sql)) << query.lastError().text().toStdString();
  }

  int Changes() {
    QSqlQuery query(database->Connect());
    EXPECT_TRUE(query.exec(u"SELECT total_changes()"_s));
    EXPECT_TRUE(query.next());
    return query.value(0).toInt();
  }

  void Populate(int count) {
    Exec(QStringLiteral(
        "WITH RECURSIVE seq(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM seq WHERE i < %1) "
        "INSERT INTO songs (url, source, filetype, artist, title, album, length, lyrics, lyrics_storage_type, "
        "synced_lyrics, synced_lyrics_storage_type) "
        "SELECT 'file:///fixture/' || i || '.flac', 2, 2, 'Artist', '世界', 'Album', i*1000000000, "
        "CASE i%4 WHEN 0 THEN '君の名前' WHEN 1 THEN '' WHEN 2 THEN 'Plain' END, "
        "CASE WHEN i%2 = 0 THEN 2 ELSE 0 END, "
        "CASE WHEN i%4 IN (0,3) THEN '[00:02.34]君の名前' || char(10) || '[00:06]世界' END, "
        "CASE WHEN i%4 IN (0,3) THEN 3 ELSE 0 END FROM seq").arg(count));
  }
};

TEST_F(LyricsManagerTest, EmptyCollection) {
  QSignalSpy done(&scanner, &LyricsScanner::Finished);
  scanner.Start();
  ASSERT_TRUE(done.wait());
  EXPECT_EQ(0, model.rowCount());
}

TEST_F(LyricsManagerTest, PagesAndStorage) {
  Populate(325);
  Exec(u"DELETE FROM songs WHERE ROWID=5"_s);
  Exec(u"UPDATE songs SET lyrics=NULL, lyrics_storage_type=1, synced_lyrics='', synced_lyrics_storage_type=1 WHERE ROWID=1"_s);
  Exec(u"UPDATE songs SET unavailable=1 WHERE ROWID=2"_s);
  Exec(u"UPDATE songs SET url='file:///fixture/album.flac', cue_path='album.cue', beginning=ROWID*1000000000 WHERE ROWID IN (3,4)"_s);
  Exec(u"UPDATE songs SET artist=NULL, title='', synced_lyrics_storage_type=99 WHERE ROWID=6"_s);
  const auto first = backend->ReadLyricsPage(0, -1);
  ASSERT_TRUE(first.error.isEmpty());
  ASSERT_EQ(CollectionLyricsPage::kLimit, first.entries.size());
  EXPECT_EQ(324, first.total);
  EXPECT_EQ(321, first.entries.last().track.id);
  EXPECT_EQ(Group::Protected, Classify(first.entries[0]).SummaryGroup());
  EXPECT_EQ(Group::Unavailable, Classify(first.entries[1]).SummaryGroup());
  EXPECT_EQ(first.entries[2].track.url, first.entries[3].track.url);
  EXPECT_NE(first.entries[2].track.beginning, first.entries[3].track.beginning);
  EXPECT_EQ(State::Inconsistent, Classify(first.entries[2]).synced);
  EXPECT_EQ(State::Unknown, Classify(first.entries[4]).synced);
  Exec(u"INSERT INTO songs(url) VALUES ('file:///new')"_s);
  const auto last = backend->ReadLyricsPage(first.entries.last().track.id, first.upper);
  ASSERT_EQ(4, last.entries.size());
  EXPECT_EQ(325, last.entries.last().track.id);
  const auto changed = backend->ReadLyricsPage(0, 0, {1, 5, 6});
  ASSERT_EQ(2, changed.entries.size());
  EXPECT_TRUE(changed.entries.last().track.artist.isEmpty());
}

TEST_F(LyricsManagerTest, CancelRescanAndDestroy) {
  Populate(800);
  QSignalSpy done(&scanner, &LyricsScanner::Finished);
  QSignalSpy progress(&scanner, &LyricsScanner::Progress);
  {
    LyricsScanner temporary(backend);
    temporary.Start();
  }
  scanner.Start();
  scanner.Cancel();
  scanner.Start();
  scanner.Start();
  ASSERT_TRUE(done.wait());
  EXPECT_EQ(1, done.count());
  EXPECT_EQ(3, progress.count());
  EXPECT_EQ(800, model.rowCount());
  QObject::connect(&scanner, &LyricsScanner::Progress, &scanner, [this]() { scanner.Cancel(); });
  scanner.Start();
  ASSERT_TRUE(progress.wait());
  EXPECT_EQ(0, model.rowCount());
  EXPECT_EQ(1, done.count());
}

TEST_F(LyricsManagerTest, ReconcileEditsDeletesAndUnavailableDuringScan) {
  Populate(645);
  QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Fatal);
  QSignalSpy done(&scanner, &LyricsScanner::Finished);
  QObject::connect(&scanner, &LyricsScanner::Progress, &scanner, [this](int scanned, int) {
    if (scanned != CollectionLyricsPage::kLimit) return;
    backend->UpdateSongLyrics(1, false, u"Edited"_s, static_cast<int>(Storage::Database), false, false);
    backend->MarkSongsUnavailable({backend->GetSongById(2)});
    backend->DeleteSongs({backend->GetSongById(3)});
    Exec(u"INSERT INTO songs(url, source) VALUES ('file:///new', 2)"_s);
    Q_EMIT backend->SongsAdded({backend->GetSongById(646)});
  });
  scanner.Start();
  ASSERT_TRUE(done.wait());
  ASSERT_EQ(645, model.rowCount());
  EXPECT_EQ(State::Present, model.Row(0).plain);
  EXPECT_EQ(Group::Unavailable, model.Row(1).SummaryGroup());
  EXPECT_EQ(4, model.Row(2).track.id);
  EXPECT_EQ(646, model.Row(644).track.id);
  backend->MarkSongsUnavailable({backend->GetSongById(2)}, false);
  ASSERT_TRUE(done.wait());
  EXPECT_FALSE(model.Row(1).track.unavailable);
}

TEST_F(LyricsManagerTest, DialogFilteringEditingAndClose) {
  Populate(8);
  Exec(u"UPDATE songs SET unavailable=1 WHERE ROWID=8"_s);
  Exec(u"UPDATE songs SET lyrics_storage_type=1 WHERE ROWID=5"_s);
  Exec(u"UPDATE songs SET synced_lyrics='invalid' WHERE ROWID=7"_s);
  LyricsManager manager(backend, nullptr);
  manager.show();
  EXPECT_FALSE(manager.isModal());
  auto *worker = manager.findChild<LyricsScanner*>();
  auto *table = manager.findChild<QTableView*>();
  auto *combo = manager.findChild<QComboBox*>();
  auto *search = manager.findChild<QLineEdit*>();
  QPushButton *edit = nullptr;
  QPushButton *scan = nullptr;
  for (auto *button : manager.findChildren<QPushButton*>()) {
    if (button->text().startsWith(u"Edit Lyrics"_s)) edit = button;
    if (button->text() == u"Scan Collection"_s) scan = button;
  }
  ASSERT_TRUE(worker && table && combo && search && edit && scan);
  QSignalSpy done(worker, &LyricsScanner::Finished);
  QSignalSpy edited(&manager, &LyricsManager::EditLyrics);
  scan->click();
  ASSERT_TRUE(done.wait());
  ASSERT_EQ(8, table->model()->rowCount());
  const QList<int> expected{8, 1, 4, 3, 2, 1, 1, 1, 1, 1, 1};
  ASSERT_EQ(expected.size(), combo->count());
  for (int i = 0; i < combo->count(); ++i) {
    combo->setCurrentIndex(i);
    EXPECT_EQ(expected[i], table->model()->rowCount()) << combo->currentText().toStdString();
  }
  table->selectRow(0);
  EXPECT_FALSE(edit->isEnabled());
  combo->setCurrentIndex(0);
  search->setText(u"世界"_s);
  EXPECT_EQ(8, table->model()->rowCount());
  search->setText(u"absent"_s);
  EXPECT_EQ(0, table->model()->rowCount());
  search->clear();
  table->sortByColumn(LyricsManagerModel::Duration, Qt::AscendingOrder);
  table->selectRow(0);
  ASSERT_TRUE(edit->isEnabled());
  edit->click();
  ASSERT_TRUE(edited.wait());
  EXPECT_EQ(1, edited.first().first().value<Song>().id());
  scan->click();
  manager.close();
  QCoreApplication::processEvents();
  EXPECT_EQ(0, table->model()->rowCount());
  manager.show();
  scan->click();
  ASSERT_TRUE(done.wait());
  EXPECT_EQ(8, table->model()->rowCount());
}

TEST_F(LyricsManagerTest, LargeReadOnlyScan) {
  for (int size : {1000, 10000, 50000}) {
    Exec(u"DELETE FROM songs"_s);
    Populate(size);
    const int before = Changes();
    Exec(u"PRAGMA query_only=ON"_s);
    QSignalSpy done(&scanner, &LyricsScanner::Finished);
    QElapsedTimer timer;
    qint64 first = -1;
    const auto connection = QObject::connect(&scanner, &LyricsScanner::Results, &scanner, [&]() {
      if (first < 0) first = timer.nsecsElapsed();
    });
    timer.start();
    scanner.Start();
    ASSERT_TRUE(done.wait(30000));
    qInfo() << size << "tracks, first page (us)" << first / 1000 << "total (us)" << timer.nsecsElapsed() / 1000;
    QObject::disconnect(connection);
    EXPECT_EQ(size, model.rowCount());
    EXPECT_EQ(size / 4, model.Count(Group::MissingAll));
    EXPECT_EQ(size / 4, model.Count(Group::PlainOnly));
    EXPECT_EQ(size / 4, model.Count(Group::SyncedOnly));
    EXPECT_EQ(size / 4, model.Count(Group::Complete));
    EXPECT_EQ(before, Changes());
    Exec(u"PRAGMA query_only=OFF"_s);
  }
}

TEST_F(LyricsManagerTest, RejectStaleEditAndReset) {
  Populate(2);
  QSignalSpy done(&scanner, &LyricsScanner::Finished);
  QSignalSpy rejected(&scanner, &LyricsScanner::EditUnavailable);
  scanner.Start();
  ASSERT_TRUE(done.wait());
  scanner.RequestEdit(model.Row(0).track);
  Exec(u"UPDATE songs SET url='file:///replaced.flac' WHERE ROWID=1"_s);
  ASSERT_TRUE(rejected.wait());
  Exec(u"DELETE FROM songs"_s);
  Q_EMIT backend->DatabaseReset();
  ASSERT_TRUE(done.wait());
  EXPECT_EQ(0, model.rowCount());
}

TEST_F(LyricsManagerTest, QueryFailureIsNotAnEmptyCollection) {
  Exec(u"DROP TABLE songs"_s);
  QSignalSpy failed(&scanner, &LyricsScanner::Failed);
  QSignalSpy done(&scanner, &LyricsScanner::Finished);
  scanner.Start();
  ASSERT_TRUE(failed.wait());
  EXPECT_FALSE(failed.first().first().toString().isEmpty());
  EXPECT_TRUE(done.isEmpty());
}

TEST(LyricsManagerThreadTest, FileBackedCollectionWithTimedLyrics) {
  QTemporaryDir directory;
  ASSERT_TRUE(directory.isValid());
  auto database = std::make_shared<Database>(nullptr, nullptr, directory.filePath(u"music.db"_s));
  auto backend = std::make_shared<CollectionBackend>();
  backend->Init(database, nullptr, Song::Source::Collection, u"songs"_s);
  {
    QSqlQuery query(database->Connect());
    ASSERT_TRUE(query.prepare(u"WITH RECURSIVE seq(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM seq WHERE i < 10000) "
        "INSERT INTO songs (url, source, artist, title, album, length, synced_lyrics, synced_lyrics_storage_type) "
        "SELECT 'file:///media/' || i, 2, 'Artist', 'Song ' || i, 'Album', 240000000000, ?, 3 FROM seq"_s));
    QString text;
    for (int i = 0; i < 40; ++i) text += QStringLiteral("[0%1:%2.00]君の名前を呼ぶ — line %3\n").arg(i / 10).arg(i % 10 * 6).arg(i);
    query.addBindValue(text);
    ASSERT_TRUE(query.exec());
  }

  LyricsManager manager(backend, nullptr);
  manager.show();
  auto *scanner = manager.findChild<LyricsScanner*>();
  auto *table = manager.findChild<QTableView*>();
  ASSERT_TRUE(scanner && table);
  QSignalSpy done(scanner, &LyricsScanner::Finished);
  QThread db_thread;
  auto *owner = backend->thread();
  backend->moveToThread(&db_thread);
  db_thread.start();
  QMetaObject::invokeMethod(backend.get(), [&]() {
    QSqlQuery query(database->Connect());
    EXPECT_TRUE(query.exec(u"PRAGMA query_only=ON"_s));
  }, Qt::BlockingQueuedConnection);

  QTimer heartbeat;
  QSignalSpy ticks(&heartbeat, &QTimer::timeout);
  heartbeat.start(10);
  QElapsedTimer timer;
  qint64 first = -1;
  QObject::connect(scanner, &LyricsScanner::Results, scanner, [&]() {
    if (first < 0) first = timer.nsecsElapsed();
  });
  timer.start();
  scanner->Start();
  EXPECT_TRUE(done.wait(30000));
  qInfo() << "10000 tracks with 40 timed lines, first page (us)" << first / 1000
          << "total (us)" << timer.nsecsElapsed() / 1000 << "GUI timer ticks" << ticks.count();
  EXPECT_FALSE(ticks.isEmpty());
  EXPECT_EQ(10000, table->model()->rowCount());
  QMetaObject::invokeMethod(backend.get(), [&]() {
    database->Close();
    backend->moveToThread(owner);
  }, Qt::BlockingQueuedConnection);
  db_thread.quit();
  db_thread.wait();
  database->Close();
}

}  // namespace
