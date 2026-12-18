#ifndef FS_GAME_H
#define FS_GAME_H

#include <QHash>
#include <QSet>
#include "FsLearner.h"
#include "FsLibrary.h"
#include "FsProfile.h"

#include <QElapsedTimer>
#include <atomic>
#include <mutex>
#include <QObject>
#include <QPointer>
#include <QRetro.h>

class QWidget;

/// What the player is being asked to do right now
enum FsStage
{
  FsStagePlay = 0,   // normal play: nothing to do, the program handles everything
  FsStageRecord = 1, // one-time setup: get to character select, then say so
  FsStageLearn = 2,  // one-time setup: play rounds and say who won
  FsStageManual = 3  // playing, but this game's result can't be detected: score by hand
};

/**
 * One game with its own libretro core, booted fresh every time.
 *
 *  - Setup 1: records the button presses that get from boot to character select.
 *  - Setup 2: learns where the game stores the round result.
 *  - Normal play: replays the recorded presses (fast, muted), hands over at
 *    character select, then watches the learned memory to see who won.
 */
class FsGame : public QObject
{
  Q_OBJECT

public:
  FsGame(const FsRom &rom, const QString &corePath, QObject *parent = nullptr);
  ~FsGame() override;

  const FsRom &rom() const { return m_rom; }
  QRetro *core() const { return m_core; }
  QWidget *widget() const { return m_container; }
  QWidget *createWidget(QWidget *parent);

  bool needsSetup() const;
  int stage() const { return m_stage; }

  bool boot(QString *error = nullptr); // GUI thread
  void shutdown();                     // GUI thread

  /* Requests from the GUI thread; handled at the next frame boundary */
  void requestMacroDone();
  void requestLabel(int player);
  /// F9 during the guided setup steps: "done with this step"
  void requestGuideStep() { m_guideStepRequested = true; }
  void requestUndo();
  void requestPrune();
  void requestTeach(int player); // during play: "player X really won this round, right now"

signals:
  void playable();                                  // the game window should be shown
  void stageChanged(int stage, const QString &text); // instructions for the player
  void setupFinished();
  void winnerDetected(int player); // 1 or 2
  void replayProgress(int percent); // how far the automatic menu replay has got
  void profileChanged();
  void logMessage(const QString &message);

private slots:
  void saveProfile();

private:
  enum Phase
  {
    Idle,
    Recording,
    ReplayMacro,
    Restoring, // loading the saved character-select checkpoint
    Warmup,    // a few idle frames so every start plays out differently
    Learning,
    Playing,
    Done
  };

  void onFrame();
  void recordInput(QRetroInputJoypad *pads, quint32 frame);
  void replayInput(QRetroInputJoypad *pads, quint32 frame);
  void releaseInput(QRetroInputJoypad *pads);
  FsSnapshot captureSnapshot();
  void takeNegative(quint32 frame);
  void takeLabeled(int player, quint32 frame);
  void watchFlips(quint32 frame);
  void clearFlipWatch();
  void learnStatus();
  void enterPhase(Phase phase, quint32 frame);
  void finishLearning(bool manual, quint32 frame);
  QVector<FsCandidate> trueNow(int rule);
  void dropCandidates(const QVector<FsCandidate> &drop);
  void pruneTrueNow();
  void teach(int player);
  void setStage(int stage, const QString &text);

  /* Checkpoint at character select: later loads take seconds instead of minutes */
  QString statePath() const;
  bool checkpointsEnabled() const;
  void restoreState();    // GUI thread (queued from the timing thread)
  void saveCheckpoint();  // GUI thread (queued from the timing thread)
  void fallbackBoot();    // GUI thread: the checkpoint failed, boot the long way
  void handOver(quint32 frame); // character select reached: start play or learning

  FsRom m_rom;
  QString m_corePath;
  QPointer<QRetro> m_core;
  QWidget *m_container = nullptr;
  bool m_booted = false;

  std::mutex m_profileLock;
  FsProfile m_profile;

