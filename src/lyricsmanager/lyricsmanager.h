// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include "includes/shared_ptr.h"

class CollectionBackend;
class LyricsScanner;
class LyricsPreview;
class NetworkAccessManager;
class LyricsManagerModel;
class LyricsManagerFilter;
class QLabel;
class QProgressBar;
class QPushButton;
class QTableView;
class Song;

class LyricsManager : public QDialog {
  Q_OBJECT

 public:
  explicit LyricsManager(SharedPtr<CollectionBackend> backend, SharedPtr<NetworkAccessManager> network, QWidget *parent = nullptr);

 Q_SIGNALS:
  void EditLyrics(const Song &song);

 protected:
  void hideEvent(QHideEvent *event) override;

 private:
  void UpdateSummary();
  void UpdateSelection();
  void EditSelected();

  LyricsScanner *scanner_;
  LyricsManagerModel *model_;
  LyricsManagerFilter *filter_;
  QTableView *table_;
  QLabel *summary_;
  QLabel *details_;
  QLabel *status_;
  QProgressBar *progress_;
  QPushButton *edit_;
  QPushButton *cancel_;
  QPushButton *find_;
  LyricsPreview *preview_;
};
