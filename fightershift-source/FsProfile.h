#ifndef FS_PROFILE_H
#define FS_PROFILE_H

#include "FsLearner.h"

#include <QString>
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

  bool complete() const { return hasMacro && hasRules; }
  bool load(const QString &path);
  bool save(const QString &path) const;
};

#endif
