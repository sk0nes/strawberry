// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCoreApplication>
#include <QString>

struct LocalLyrics {
  Q_DECLARE_TR_FUNCTIONS(LocalLyrics)

 public:
  QString text;
  QString error;

  static LocalLyrics Read(const QString &filename, bool synced);
  static LocalLyrics Validate(QString lyrics, bool synced);
};
