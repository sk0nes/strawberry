// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDeadlineTimer>
#include <QPointer>
#include <QTimer>
#include "includes/shared_ptr.h"
#include "lyricsmatch.h"

class NetworkAccessManager;
class LyricsProviders;
class QNetworkReply;

// One preview at a time, with a separate rate-limit timer from playback.
class LrcLibLookup : public QObject {
  Q_OBJECT

 public:
  explicit LrcLibLookup(SharedPtr<NetworkAccessManager> network, QObject *parent = nullptr, SharedPtr<LyricsProviders> providers = {});
  ~LrcLibLookup() override;

  void Start(const LyricsAvailability::Result &result);
  void Cancel();

 Q_SIGNALS:
  void Progress(const QString &message);
  void Finished(const QList<LyricsMatch> &matches, const QString &error);

 private:
  void Request(bool alternatives);
  void HandleReply(QNetworkReply *reply, bool alternatives);
  void Finish(const QString &error = {});

  SharedPtr<NetworkAccessManager> network_;
  SharedPtr<LyricsProviders> providers_;
  QPointer<QNetworkReply> reply_;
  QTimer fallback_;
  QDeadlineTimer retry_after_;
  quint64 generation_ = 0;
  CollectionLyricsTrack track_;
  QList<LyricsMatch> matches_;
  bool active_ = false;
};
