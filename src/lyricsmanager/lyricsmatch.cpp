// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricsmatch.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <QRegularExpression>
#include <QSet>
#include "constants/timeconstants.h"

using namespace Qt::Literals::StringLiterals;

namespace {

QString Normalize(const QString &text) {
  static const QRegularExpression separators(uR"([\p{P}\s]+)"_s);
  return text.normalized(QString::NormalizationForm_KC).toCaseFolded().replace(separators, u" "_s).simplified();
}

bool Known(const QString &text) {
  return !text.isEmpty() && text != u"unknown" && text != u"unknown artist" && text != u"unknown title" &&
         text != u"unknown album" && text != u"n a" && text != u"untitled";
}

// Allow modest spelling differences for review only. Bound the quadratic
// comparison and count Unicode code points rather than UTF-16 code units.
bool Similar(const QString &a, const QString &b) {
  if (a.size() > 256 || b.size() > 256) return false;
  const auto x = a.toUcs4();
  const auto y = b.toUcs4();
  const qsizetype limit = std::max(x.size(), y.size()) / 5;
  if (std::abs(x.size() - y.size()) > limit) return false;
  QList<qsizetype> distance(y.size() + 1);
  std::iota(distance.begin(), distance.end(), 0);
  for (qsizetype i = 1; i <= x.size(); ++i) {
    qsizetype diagonal = distance[0];
    distance[0] = i;
    for (qsizetype j = 1; j <= y.size(); ++j) {
      const auto above = distance[j];
      distance[j] = std::min({above + 1, distance[j - 1] + 1, diagonal + (x[i - 1] != y[j - 1])});
      diagonal = above;
    }
  }
  return distance.last() <= limit;
}

QSet<QString> Versions(const QString &name) {
  static const QRegularExpression markers(
      uR"(\b(live|remaster(?:ed)?|instrumental|karaoke|acoustic|remix|mix|demo|edit|extended|alternate|alternative|version|ver|cover|mono|stereo|unplugged|reprise|off vocal)\b|ライブ|ライヴ|リマスター|カラオケ|インスト|アコースティック|リミックス|別バージョン)"_s);
  QSet<QString> versions;
  auto matches = markers.globalMatch(name);
  while (matches.hasNext()) versions.insert(matches.next().captured());
  return versions;
}

}  // namespace

bool LyricsMatch::Eligible(const LyricsAvailability::Result &result) {
  return !result.track.unavailable && !result.Protected() &&
         result.plain != LyricsAvailability::State::Unknown && result.synced != LyricsAvailability::State::Unknown &&
         Known(Normalize(result.track.artist)) && Known(Normalize(result.track.title));
}

LyricsMatch LyricsMatch::Evaluate(const CollectionLyricsTrack &track, const Recording &recording) {

  LyricsMatch match;
  match.recording = recording;
  const auto flag = [&match](Confidence level, const QString &reason) {
    match.confidence = std::max(match.confidence, level);
    match.reasons << reason;
  };
  const auto &fields = recording.fields;
  const auto title = Normalize(track.title);
  const auto artist = Normalize(track.artist);
  const auto album = Normalize(track.album);
  const auto other_title = Normalize(fields.title);
  const auto other_artist = Normalize(fields.artist);
  const auto other_album = Normalize(fields.album);

  // LRCLIB promises both identity fields. A text-only source may supply
  // neither. Compare every supplied field, even when the other is absent.
  const bool strict = fields.provider.isEmpty() || fields.provider == u"LrcLib";
  const auto compare = [&](const QString &local, const QString &remote, const QString &missing,
                           const QString &equal, const QString &similar, const QString &different) {
    if (!Known(local) || !Known(remote)) {
      flag(!strict && Known(local) && remote.isEmpty() ? Confidence::Uncertain : Confidence::Rejected, missing);
    }
    else if (local == remote) match.reasons << equal;
    else if (Similar(local, remote)) flag(Confidence::Uncertain, similar);
    else flag(Confidence::Rejected, different);
  };
  compare(title, other_title, tr("Title unavailable or unreliable"), tr("Title matches"), tr("Similar title"), tr("Title differs"));
  compare(artist, other_artist, tr("Artist unavailable or unreliable"), tr("Artist matches"), tr("Similar artist"), tr("Artist differs"));
  if (!Known(album) || !Known(other_album)) flag(Confidence::Uncertain, tr("Album unavailable"));
  else if (album != other_album) flag(Confidence::Uncertain, tr("Album differs"));
  else match.reasons << tr("Album matches");

  if ((Known(other_title) && Versions(title) != Versions(other_title)) ||
      (Known(album) && Known(other_album) && Versions(album) != Versions(other_album))) {
    flag(Confidence::Rejected, tr("Recording version markers differ"));
  }

  const double seconds = static_cast<double>(track.length) / kNsecPerSec;
  if (seconds > 0 && recording.duration > 0 && std::isfinite(recording.duration)) {
    match.difference = std::abs(seconds - recording.duration);
    if (*match.difference > 5) flag(Confidence::Rejected, tr("Duration differs by more than 5 seconds"));
    else if (*match.difference > 2) flag(Confidence::Uncertain, tr("Outside the 2-second lookup tolerance"));
    else match.reasons << tr("Duration within 2 seconds");
    if (seconds < 1 || seconds > 3600 || recording.duration > 3600 || recording.duration < 1)
      flag(Confidence::Uncertain, tr("Duration outside lookup range"));
  }
  else flag(Confidence::Uncertain, tr("Duration unavailable"));

  match.plain = !fields.lyrics.trimmed().isEmpty();
  if (!fields.synced_lyrics.isEmpty()) {
    match.synced = LyricsAvailability::ValidateSynced(fields.synced_lyrics) == LyricsAvailability::State::Present;
    if (!match.synced) flag(Confidence::Uncertain, tr("Invalid or empty timed lyrics"));
  }
  if (recording.instrumental) {
    flag(Confidence::Rejected, tr("Provider marks this recording as instrumental"));
  }
  else if (!match.plain && !match.synced) flag(Confidence::Rejected, tr("No usable lyrics"));
  return match;

}

QString LyricsMatch::Label() const {
  switch (confidence) {
    case Confidence::High: return tr("High");
    case Confidence::Uncertain: return tr("Uncertain");
    case Confidence::Rejected: return tr("Rejected");
  }
  return {};
}
