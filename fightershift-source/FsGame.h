#ifndef FS_GAME_H
#define FS_GAME_H

#include <QHash>
#include <QSet>
#include "FsLearner.h"
#include "FsLibrary.h"
#include "FsProfile.h"

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <atomic>
#include <mutex>
#include <QObject>
#include <QPointer>
#include <QRetro.h>

#define FS_NEGATIVE_EVERY 180        // frames between "normal gameplay" samples (3 s)
#define FS_FIGHT_GUARD 900           // ignore results for 15 s after character select

class QWidget;

/// What a game still needs before it can start at character select by itself
enum FsSetupNeed
{
  FsSetupReady = 0,
  FsSetupFull,       // first time: F9 at character select, then who won
  FsSetupMenus,      // F9 at character select (who won is already known)
  FsSetupWinner,     // who won still has to be learned
  FsSetupQuickStart  // was set up, but its quick start is gone or is another core's: F9 again
};

/// What the player is being asked to do right now
enum FsStage
{
  FsStagePlay = 0,   // normal play: nothing to do, the program handles everything
  FsStageRecord = 1, // one-time setup: get to character select, then say so
  FsStageLearn = 2,  // one-time setup: play rounds and say who won
  FsStageManual = 3, // playing, but this game's result can't be detected: score by hand
  FsStageAuto = 4    // one-time setup: Mix-Up plays the fights itself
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
  /// Games that move with the stick themselves (3D arenas): there the left
  /// stick stays analog instead of also pressing the D-pad
  static bool usesAnalogStick(const QString &matchKey);
  /// GameCube games that only move with the D-pad: the left stick presses it too
  static bool ignoresStick(const QString &matchKey);
  /// Dreamcast games that move with the D-pad and turn with the analog stick:
  /// there the left stick presses the D-pad and the right stick is the
  /// game's analog stick
  static bool turnsWithStick(const QString &matchKey);

  FsGame(const FsRom &rom, const QString &corePath, QObject *parent = nullptr);
  ~FsGame() override;

  const FsRom &rom() const { return m_rom; }
  QRetro *core() const { return m_core; }
  QWidget *widget() const { return m_container; }
  QWidget *createWidget(QWidget *parent);

  bool needsSetup() const;
  /// The same, and also whether the quick start is there and loads in the core
  /// in use. Looks at files, so not for every repaint.
  FsSetupNeed setupNeed() const;

  /* Test mode: what round detection sees right now (GUI thread) */
  /// True while it is watching for a round to end
  bool detectLive() const { return m_phase.load() == Playing; }
  /// Seconds left of the start-of-fight period in which nothing counts
  int detectWait() const { return m_liveWait.load(); }
  /// Built-in fixed addresses: 1 beaten, 0 still in, -1 unreadable; -2 for
  /// games that detect rounds another way
  int detectLost(int player) const { return m_liveLost[player == 2].load(); }
  /// The player was seen still in the fight, so "beaten" can count
  bool detectSeenIn(int player) const { return m_liveSeen[player == 2].load(); }
  /// After a result: watch for the next one instead of waiting to be closed
  void keepDetecting() { m_rearmRequested = true; }
  /// Test mode (Dolphin games): run the emulated GameCube / Wii processor at
  /// this percent of its real speed, from the next frame. Any thread.
  void requestCpuClock(int percent) { m_cpuClockRequested = percent; }
  bool isDolphin() const { return m_rom.core == QLatin1String("dolphin"); }
  /// Counts boots, so the GUI can tell a new boot of the same game
  qint64 bootCount() const { return m_bootCount; }
  int stage() const { return m_stage; }

  bool boot(QString *error = nullptr); // GUI thread
  void shutdown();                     // GUI thread

