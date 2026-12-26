// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QUrl>
#include "core/song.h"

// Indexed metadata only. The two potentially large text fields live for one page.
struct CollectionLyricsTrack {
  bool operator==(const CollectionLyricsTrack &) const = default;
  int id = -1;
  QString artist, title, album;
  QUrl url;
  QString cue_path;
  qint64 beginning = 0;
  qint64 length = -1;
  bool unavailable = false;
  Song::Source source = Song::Source::Unknown;
  int directory_id = -1;
  int filetype = 0;
  qint64 size = -1, ctime = -1, mtime = -1, lrc_mtime = 0;
  Song::StorageType plain_storage = Song::StorageType::None;
  Song::StorageType synced_storage = Song::StorageType::None;
};

struct CollectionLyricsPage {
  static constexpr int kLimit = 320;
  struct Entry {
    bool operator==(const Entry &) const = default;
    CollectionLyricsTrack track;
    QString plain, synced;
  };
  QList<Entry> entries;
  int upper = 0;
  int total = 0;
  QString error;
};
