// SPDX-License-Identifier: GPL-3.0-or-later
#include "lrcliblookup.h"

#include <algorithm>
#include <utility>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QtConcurrentRun>
#include "constants/timeconstants.h"
#include "lyrics/lrcliblyricsprovider.h"
#include "lyrics/lyricsproviders.h"

using namespace Qt::Literals::StringLiterals;

namespace {

constexpr int kMaxBytes = 4 * 1024 * 1024;

struct Parsed {
  QList<LyricsMatch> matches;
  bool malformed = false;
};

Parsed Parse(const QByteArray &bytes, bool alternatives, const CollectionLyricsTrack &track) {
  const auto doc = QJsonDocument::fromJson(bytes);
  if (alternatives ? !doc.isArray() : !doc.isObject()) return {{}, true};
  const QJsonArray records = alternatives ? doc.array() : QJsonArray{doc.object()};
  if (records.size() > 20) return {{}, true};

  Parsed parsed;
  for (const auto &value : records) {
    const auto object = value.toObject();
    const auto nullableString = [](const QJsonValue &field) {
      return field.isUndefined() || field.isNull() || field.isString();
    };
    const auto id = object.value("id"_L1);
    const auto duration = object.value("duration"_L1);
    const auto instrumental = object.value("instrumental"_L1);
    if (!object.value("trackName"_L1).isString() || !object.value("artistName"_L1).isString() ||
        !nullableString(object.value("albumName"_L1)) || !nullableString(object.value("plainLyrics"_L1)) ||
        !nullableString(object.value("syncedLyrics"_L1)) ||
        (!object.contains("plainLyrics"_L1) && !object.contains("syncedLyrics"_L1) && !instrumental.toBool()) ||
        (!instrumental.isUndefined() && !instrumental.isBool()) ||
        (!duration.isUndefined() && !duration.isNull() && !duration.isDouble()) ||
        (!id.isUndefined() && id.toInteger() <= 0)) {
      parsed.malformed = true;
      continue;
    }
    LyricsMatch::Recording recording;
    recording.id = id.toInteger();
    recording.duration = duration.toDouble();
    recording.instrumental = instrumental.toBool();
    recording.fields = LrcLibLyricsProvider::ReadFields(object);
    recording.fields.provider = u"LrcLib"_s;
    parsed.matches.append(LyricsMatch::Evaluate(track, recording));
  }
  return parsed;
}

}  // namespace

LrcLibLookup::LrcLibLookup(SharedPtr<NetworkAccessManager> network, QObject *parent, SharedPtr<LyricsProviders> providers)
    : QObject(parent), network_(std::move(network)), providers_(std::move(providers)) {
  fallback_.setSingleShot(true);
  connect(&fallback_, &QTimer::timeout, this, [this]() { Request(true); });
}

LrcLibLookup::~LrcLibLookup() {
  Cancel();
}

void LrcLibLookup::Cancel() {
  ++generation_;
  active_ = false;
  fallback_.stop();
  matches_.clear();
  if (reply_) {
    auto *reply = reply_.data();
    reply_.clear();
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
  }
}

void LrcLibLookup::Start(const LyricsAvailability::Result &result) {
  if (active_ && track_.id == result.track.id) return;
  Cancel();
  if (!network_ || !LyricsMatch::Eligible(result)) {
    Finish(tr("This track is unavailable, protected or missing reliable metadata."));
    return;
  }
  if (!retry_after_.hasExpired()) {
    Finish(tr("LRCLIB rate limit. Try again in %1 seconds.").arg((retry_after_.remainingTime() + 999) / 1000));
    return;
  }
  active_ = true;
  track_ = result.track;
  Request(false);
}

