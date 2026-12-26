// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include "lyricslookup.h"

class LyricsScanner;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;

class LyricsPreview : public QDialog {
  Q_OBJECT

 public:
  LyricsPreview(SharedPtr<NetworkAccessManager> network, LyricsScanner *scanner, QWidget *parent, SharedPtr<LyricsProviders> providers = {});
  void Open(const LyricsAvailability::Result &selection, const LyricsLookup::Options &options = {},
            const std::optional<LyricsSearchResult> &local = {});
  QList<LyricsLookup::Source> Sources(const QStringList &priority) const { return lookup_->Sources(priority); }

 Q_SIGNALS:
  void SaveFeedback(const QString &message);

 protected:
  void hideEvent(QHideEvent *event) override;

 private:
  void ShowResults(const QList<LyricsMatch> &matches, const QString &error);
  void ShowCandidate();
  void Save();
  void UpdateSaveButton();

  CollectionLyricsPage::Entry expected_;
  LyricsAvailability::Result selection_;
  QCheckBox *save_plain_;
  QCheckBox *save_synced_;
  QPushButton *save_;
  bool saving_ = false;

  LyricsLookup *lookup_;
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
