// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lyricsmatch.h"

class CollectionBackend;

namespace LyricsPersistence {

struct Request {
  CollectionLyricsPage::Entry expected;
  LyricsMatch::Recording recording;
  bool plain = false;
  bool synced = false;
  bool confirmed_uncertain = false;
  Song::StorageType destination = Song::StorageType::Database;
};

enum class Status { Saved, Skipped, Conflict, Error };

struct Result {
  Status status;
  QString message;
};

bool Supported(const LyricsAvailability::Result &selection, Song::StorageType destination);
// Call on the collection backend thread. Selected fields commit together.
Result Save(CollectionBackend &backend, const Request &request);

}  // namespace LyricsPersistence