void LrcLibLookup::Request(bool alternatives) {
  if (providers_) {
    auto *provider = providers_->ProviderByName(u"LrcLib"_s);
    if (!provider || !provider->is_enabled()) return Finish(tr("Provider disabled or unavailable."));
  }
  LyricsSearchRequest request;
  request.title = track_.title.trimmed();
  request.artist = track_.artist.trimmed();
  request.album = track_.album.trimmed();
  if (track_.length >= kNsecPerSec && track_.length <= 3600 * kNsecPerSec) {
    request.duration = qRound64(static_cast<double>(track_.length) / kNsecPerSec);
  }
  auto *reply = network_->get(LrcLibLyricsProvider::PreviewRequest(request, alternatives));
  reply_ = reply;
  connect(reply, &QNetworkReply::finished, this, [this, reply, alternatives, generation = generation_]() {
    if (generation == generation_ && reply == reply_) HandleReply(reply, alternatives);
  });
  connect(reply, &QNetworkReply::readyRead, this, [this, reply]() {
    if (reply->bytesAvailable() <= kMaxBytes) return;
    reply_.clear();
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    Finish(tr("LRCLIB response too large."));
  });
  Q_EMIT Progress(alternatives ? tr("Searching LRCLIB for alternatives…") : tr("Checking LRCLIB for an exact match…"));
}

void LrcLibLookup::HandleReply(QNetworkReply *reply, bool alternatives) {
  reply_.clear();
  reply->disconnect(this);
  reply->deleteLater();
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (status == 429) {
    const qint64 delay = reply->rawHeader("Retry-After").toLongLong();
    const qint64 seconds = delay > 0 ? delay : 60;
    retry_after_.setRemainingTime(qMin(seconds, qint64(2147483647)) * 1000 + QRandomGenerator::global()->bounded(1, 501), Qt::PreciseTimer);
    Finish(tr("LRCLIB rate limit. Wait at least %1 seconds before trying again.").arg(seconds));
    return;
  }
  if (status == 404 && !alternatives) {
    fallback_.start(350);
    Q_EMIT Progress(tr("No exact match. Looking for alternatives…"));
    return;
  }
  if (status == 401 || status == 403) {
    Finish(tr("LRCLIB authentication or access denied."));
    return;
  }
  if (status >= 400) {
    Finish(tr("LRCLIB returned HTTP %1.").arg(status));
    return;
  }
  if (reply->error() != QNetworkReply::NoError || status != 200) {
    Finish(tr("LRCLIB request failed. %1").arg(reply->errorString()));
    return;
  }
  const auto bytes = reply->read(kMaxBytes + 1);
  if (bytes.size() > kMaxBytes) {
    Finish(tr("LRCLIB response too large."));
    return;
  }

  // Parsing synchronized text can be expensive. The worker owns only its
  // inputs. The generation check discards results for previous selections.
  auto *watcher = new QFutureWatcher<Parsed>(this);
  connect(watcher, &QFutureWatcher<Parsed>::finished, this, [this, watcher, alternatives, generation = generation_]() {
    watcher->deleteLater();
    if (generation != generation_) return;
    const auto parsed = watcher->result();
    for (const auto &match : parsed.matches) {
      const auto id = match.recording.id;
      if (id && std::any_of(matches_.cbegin(), matches_.cend(), [id](const LyricsMatch &other) {
            return other.recording.id == id;
          })) continue;
      matches_.append(match);
    }
    if (parsed.malformed) {
      Finish(tr("LRCLIB returned malformed data. Some results may be missing."));
      return;
    }
    if (!alternatives && !matches_.first().recording.instrumental &&
        matches_.first().confidence != LyricsMatch::Confidence::High) {
      fallback_.start(350);
      Q_EMIT Progress(tr("Checking for a closer match…"));
      return;
    }
    Finish();
  });
  watcher->setFuture(QtConcurrent::run(Parse, bytes, alternatives, track_));
}

void LrcLibLookup::Finish(const QString &error) {
  active_ = false;
  std::stable_sort(matches_.begin(), matches_.end(), [](const LyricsMatch &a, const LyricsMatch &b) {
    return a.confidence < b.confidence;
  });
  const auto results = std::exchange(matches_, {});
  Q_EMIT Finished(results, error);
}
