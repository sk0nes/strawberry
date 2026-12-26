// SPDX-License-Identifier: GPL-3.0-or-later
#include "lyricslookup.h"

#include <algorithm>
#include <utility>
#include <QDateTime>
#include <QNetworkReply>
#include "lyrics/htmllyricsprovider.h"
#include "lyrics/lyricsproviders.h"
#include "lyrics/ovhlyricsprovider.h"

using namespace Qt::Literals::StringLiterals;

namespace {
QString Unavailable(LyricsProvider *provider) {
  if (!provider || !provider->is_enabled()) return LyricsLookup::tr("Provider disabled or unavailable");
  if (provider->name() == u"azlyrics.com") return LyricsLookup::tr("Third-party provider use excluded by site notice");
  if (provider->authentication_required() && !provider->authenticated()) return LyricsLookup::tr("Authentication required");
  if (provider->name() != u"LrcLib" && !qobject_cast<HtmlLyricsProvider*>(provider) && !qobject_cast<OVHLyricsProvider*>(provider))
    return LyricsLookup::tr("Unsupported provider request workflow");
  return {};
}

bool SameText(const LyricsMatch &a, const LyricsMatch &b) {
  const auto &left = a.recording.fields;
  const auto &right = b.recording.fields;
  return (a.plain && b.plain && left.lyrics.simplified() == right.lyrics.simplified()) ||
         (a.synced && b.synced && left.synced_lyrics.simplified() == right.synced_lyrics.simplified());
}
}  // namespace

LyricsLookup::LyricsLookup(SharedPtr<NetworkAccessManager> network, SharedPtr<LyricsProviders> providers, QObject *parent)
    : QObject(parent), providers_(std::move(providers)), lrclib_(std::move(network), nullptr, providers_) {
  connect(&lrclib_, &LrcLibLookup::Progress, this, &LyricsLookup::Progress);
  connect(&lrclib_, &LrcLibLookup::Finished, this, &LyricsLookup::Complete);
  timeout_.setSingleShot(true);
  connect(&timeout_, &QTimer::timeout, this, [this]() { Complete({}, tr("Request timed out")); });
}

LyricsLookup::~LyricsLookup() { Cancel(); }

QList<LyricsLookup::Source> LyricsLookup::Sources(const QStringList &priority) const {
  if (!providers_) return {{u"LrcLib"_s, true, {}}};
  auto providers = providers_->List();
  std::sort(providers.begin(), providers.end(), [](LyricsProvider *a, LyricsProvider *b) { return a->order() < b->order(); });
  QStringList names = priority;
  names << u"LrcLib"_s;
  for (auto *provider : providers) names << provider->name();
  names.removeDuplicates();
  QList<Source> sources;
  for (const auto &name : names) {
    auto *provider = providers_->ProviderByName(name);
    if (provider) sources.append({name, provider->synced_lyrics(), Unavailable(provider)});
  }
  return sources;
}

void LyricsLookup::StopRequest() {
  timeout_.stop();
  disconnect(connection_);
  if (reply_ && !reply_->isFinished()) reply_->abort();
  reply_.clear();
}

void LyricsLookup::Cancel() {
  ++generation_;
  lrclib_.Cancel();
  StopRequest();
  pending_.clear();
  matches_.clear();
  report_.clear();
}

void LyricsLookup::Start(const LyricsAvailability::Result &selection, const Options &options) {
  Cancel();
  if (!LyricsMatch::Eligible(selection)) {
    Q_EMIT Finished({}, tr("Track unavailable, protected or missing metadata."));
    return;
  }
  selection_ = selection;
  options_ = options;
  if (!options.provider.isEmpty()) pending_ << options.provider;
  else {
    const bool synced_only = selection.plain == LyricsAvailability::State::Present &&
                             selection.synced == LyricsAvailability::State::Missing;
    for (const auto &source : Sources(options.priority)) {
      if (source.unavailable.isEmpty() && (options.all || !synced_only || source.synced)) pending_ << source.name;
    }
  }
  if (pending_.isEmpty()) report_ << tr("No enabled provider supports this search. Check Lyrics settings.");
  Next();
}