  /* Requests from the GUI thread; handled at the next frame boundary */
  void redoMenuSteps();
  void requestMacroDone();
  void requestLabel(int player);
  /// F9 during the guided setup steps: "done with this step"
  void requestGuideStep();
  /// The setup bot is waiting for the player to start a fight and press F9
  bool botWaiting() const { return m_bot == BotWaitFight; }
  void requestUndo();
  void requestPrune();
  void requestTeach(int player); // during play: "player X really won this round, right now"
  /* F5/F6 in a game with no built-in game file: save memory snapshots of
   * this fight (start, a few seconds before, now) to snapshots/<game>/ */
  void requestSnapshot(int player);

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
  FsSnapshot captureSnapshot(quint32 maxBytes = 0);
  void snapshotFrame(int phase, quint32 frame);
  void takeNegative(quint32 frame);
  void takeLabeled(int player, quint32 frame, const FsSnapshot *snapshot = nullptr);
  void applyLabel(int label, quint32 frame, const FsSnapshot *snapshot);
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
  bool checkpointUsable() const;
  bool checkpointFits(const QString &made, bool *otherBuild) const;
  void restoreState();    // GUI thread (queued from the timing thread)
  void saveCheckpoint();  // GUI thread (queued from the timing thread)
  void fallbackBoot();    // GUI thread: the checkpoint failed, boot the long way
  void handOver(quint32 frame); // character select reached: start play or learning

  FsRom m_rom;
  QString m_corePath;
  QPointer<QRetro> m_core;
  QWidget *m_container = nullptr;
  bool m_booted = false;
  bool m_builtin = false; // rules came from Mix-Up's built-in game files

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
  std::atomic<int> m_cpuClockRequested{ 0 }; // percent, 0 = no change asked
  int m_cpuClock = 100;                       // emulated processor speed in percent
  qint64 m_bootCount = 0;
  std::atomic<int> m_stateResult{ 0 }; // 0 waiting, 1 loaded, -1 failed
  bool m_restoreState = false;         // this boot starts from the checkpoint
  bool m_skipRestore = false;          // set after a failed checkpoint
  bool m_loadFailed = false;           // the next boot is because a checkpoint didn't load
  bool m_keepCheckpoint = false;       // this boot is: leave the checkpoint and the macro alone
  quint32 m_restoreAt = 0;
  bool m_restoreAtSet = false;         // m_restoreAt comes from mixup.ini (a test)
  int m_restoreTries = 0;
  QElapsedTimer m_bootTimer;
  quint32 m_warmupStart = 0;
  quint32 m_warmupEnd = 0;
  QElapsedTimer m_speedTimer;  // measures the real emulation speed for the log
  quint32 m_speedFrame = 0;
  int m_slowReadings = 0; // speed readings below full speed in a row

  /* Timing-thread state */
  quint32 m_frame = 0;
  quint32 m_playStart = 0;     // frame at which fighting is expected to begin
  quint32 m_noSampleUntil = 0; // no "normal" samples before this frame
  /* Snapshot recording (games with no built-in game file) */
  std::atomic<int> m_snapRequested{ 0 };
  FsSnapshot m_snapEarly;
  FsSnapshot m_snapRecent[2];
  quint32 m_snapEarlyFrame = 0;
  quint32 m_snapRecentFrame[2] = { 0, 0 };
  quint32 m_snapFrom = 0; // fight start, or the last result
  bool m_snapPhase = false;
  int m_snapSaved = -1;  // results saved for this game so far (-1 = not counted yet)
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
  /* Built-in game files with fixed addresses (derailleur-style): who won is
   * read straight from the game's own memory, nothing learned */
  FsFixed m_fixed;
  bool fixedMode() const { return m_fixed.valid(); }
  bool m_fixedAlive[2] = { false, false }; /* the player was seen not lost this fight */
  int m_fixedLast[2] = { -2, -2 };         /* last state logged: -1 unreadable, 0 in, 1 lost */
  QHash<int, double> m_fixedBase;         /* "rises" tests: the counter at the start of this fight */
  int m_fixedDraw = 0;                     /* frames in a row that both players read as lost */
  int m_fixedLogs = 0;                     /* "fixed:" lines this fight (capped) */
  bool readFixed(const FsFixedValue &v, double *out);
  bool readFixedU32(quint32 addr, quint32 *out);
  void applyPatches(quint32 frame);
  std::atomic<int> m_liveWait{ 0 };
  std::atomic<int> m_liveLost[2] = { { -2 }, { -2 } };
  std::atomic<bool> m_liveSeen[2] = { { false }, { false } };
  std::atomic<bool> m_rearmRequested{ false };
  int m_patchState = 0; // 0 not checked yet, 1 the disc matches, -1 it does not
  quint32 fixedAddress(quint32 addr) const;
  int fixedLost(int player);
  int fixedGroupLost(int player, int group); /* 1 lost, 0 not, -1 unreadable */
  QString fixedDescribe(int player);
  QString fixedShow();
  bool healthMode() const { return !m_profile.health[0].isEmpty() && !m_profile.health[1].isEmpty(); }
  bool zeroMode() const { return !healthMode() && !m_profile.zeros[0].isEmpty() && !m_profile.zeros[1].isEmpty(); }
  QSet<quint32> m_hpSeen;
  QSet<quint64> m_hpEmptied[2]; /* setup: health values that ran out during this fight */
  QSet<quint64> m_hpFull[2];    /* ...after reading above empty in it */
  QSet<quint64> m_hpTwice[2];   /* ...ran out more than once (a stock game) */
  void watchHealth(quint32 frame);
  double readHealth(const FsHealth &h);