  std::atomic<int> m_phase{ Idle };
  std::atomic<int> m_stage{ FsStagePlay };
  std::atomic<bool> m_macroDoneRequested{ false };
  std::atomic<int> m_labelRequested{ 0 };
  std::atomic<bool> m_guideStepRequested{ false };
  /* Guided setup: -1 = not running; 0 calm, 1 hands off, 2..5 hits, then done */
  int m_guideStep = -1;
  quint32 m_idleUntil = 0;
  void guideFrame(quint32 frame);
  void guideStatus();
  std::atomic<bool> m_pruneRequested{ false };
  std::atomic<bool> m_undoRequested{ false };
  std::atomic<int> m_teachRequested{ 0 };
  std::atomic<int> m_stateResult{ 0 }; // 0 waiting, 1 loaded, -1 failed
  bool m_restoreState = false;         // this boot starts from the checkpoint
  bool m_skipRestore = false;          // set after a failed checkpoint
  quint32 m_restoreAt = 0;
  int m_restoreTries = 0;
  QElapsedTimer m_bootTimer;
  quint32 m_warmupStart = 0;
  quint32 m_warmupEnd = 0;
  QElapsedTimer m_speedTimer;  // measures the real emulation speed for the log
  quint32 m_speedFrame = 0;

  /* Timing-thread state */
  quint32 m_frame = 0;
  quint32 m_playStart = 0;     // frame at which fighting is expected to begin
  quint32 m_noSampleUntil = 0; // no "normal" samples before this frame
  QVector<FsMacroEvent> m_recorded;
  FsMacroEvent m_last[4];
  size_t m_replayIndex = 0;
  FsMacroEvent m_target[4];
  FsLearner m_learner;
  FsLearner m_learnerBefore; // state before the last answer, for Undo
  bool m_hasBefore = false;
  struct PendingNegative
  {
    quint32 frame;
    FsSnapshot snapshot;
  };
  QVector<PendingNegative> m_pending;

  /* While learning: candidates that go off and then on again in the middle of a
   * fight (a stock lost, a KO, a hit) are not the result. They are dropped once
   * no round end has been reported for FS_NEGATIVE_HOLD frames after. */
  struct PendingFlip
  {
    quint32 frame;
    int player;
    quint64 key;
  };
  QVector<PendingFlip> m_pendingFlips;
  QSet<quint64> m_flipKeys[2];  /* already in m_pendingFlips */
  QSet<quint64> m_offSince[2];  /* read "off" since the last report */
  int m_streak[2] = { 0, 0 };
  bool m_armed = false;
  int m_lowFrames = 0;
  struct TrueSample
  {
    quint32 frame;
    QVector<FsCandidate> trues;
  };
  /* Learned values seen reading "false" during this fight. Only those may count
   * toward a result: a value that is true the whole fight (this stage, these
   * characters) is not a round ending. */
  QSet<quint64> m_seenFalse;
  int m_eligible[2] = { 0, 0 };
  int m_lastHits[2] = { 0, 0 };
  QVector<TrueSample> m_playSamples; // what read as "true" while a fight was certainly going on

  /* Round-win counters while playing: last value read, and the ones that went
   * up by one since the fight began */
  QHash<quint32, int> m_ctrPrev;
  QSet<quint32> m_ctrHit;
  bool counterMode() const { return !zeroMode() && !healthMode() && !m_profile.counters[0].isEmpty() && !m_profile.counters[1].isEmpty(); }
  /* Health / stock bytes while playing: the ones seen above 0 this fight */
  QSet<quint32> m_zeroSeen;
  bool healthMode() const { return !m_profile.health[0].isEmpty() && !m_profile.health[1].isEmpty(); }
  bool zeroMode() const { return !healthMode() && !m_profile.zeros[0].isEmpty() && !m_profile.zeros[1].isEmpty(); }
  QSet<quint32> m_hpSeen;
  QSet<quint64> m_hpEmptied[2]; /* setup: health values that ran out during this fight */
  QSet<quint64> m_hpFull[2];    /* ...after reading above empty in it */
  QSet<quint64> m_hpTwice[2];   /* ...ran out more than once (a stock game) */
  void watchHealth(quint32 frame);
  double readHealth(const FsHealth &h);
};

#endif
