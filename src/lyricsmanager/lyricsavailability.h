// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "collection/collectionlyrics.h"

namespace LyricsAvailability {

enum class State { Present, Missing, Cleared, Whitespace, Invalid, EmptyTimed, Inconsistent, Unknown };
enum class Group { MissingAll, PlainOnly, SyncedOnly, Complete, Protected, Review, Unavailable, Count };

struct Result {
  CollectionLyricsTrack track;
  State plain = State::Unknown;
  State synced = State::Unknown;

  bool Protected() const;
  bool Invalid() const;
  bool NeedsReview() const;
  Group SummaryGroup() const;
};

State ValidateSynced(const QString &text);
State Classify(const QString &text, Song::StorageType storage, bool synced, bool cue = false);
Result Classify(const CollectionLyricsPage::Entry &entry);

}  // namespace LyricsAvailability