  /* Automatic setup (FsBot.cpp): Mix-Up plays the fights itself */
  enum BotStep
  {
    BotOff = 0,
    BotWaitFight, // the player starts a fight and presses F9
    BotSaving,    // saving that moment
    BotLoading,   // going back to it
    BotSettle,    // a few idle frames after going back
    BotIdle,      // hands off: what changes by itself isn't health
    BotMove,      // one player walks right then left: where each player stands
    BotHit,       // one player attacks, the other stands still
    BotPrime,     // the loser lands a hit first (rounds or stocks?)
    BotConfirm,   // one player's health candidates set low: the ones that run out and come back are the health
    BotFight,     // the winner attacks until the loser's health runs out
    BotAfterKO,   // the result is read; rounds or stocks is decided
    BotVerify,    // a check fight at normal speed, watched like a real match
    BotFailed     // gave up: the setup by hand
  };
  bool botEnabled() const;
  void botBegin();
  void botStatus();
  void botPads(QRetroInputJoypad *pads, int attacker, quint32 frame);
  void botRelease(QRetroInputJoypad *pads);
  bool botOut(int player);
  void botSteer(int target, quint32 frame);
  int botSide(int player);
  double botDistance();
  void botWeaken(int player);
  QVector<FsHealth> botWriteList(int player);
  bool botWriteOut(int player);
  void botCheckWrites(quint32 frame);
  void botHands(QRetroInputJoypad *pads, int attacker, int target, quint32 frame);
  void botPreferWhole(QVector<FsHealth> &list) const;
  bool botPlausible(const FsHealth &h, double start) const;
  void botConfirmQueue();
  void botConfirmNext(quint32 frame);
  bool botConfirmFrame(QRetroInputJoypad *pads, quint32 frame);
  void botStockScan(int loser, const FsSnapshot &before, const FsSnapshot &after);
  int botStocksLeft(int player);
  void botLastStock(int player);
  double botHealth(int player);
  void botSaveState();  // GUI thread
  void botLoadState();  // GUI thread
  void botLoad(int next, quint32 frame);
  void botStart(int next, quint32 frame);
  void botFail(const QString &reason, quint32 frame);
  void botFinish(quint32 frame);
  void botStartVerify(quint32 frame);
  bool botFrame(QRetroInputJoypad *pads, quint32 frame);
  bool botVerifyFrame(QRetroInputJoypad *pads, quint32 frame);
  void reportWinner(int winner);
  bool botActive() const { return m_bot != BotOff && m_bot != BotFailed; }

