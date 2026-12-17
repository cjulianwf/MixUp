#ifndef FS_LEARNER_H
#define FS_LEARNER_H

#include <QByteArray>
#include <QSet>
#include <QVector>
#include <QtGlobal>

/// A block of emulated memory starting at `start`
struct FsRegion
{
  quint32 start = 0;
  QByteArray data;
};
typedef QVector<FsRegion> FsSnapshot;

/// "Player X won" is signalled when the byte at `addr` equals `value`
struct FsCandidate
{
  quint32 addr = 0;
  quint8 value = 0;
};

/**
 * Finds, by itself, where a game keeps its round result.
 *
 * It is fed memory snapshots with a label: "Negative" for any moment that is
 * NOT a round ending (menus, fighting), and "P1Win" / "P2Win" for the moment a
 * round ended. For each player it keeps every (address, value) pair that is
 *   - equal in all of that player's win snapshots and different in all of the
 *     other player's (after the first few, one disagreeing win is forgiven), and
 *   - different in every negative snapshot, unless it already had that value
 *     at the previous round's end (games often keep "who won" until the next
 *     result, so it is still set during the following fight).
 * Real result flags (a KO'd fighter's health reaching 0, a "winner" byte, a
 * round-over state) survive that filtering; almost everything else does not.
 */
class FsLearner
{
public:
  enum Label
  {
    Negative = 0,
    P1Win = 1,
    P2Win = 2
  };

  void reset();
  void add(const FsSnapshot &snapshot, Label label);

  int samples(Label label) const { return m_samples[label]; }
  /// Every result reported for this label, including ones left out
  int reported(Label label) const { return m_reported[label]; }

  /// A moment of the current fight that isn't kept as a "not a round end"
  /// sample (taken shortly before a result): only the counters and the health
  /// values are checked against it
  void fightSample(const FsSnapshot &snapshot) { counterNegative(snapshot); }

  /// Remaining candidates for the player's rule (1 or 2); -1 if not started
  int candidateCount(int player) const;

  /// Enough wins of each kind seen, with a usable number of candidates left.
  /// A rule needs at least `minSamples` of its own and of the other player's wins.
  bool complete(int minSamples = 3) const;

  /// The player's candidates, capped at `maxCount` (random sample if more)
  QVector<FsCandidate> rule(int player, int maxCount = 4000) const;

  static int byteAt(const FsSnapshot &snapshot, quint32 addr);

  /// The player's remaining candidates (1 or 2) and whether that rule has started
  const QVector<FsCandidate> &candidates(int player) const { return m_rule[player - 1]; }
  bool started(int player) const { return m_init[player - 1]; }

  /// Drops these candidates ((addr << 8) | value) from the player's rule, unless
  /// that would leave it empty. Returns how many were dropped.
  int removeCandidates(int player, const QSet<quint64> &keys);

  /// Round-win counters: bytes that went up by exactly one at every one of this
  /// player's wins (compared with the last moment of that fight it saw), stayed
  /// the same at the other player's wins, and never changed during a fight
  /// except back to 0. -1 if not started.
  int counterCount(int player) const { return m_ctrInit[player - 1] ? m_ctr[player - 1].size() : -1; }
  const QVector<quint32> &counters(int player) const { return m_ctr[player - 1]; }

  /// Health or stock bytes (the other player's): they only ever go down during
  /// a fight, and have fallen to the same value (0, or 255 for "-1") at every
  /// one of this player's wins but not at the other player's. -1 if not started.
  int zeroCount(int player) const { return m_zeroInit[player - 1] ? m_zero[player - 1].size() : -1; }
  const QVector<FsCandidate> &zeros(int player) const { return m_zero[player - 1]; }

  /// A moment of the current fight, shortly before its result, for the counters
  /// and health values to compare the result with
  void setFightMoment(const FsSnapshot &snapshot) { m_prevNeg = snapshot; m_havePrevNeg = true; }

  /// Round results that contradicted every remaining candidate and were left out
  int ignored() const { return m_ignored; }

private:
  void initRule(int r, const FsSnapshot &first);
  void filterRule(int r, const FsSnapshot &snapshot, bool mustEqual, Label label);
  void filterNegative(int r, const FsSnapshot &negative, const FsSnapshot *lastWin);
  const FsSnapshot *storedWin(int ref) const;
  void keepStored(const FsSnapshot &snapshot, Label label);
  void counterNegative(const FsSnapshot &negative);
  void counterWin(const FsSnapshot &win, Label label);

  /* Round-win counters, and the last "still fighting" snapshot of this fight */
  bool m_ctrInit[2] = { false, false };
  QVector<quint32> m_ctr[2];
  QVector<quint8> m_ctrMiss[2];
  bool m_zeroInit[2] = { false, false };
  QVector<FsCandidate> m_zero[2];
  QVector<quint8> m_zeroMiss[2];
  FsSnapshot m_prevNeg;
  bool m_havePrevNeg = false;

  bool m_init[2] = { false, false };
  QVector<FsCandidate> m_rule[2];
  /* Win snapshots each candidate has disagreed with (one is forgiven: a
   * button pressed a moment late, or for the wrong player) */
  QVector<quint8> m_miss[2];
  int m_ignored = 0;
  int m_samples[3] = { 0, 0, 0 };
  int m_reported[3] = { 0, 0, 0 };

  /* Kept only until both rules have been started */
  QVector<FsSnapshot> m_negatives;
  QVector<int> m_negativeWin; /* the win before each stored negative (label * 1000 + index), or -1 */
  QVector<FsSnapshot> m_wins[3];

  /* The most recent round end of either player, for negatives */
  FsSnapshot m_lastWin;
  bool m_haveLastWin = false;
  int m_lastWinRef = -1;
};

#endif
