#ifndef FS_WINDOW_H
#define FS_WINDOW_H

#include "FsGame.h"
#include "FsMatch.h"

#include <QColor>
#include <QElapsedTimer>
#include <QTimer>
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
class FsReady;
class FsDetectBar;
class FsScoreBar;
class FsWinner;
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

  /// Plays a match: the picked games in random order until someone
  /// reaches the target. `match` may be one picked up again (resume).
  void playMatch(const FsMatch &match);
  const FsMatch &match() const { return m_match; }
  /// Test mode: one game, straight to its ready-up screen. Nothing is scored
  /// or saved, so a match waiting to be resumed stays as it was.
  void testGame(FsGame *game);
  /// How round detection did in the test that just ended, for the game list
  QString testNote() const;
  bool testing() const { return m_testMode; }

  /// A press on Mix-Up's own screens in this window (ready up, match over).
  /// `player` is the controller's FsPad number. False if none is showing.
  bool padPressed(int player, int button);
  bool wantsPad() const;

  /// Games left out of the pool by the game filter, by name
  void setDisabledGames(const QSet<QString> &names) { m_disabled = names; }

signals:
  void logLine(const QString &line);
  void sessionEnded();
  /// True while Mix-Up's screens are up and no game is running (controllers
  /// can drive the menus); false while a game runs or loads
  void menusActive(bool active);
  void rematchRequested();
  void newPicksRequested();
  void changeTargetRequested();
  void menuRequested();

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
  void roundWon(int player);
  void endMatch();
  void startGame(); // from the ready-up screen
  void startWhenReleased(int token, int tries);
  int portForPad(int player) const;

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

  /* The match being played: its picks are the pool */
  FsMatch m_match;
  QList<FsGame *> m_pool;
  bool m_matchMode = false;
  bool m_testMode = false;
  /* F4 in test mode: the emulated processor speed asked for, and for which
   * game boot (each boot starts at 100%) */
  int m_cpuClockPercent = 100;
  const void *m_cpuClockGame = nullptr;
  qint64 m_cpuClockBoot = -1;
  int m_readyToken = -1;
  FsReady *m_ready = nullptr;
  /* Hold Select during a game: its controls, over the game */
  void peekTick();
  void hidePeek();
  FsReady *m_peek = nullptr;
  /* Test mode: whether detection caught each round */
  void detectTick();
  void showVerdict(const QString &result, const QString &detail, const QColor &color);
  void testMark(int player);
  FsDetectBar *m_detect = nullptr;
  int m_testRounds = 0;
  int m_testWinner = 0;
  int m_testMissed = 0;
  bool m_testConfirmed = false;
  QString m_testPlayed, m_verdict, m_verdictDetail;
  QColor m_verdictColor;
  QElapsedTimer m_testSince, m_markSince, m_verdictSince;
  QTimer m_peekTimer;
  bool m_selectToGame = false;
  FsWinner *m_winner = nullptr;
  FsScoreBar *m_scoreBar = nullptr;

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
