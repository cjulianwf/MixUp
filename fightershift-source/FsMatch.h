#ifndef FS_MATCH_H
#define FS_MATCH_H

#include <QList>
#include <QString>
#include <QStringList>

class FsGame;

/**
 * One match: the win target, each player's picks and the score.
 * Saved to match.json next to MixUp.exe after every game, so a match that
 * was cut short (crash, power cut, window closed) can be picked up again
 * from the New match page. Deleted when the match is won.
 */
struct FsMatch
{
  int target = 5;     // first to this many wins
  int pool = 6;       // games in the pool, half picked by each player
  bool blind = false; // both pick at once without seeing the other's picks
  QStringList picks[2]; // game file paths, P1's and P2's
  int score[2] = { 0, 0 };
  int gamesPlayed = 0;

  struct Result
  {
    QString game; // name shown
    int winner;   // 1 or 2
  };
  QList<Result> history;

  QStringList allPicks() const { return picks[0] + picks[1]; }
  bool over() const { return score[0] >= target || score[1] >= target; }
  int winner() const { return score[0] >= target ? 1 : score[1] >= target ? 2 : 0; }

  bool save(const QString &baseDir) const;
  /// `restoreWins`: also bring back the match wins so far saved with it
  static bool load(const QString &baseDir, FsMatch *match, bool restoreWins = true);
  static void clearSaved(const QString &baseDir);
  static bool hasSaved(const QString &baseDir);

  /// Matches each player has won since Mix-Up was opened
  static int matchWins(int player);
  static void addMatchWin(int player);
};

#endif
