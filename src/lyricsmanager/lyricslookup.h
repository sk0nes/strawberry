// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include "lrcliblookup.h"

class LyricsProviders;

// One selected track. An empty provider selects automatic fallback.
class LyricsLookup : public QObject {
  Q_OBJECT

 public:
  struct Options {
    QString provider;
    QStringList priority;
    bool all = false;
    bool prefer_synced = true;
  };
  struct Source {
    QString name;
    bool synced;
    QString unavailable;
  };

  LyricsLookup(SharedPtr<NetworkAccessManager> network, SharedPtr<LyricsProviders> providers, QObject *parent = nullptr);
  ~LyricsLookup() override;
  QList<Source> Sources(const QStringList &priority) const;
  void Start(const LyricsAvailability::Result &selection, const Options &options);
  void Cancel();

 Q_SIGNALS:
  void Progress(const QString &message);
  void Finished(const QList<LyricsMatch> &matches, const QString &report);

 private:
  void Next();
  void Complete(const QList<LyricsMatch> &matches, const QString &error);
  void StopRequest();
  QString ReplyError();

  SharedPtr<LyricsProviders> providers_;
  LrcLibLookup lrclib_;
  QTimer timeout_;
  QPointer<QNetworkReply> reply_;
  QMetaObject::Connection connection_;
  QHash<QString, QDeadlineTimer> limits_;
  quint64 generation_ = 0;
  LyricsAvailability::Result selection_;
  Options options_;
  QStringList pending_, report_;
  QString current_;
  QList<LyricsMatch> matches_;
};
