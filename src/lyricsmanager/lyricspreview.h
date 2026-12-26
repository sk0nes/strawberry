// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include "lrcliblookup.h"

class LyricsScanner;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;

class LyricsPreview : public QDialog {
  Q_OBJECT

 public:
  LyricsPreview(SharedPtr<NetworkAccessManager> network, LyricsScanner *scanner, QWidget *parent);
  void Open(const LyricsAvailability::Result &selection);

 protected:
  void hideEvent(QHideEvent *event) override;

 private:
  void ShowResults(const QList<LyricsMatch> &matches, const QString &error);
  void ShowCandidate();

  LrcLibLookup *lookup_;
  LyricsScanner *scanner_;
  QLabel *track_;
  QLabel *status_;
  QTreeWidget *table_;
  QLabel *reasons_;
  QTabWidget *tabs_;
  QPlainTextEdit *plain_;
  QPlainTextEdit *synced_;
  QPushButton *cancel_;
  QList<LyricsMatch> matches_;
  quint64 generation_ = 0;
};
