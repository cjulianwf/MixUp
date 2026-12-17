#ifndef FS_WINDOW_H
#define FS_WINDOW_H

#include "FsGame.h"

#include <QList>
#include <QVector>

#include "QRetroInput.h"
#include "QRetroInputBackend.h"
#include <QSet>
#include <QHash>
#include <QMainWindow>
#include <functional>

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
  const QList<FsGame *> &games() const { return m_games; }
  bool running() const { return m_current != nullptr; }

  /// Start a match with `host` as round 1 (derailleur's "Choose Host")
  void startWithHost(FsGame *host);

  /// Games left out of the pool by the game filter, by name
  void setDisabledGames(const QSet<QString> &names) { m_disabled = names; }

signals:
  void logLine(const QString &line);
  void sessionEnded();

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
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
  void applyPadOrder(FsGame *game);

  QString m_baseDir;
  QList<FsGame *> m_games;
  QList<FsGame *> m_setupQueue;
  FsGame *m_current = nullptr;
  int m_round = 0;
  int m_token = 0;
  int m_manualToken = -1; // a hand-scored switch is already on its way
  int m_score[2] = { 0, 0 };
  int m_setupTotal = 0;
  FsGame *m_host = nullptr;
  QSet<QString> m_disabled;
  bool m_inSetup = false;

  /* Which controller is on each port, kept the same in every game */
  QVector<unsigned> m_padOrder;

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

  /* F5, F6, F7, F9, F10, F11: caught app-wide, whichever window has focus */
  QHash<int, std::function<void()>> m_hotkeys;
};

#endif
