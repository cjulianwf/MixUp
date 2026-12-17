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
  int misses = 0;
  int learner = 1;            // 2: rules learned by the learner that keeps "last result" values             // F5 / F6 presses in a row where the winner's rule wasn't lit

  bool complete() const { return hasMacro && hasRules; }
  bool load(const QString &path);
  bool save(const QString &path) const;
};

#endif
