#ifndef FS_PROFILE_H
#define FS_PROFILE_H

#include "FsLearner.h"

#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

/// A change in a controller's state at a given emulated frame since boot
struct FsMacroEvent
{
  quint32 frame = 0;
  quint8 port = 0;
  quint16 mask = 0; // libretro joypad button bitmask
  qint16 lx = 0;    // left stick
  qint16 ly = 0;
};

/// One number in a game's memory, the way derailleur's dr_value_t names one.
/// `addr` is the console's own address, as derailleur's guests and
/// RetroAchievements' code notes give it (GameCube / Wii 0x80000000..., N64
/// 0x80000000..., Dreamcast 0x8C000000...). With `follow`, the 32-bit value at
/// `addr` is a pointer: follow[0] is added to it (and so on, for a pointer to a
/// pointer), the way derailleur reads a heap object (Banjo-Tooie, DK64).
struct FsFixedValue
{
  enum Type : quint8
  {
    U8 = 0,
    S8,
    U16,
    S16,
    U32,
    S32,
    F32
  };
  quint32 addr = 0;
  QVector<quint32> follow;
  quint8 type = U8;
  quint32 mask = 0; // if not 0, only these bits are kept (a flag such as "dead")

  static int size(quint8 type) { return type <= S8 ? 1 : type <= S16 ? 2 : 4; }
};

/// "value op number", or "value op other value" (damage taken >= total HP)
struct FsFixedTest
{
  enum Op : quint8
  {
    Eq = 0,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Rises, // went up since this fight started (a round-win counter)
    In     // equals any of "values"
  };
  FsFixedValue value;
  quint8 op = Eq;
  double number = 0;
  QVector<double> numbers; // for In
  bool hasOther = false;
  FsFixedValue other;

  static bool compare(double a, quint8 op, double b);
};

/// Who won, read from fixed memory addresses shipped with Mix-Up (built-in game
/// files), the way derailleur's guests decide it: a player lost the round when
/// every test in lost[player] is true
struct FsFixed;
bool fs_fixed_value(const QJsonObject &o, FsFixedValue *out);

struct FsFixed
{
  QString source;               // where the addresses come from
  QString core;                 // only for this core ("dolphin", "mupen64plus", "flycast"); empty = any
  /* N64 only: true when the addresses are RetroAchievements ones, which are
   * offsets into the RAM exactly as the core keeps it (32-bit words in PC byte
   * order), so they are read as they are. false: real N64 addresses, the way
   * derailleur and GameShark codes give them, read "word-flipped". */
  bool rawN64 = false;
  /* [0] P1 / [1] P2 has lost the round when every test of any one group is
   * true ("p1_lost" is one group; "p1_lost_any" lists several) */
  QVector<QVector<FsFixedTest>> lost[2];
  QVector<FsFixedValue> show;   // more values written in mixup.log with each change
  QStringList showNames;
  /* Dolphin only: the game's own "OnFrame" patches from Dolphin's GameSettings
   * (Data/Sys/GameSettings/<game id>.ini, enabled there by default), written
   * every frame the way Dolphin's PatchEngine does. Each one is only for the
   * disc whose 6-letter id (at 0x80000000) is gameId. */
  struct Patch
  {
    QString name;
    QString gameId;
    quint32 addr = 0;
    int size = 1;     // 1, 2 or 4 bytes
    quint32 value = 0;
  };
  QVector<Patch> patches;
  /* "trace_seconds": while a match is played, write the also_log values to
   * mixup.log this often, to see how a game's values move during a fight */
  int traceSeconds = 0;
  /* "snapshots": true keeps memory snapshots of each result (F5/F6 or a
   * detected win) even though the game has a built-in file */
  bool snapshots = false;
  /* "hold_seconds": a player has only lost once the test stays true this
   * long (0: the usual 10 frames) */
  int holdFrames = 0;
  /* "draw_restarts": a round that raises both players' counters is a draw, and
   * the "rises" tests then count on from there instead of from the old values */
  bool drawRestarts = false;
  /* "dual_core": Dolphin's dual core from the first launch (games measured
   * too slow on one CPU thread) */
  bool dualCore = false;
  /* "dual_core": false keeps the game on one CPU thread even from its
   * checkpoint, and nothing turns dual core on for it (games that freeze
   * with it) */
  bool singleCore = false;
  /* "core_options": options of the emulator core for this game, such as another
   * renderer for a game measured too slow on the usual one. mixup.ini still
   * wins over them. */
  QMap<QString, QString> coreOptions;

  bool valid() const { return !lost[0].isEmpty() && !lost[1].isEmpty(); }
  bool load(const QJsonObject &o);
};

/// Everything learned about one game; saved as profiles/<game>.json
struct FsProfile
{
  bool hasMacro = false;
  QVector<FsMacroEvent> macro; // button presses from boot to character select
  quint32 macroEnd = 0;        // frame at which character select is reached

  bool hasRules = false;
  bool manualScoring = false; // result can't be detected for this game: score by hand
  QVector<FsCandidate> rules[2]; // [0] = P1 won, [1] = P2 won
  QVector<quint32> counters[2];  // bytes that go up by one when [0] P1 / [1] P2 wins a round
  QVector<FsCandidate> zeros[2]; // the loser's health or stocks, fallen to this value when [0] P1 / [1] P2 wins
  QVector<FsHealth> health[2];   // [0] P1's / [1] P2's own health, found by the guided setup steps
  int misses = 0;             // F5 / F6 presses in a row where the winner's rule wasn't lit
  int learner = 1;            // 15: rules learned by the current learner
  bool dualCore = false;      // the setup bot found it too slow single-threaded (Dolphin)
  int botFps = 0;             // average speed the setup bot measured at normal speed

  FsFixed fixed; // built-in game files only: who won, from fixed addresses

  bool complete() const { return hasMacro && hasRules; }
  bool load(const QString &path);
  bool save(const QString &path) const;
};

#endif
