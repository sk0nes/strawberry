// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>
#include <QCoreApplication>
#include <QStringList>
#include "lyrics/lyricssearchresult.h"
#include "lyricsavailability.h"

struct LyricsMatch {
  Q_DECLARE_TR_FUNCTIONS(LyricsMatch)

 public:
  enum class Confidence { High, Uncertain, Rejected };
  struct Recording {
    qint64 id = 0;
    double duration = 0;
    bool instrumental = false;
    LyricsSearchResult fields;
  };

  Recording recording;
  Confidence confidence = Confidence::High;
  QStringList reasons;
  std::optional<double> difference;
  bool plain = false;
  bool synced = false;

  static bool Eligible(const LyricsAvailability::Result &result);
  static LyricsMatch Evaluate(const CollectionLyricsTrack &track, const Recording &recording);
  QString Label() const;
};
