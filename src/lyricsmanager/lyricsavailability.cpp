// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricsavailability.h"

#include <algorithm>
#include "utilities/lrcutils.h"

namespace LyricsAvailability {

State Classify(const QString &text, Song::StorageType storage, bool synced, bool cue) {

  using Storage = Song::StorageType;
  switch (storage) {
    case Storage::Database:
      // Both SQL NULL and an empty string may represent an intentional clear.
      if (text.isEmpty()) return State::Cleared;
      break;
    case Storage::File:
      if (!synced || cue) return State::Inconsistent;
      break;
    case Storage::Tag:
    case Storage::None:
      break;
    default:
      return State::Unknown;
  }
  if (text.isEmpty()) return storage == Storage::None ? State::Missing : State::Inconsistent;
  if (text.trimmed().isEmpty()) return State::Whitespace;
  if (storage == Storage::None) return State::Inconsistent;
  return synced ? ValidateSynced(text) : State::Present;

}

State ValidateSynced(const QString &text) {

  const auto lines = Utilities::ParseLRC(text);
  if (!lines) return State::Invalid;
  if (std::none_of(lines->cbegin(), lines->cend(), [](const Utilities::LRCLine &line) {
        return !line.text.trimmed().isEmpty();
      })) return State::EmptyTimed;
  return State::Present;

}

Result Classify(const CollectionLyricsPage::Entry &entry) {

  const auto &track = entry.track;
  return {track, Classify(entry.plain, track.plain_storage, false),
          Classify(entry.synced, track.synced_storage, true, !track.cue_path.isEmpty())};

}

bool Result::Protected() const {
  return plain == State::Cleared || synced == State::Cleared;
}

bool Result::Invalid() const {
  return plain == State::Whitespace || synced == State::Whitespace ||
         synced == State::Invalid || synced == State::EmptyTimed;
}

bool Result::NeedsReview() const {
  return Invalid() || plain == State::Unknown || synced == State::Unknown ||
         plain == State::Inconsistent || synced == State::Inconsistent;
}

Group Result::SummaryGroup() const {

  if (track.unavailable) return Group::Unavailable;
  if (NeedsReview()) return Group::Review;
  if (Protected()) return Group::Protected;
  if (plain == State::Present) return synced == State::Present ? Group::Complete : Group::PlainOnly;
  return synced == State::Present ? Group::SyncedOnly : Group::MissingAll;

}

}  // namespace LyricsAvailability