void LyricsLookup::Next() {
  if (pending_.isEmpty()) {
    std::stable_sort(matches_.begin(), matches_.end(), [](const auto &a, const auto &b) { return a.confidence < b.confidence; });
    const auto results = std::exchange(matches_, {});
    Q_EMIT Finished(results, report_.join(u" · "_s));
    return;
  }
  current_ = pending_.takeFirst();
  auto *provider = providers_ ? providers_->ProviderByName(current_) : nullptr;
  if (providers_ || current_ != u"LrcLib") {
    const auto reason = Unavailable(provider);
    if (!reason.isEmpty()) return Complete({}, reason);
  }
  if (current_ == u"LrcLib") return lrclib_.Start(selection_);
  if (limits_.contains(current_) && !limits_.value(current_).hasExpired()) {
    return Complete({}, tr("Rate limited. Retry in %1 seconds").arg((limits_.value(current_).remainingTime() + 999) / 1000));
  }

  // These native providers each issue one GET. Their reply remains owned
  // by the provider. Only this request may be aborted, never playback's.
  const int id = providers_->NextId();
  const auto generation = generation_;
  connection_ = connect(provider, &LyricsProvider::SearchFinished, this,
                        [this, generation, id](int completed, const LyricsSearchResults &results) {
    if (generation != generation_ || completed != id) return;
    const auto error = ReplyError();
    QList<LyricsMatch> matches;
    if (error.isEmpty()) {
      for (const auto &fields : results) {
        LyricsMatch::Recording recording;
        recording.fields = fields;
        recording.fields.provider = current_;
        matches << LyricsMatch::Evaluate(selection_.track, recording);
      }
    }
    Complete(matches, error);
  });
  LyricsSearchRequest request;
  request.artist = selection_.track.artist.trimmed();
  request.title = selection_.track.title.trimmed();
  if (auto *html = qobject_cast<HtmlLyricsProvider*>(provider)) reply_ = html->StartSingleSearch(id, request, true);
  else if (auto *ovh = qobject_cast<OVHLyricsProvider*>(provider)) reply_ = ovh->StartSingleSearch(id, request, true);
  if (!reply_) return Complete({}, tr("Provider could not start the search"));
  connect(reply_, &QNetworkReply::readyRead, this, [this, generation, reply = reply_.data()]() {
    if (generation == generation_ && reply_ == reply && reply->bytesAvailable() > 4 * 1024 * 1024) {
      Complete({}, tr("Response too large"));
    }
  });
  timeout_.start(15000);
  Q_EMIT Progress(tr("Searching %1…").arg(current_));
}

QString LyricsLookup::ReplyError() {
  // HTML parsing can finish after the successful reply has been deleted.
  if (!reply_) return {};
  const int code = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (code == 404) return {};
  if (code == 401 || code == 403) return tr("Authentication or access denied");
  if (code == 429) {
    const auto header = reply_->rawHeader("Retry-After");
    qint64 seconds = header.toLongLong();
    if (seconds <= 0) seconds = QDateTime::currentDateTimeUtc().secsTo(QDateTime::fromString(QString::fromLatin1(header), Qt::RFC2822Date));
    if (seconds <= 0) seconds = 60;
    limits_.insert(current_, QDeadlineTimer(qMin(seconds, qint64(2147483647)) * 1000, Qt::PreciseTimer));
    return tr("Rate limited. Retry in %1 seconds").arg(seconds);
  }
  if (code >= 400) return tr("HTTP error %1").arg(code);
  if (reply_->error() != QNetworkReply::NoError) return tr("Network request failed");
  return {};
}

void LyricsLookup::Complete(const QList<LyricsMatch> &matches, const QString &error) {
  StopRequest();
  if (!error.isEmpty() || matches.isEmpty()) {
    report_ << tr("%1 — %2").arg(current_, error.isEmpty() ? tr("No results") : error);
  }
  bool usable = false;
  for (auto match : matches) {
    for (const auto &previous : std::as_const(matches_)) {
      if (previous.recording.fields.provider != match.recording.fields.provider && SameText(previous, match)) {
        match.reasons << tr("Same lyrics text also returned by %1").arg(previous.recording.fields.provider);
        break;
      }
    }
    if (match.confidence != LyricsMatch::Confidence::Rejected && (match.synced || match.plain)) usable = true;
    matches_.append(std::move(match));
  }

  if (!options_.all && usable) {
    const bool want_synced = selection_.synced == LyricsAvailability::State::Missing &&
                             (options_.prefer_synced || selection_.plain == LyricsAvailability::State::Present);
    const bool want_plain = selection_.plain == LyricsAvailability::State::Missing && !want_synced;
    const bool found = std::any_of(matches_.cbegin(), matches_.cend(), [=](const LyricsMatch &m) {
      return m.confidence != LyricsMatch::Confidence::Rejected && (!want_synced || m.synced) && (!want_plain || m.plain);
    });
    if (found) pending_.clear();
    else if (want_synced) {
      // A usable plain fallback already exists. Only try remaining timed sources.
      for (const auto &source : Sources(options_.priority)) if (!source.synced) pending_.removeAll(source.name);
    }
  }
  if (pending_.isEmpty()) return Next();
  QTimer::singleShot(0, this, [this, generation = generation_]() {
    if (generation == generation_) Next();
  });
}