  int m_bot = BotOff;
  int m_botNext = BotOff;
  std::atomic<int> m_botStateResult{ 0 };
  std::atomic<bool> m_botStepRequested{ false };
  QByteArray m_fightState;
  QRandomGenerator m_botRng;
  quint32 m_botStepStart = 0;
  quint32 m_botSegment = 0;
  int m_botDir = 0;
  bool m_botAttack = false;
  unsigned m_botButton = 0;
  bool m_botFlip = false;
  quint32 m_botSteerFrame = 0;
  double m_botSteerHp = 0;
  int m_botRun = 0;
  int m_botHitStep = 0;
  int m_botHits[2] = { 0, 0 };
  int m_botHitSteps = 0; // health steps that landed on [0] P1, [1] P2
  int m_botTries = 0;
  int m_botType = -1; // -1 not known yet, 0 rounds, 1 stocks
  bool m_botAlive = false;
  bool m_botPrimed = false;
  double m_botPrimeHp = 0;
  double m_botWinnerHpAtKO = 0;
  quint32 m_botKOFrame = 0;
  bool m_botSnapTaken = false;
  FsSnapshot m_botSnap;
  quint32 m_botSnapFrame = 0;
  QVector<FsHealth> m_botHp[2];
  QVector<FsHealth> m_botPos[2];
  QVector<FsHealth> m_botWide[2];     // health candidates before they were paired up
  int m_botTier[2] = { 0, 0 };        // what is set low: 0 the health found, 1 the wider list
  QVector<FsHealth> m_botWritten[2];  // what was set low last, per player
  QSet<quint64> m_botReverted[2];     // values the game put straight back (copies)
  struct BotWrite { FsHealth h; double before; double wrote; };
  QVector<BotWrite> m_botWrites;      // the last writes, checked a moment later
  int m_botWritePlayer = 0;
  quint32 m_botWriteFrame = 0;
  bool m_botWriteRead = false;
  quint32 m_botWeakenedAt = 0;        // when the loser was set low in this fight
  quint32 m_botNow = 0;
  int m_botStall = 0;                 // hit steps in a row that narrowed nothing
  int m_botLastCount = 0;
  bool m_botHuman = true;             // the players land the hits; Mix-Up does the rest
  bool m_botSim = false;              // testing: Mix-Up plays the players' part
  quint32 m_botAttackSeen = 0;
  quint32 m_botHitAt = 0;
  quint32 m_botLastPress = 0;
  quint32 m_botSimAttack = 0;
  QHash<quint64, double> m_botLastVal; // steadiness: what each candidate read last frame
  QHash<quint64, int> m_botChanges;    // ...and how often it changed this step
  FsSnapshot m_botFresh;              // the fight as saved: everyone's health full
  int m_botConfirmVictim = 0;
  QVector<QVector<FsHealth>> m_botGroups[2];   // still to try, per player
  QVector<FsHealth> m_botGroup;                // being tried
  QHash<quint64, double> m_botGroupStart;
  QHash<quint64, quint32> m_botZeroAt;
  QVector<FsHealth> m_botConfirmed;
  QVector<FsHealth> m_botEmptiedOnly[2];
  QVector<FsHealth> m_botCopies[2];            // confirmed, but the game puts them back when written       // ran out but never came back (last round?)
  quint32 m_botWroteAt = 0;
  quint32 m_botRefillAt = 0;
  std::atomic<int> m_badReads{0};              // Dolphin's "invalid read" warnings so far
  int m_botBadReadsBefore = 0;
  bool m_botReadsNoisy = false;
  const QVector<FsHealth> *m_botWriteOverride = nullptr;                // the game makes them by itself
  int m_popupCount = 0;
  std::atomic<int> m_coreLogCount{0}; // messages from the core since the last speed line
  std::atomic<unsigned> m_coreErrorsTold{0}; // errors from the core, as last counted in the log
  /* Wii games: the controller type each of ports 1-4 gets (a libretro device
   * id such as the GameCube controller on Wii), 0 for other games */
  unsigned m_wiiPortDevice = 0;
  bool m_wiiPortLogged = false;
  void applyWiiPorts();
  QString coreStamp() const;
  /* Other core files whose save states this core reads (see FsGame.cpp) */
  static QStringList compatibleCoreStamps(const QString &stamp);
  QElapsedTimer m_popupTimer;
  bool m_botDamage = false;
  int m_botStyle = 0;  // FsGameStyle from the catalog          // Smash-style: damage goes up, stocks are lost off the stage
  QVector<FsCandidate> m_botStock[2]; // each player's stock count, as far as known
  int m_botStockKOs[2] = { 0, 0 };    // knockouts it was narrowed with
  bool m_botStockScanned = false;
  FsSnapshot m_botPreKO;
  quint32 m_botWeakenAt = 0; // each player's position, paired: [0][i] and [1][i] are the same field
  int m_botMoveTest = 0;
  bool m_botClose = false;
  double m_botD0 = 0, m_botBestD = 0;
  quint32 m_botBestFrame = 0;
  FsSnapshot m_botMoveA, m_botMoveB;
  int m_botVerifyRun = 0;
  int m_botVerifyOk = 0;
  int m_botVerifyBad = 0;
  int m_botVerifyTries = 0;
  int m_botVerifyFails = 0;
  int m_botDetected = 0;
  quint32 m_botDetectedFrame = 0;
  bool m_botRefilled = false;
  quint64 m_botFpsFrames = 0;
  QElapsedTimer m_botFpsTimer;
  double m_botFps = 0;
};

#endif
