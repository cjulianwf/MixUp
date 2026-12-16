#ifndef FS_WINDOW_H
#define FS_WINDOW_H

#include "FsGame.h"

#include <QList>
#include <QMainWindow>

class QLabel;
class FsLoading;
class QPushButton;
class QStackedWidget;
class QWidget;

class FsWindow : public QMainWindow
{
  Q_OBJECT

public:
  FsWindow(const QString &baseDir, QWidget *parent = nullptr);

  bool hasGames() const { return !m_games.isEmpty(); }

protected:
  void resizeEvent(QResizeEvent *event) override;
  void closeEvent(QCloseEvent *event) override;

private slots:
  void startMatch();
  void onPlayable();
  void onStageChanged(int stage, const QString &text);
  void onSetupFinished();
  void onWinnerDetected(int player);
  void manualWinner(int player);
  void tooEarly();
  void toggleFullscreen();

private:
  FsGame *pickNext();
  void advance();
  void fitCore();
  void updateLabels();
  void setStatus(const QString &text);

  QString m_baseDir;
  QList<FsGame *> m_games;
  QList<FsGame *> m_setupQueue;
  FsGame *m_current = nullptr;
  int m_round = 0;
  int m_token = 0;
  int m_manualToken = -1; // a hand-scored switch is already on its way
  int m_score[2] = { 0, 0 };
  int m_setupTotal = 0;
  bool m_inSetup = false;

  QStackedWidget *m_stack = nullptr;
  QLabel *m_roundLabel = nullptr;
  QLabel *m_gameLabel = nullptr;
  QLabel *m_scoreLabel = nullptr;
  FsLoading *m_status = nullptr;
  QLabel *m_banner = nullptr;
  QWidget *m_setupBar = nullptr;
  QPushButton *m_startButton = nullptr;
  QPushButton *m_macroButton = nullptr;
  QPushButton *m_p1Button = nullptr;
  QPushButton *m_p2Button = nullptr;
  QPushButton *m_undoButton = nullptr;
};

#endif
