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

/// A player's health found by the guided setup steps: a number at `addr` read as
/// `type` (FsHealth::Type) that went down every time that player was hit
struct FsHealth
{
  enum Type : quint8
  {
    U8 = 0,
    U16BE,
    U16LE,
    F32BE,
    F32LE,
    TypeCount
  };
  quint32 addr = 0;
  quint8 type = U8;

  /// The value in `bytes` (which start at `addr`), or NaN if unreadable
  static double read(const uchar *bytes, quint8 type);
  static int size(quint8 type) { return type == U8 ? 1 : (type == U16BE || type == U16LE) ? 2 : 4; }
  /// "Out of health": 0, or below it for a float
  static bool empty(double v, quint8 type) { return (type == F32BE || type == F32LE) ? v <= 0.0 : v == 0.0; }
  bool operator==(const FsHealth &o) const { return addr == o.addr && type == o.type; }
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

  /// Guided setup. A calm moment of a fight; then, while the controllers are left
  /// alone, a few more moments (anything that changes then is not health or
  /// stocks); then moments right after one player was hit a few times.
  /// The setup bot reloaded the fight: compare the next hits with this, without
  /// counting the jump back as something that changed by itself
  void guideBase(const FsSnapshot &snapshot) { m_guidePrev = snapshot; }
  /// The setup bot: this player's health list went wrong (a step with no hit
  /// started it), so the next hit on them starts it again
  void guideForget(int player)
  {
    m_hpInit[player - 1] = false;
    m_hp[player - 1].clear();
    m_hpMiss[player - 1].clear();
    m_dmg[player - 1].clear();
  }
  /// The setup: these values of this player's changed again and again by
  /// themselves (a counter, noise): not health or damage
  void guideDrop(int player, const QSet<quint64> &keys)
  {
    const int p = player - 1;
    QVector<FsHealth> hp, dmg;
    QVector<quint8> miss;
    for (int i = 0; i < m_hp[p].size(); i++)
      if (!keys.contains(healthKey(m_hp[p][i])))
      {
        hp.append(m_hp[p][i]);
        miss.append(i < m_hpMiss[p].size() ? m_hpMiss[p][i] : 0);
      }
    for (const FsHealth &h : m_dmg[p])
      if (!keys.contains(healthKey(h)))
        dmg.append(h);
    m_hp[p] = hp;
    m_hpMiss[p] = miss;
    m_dmg[p] = dmg;
  }
  /// Damage found by the setup bot's hit steps: numbers that went UP for the
  /// player being hit (Smash-style percent)
  const QVector<FsHealth> &damage(int player) const { return m_dmg[player - 1]; }
  /// The setup bot: `player` held right between a and b, then left between b
  /// and c. Numbers that went up, then down, are that player's position.
  void moveTest(int player, const FsSnapshot &a, const FsSnapshot &b, const FsSnapshot &c);
  int positionCount(int player) const { return m_posInit[player - 1] ? m_pos[player - 1].size() : -1; }
  const QVector<FsHealth> &positions(int player) const { return m_pos[player - 1]; }
  void guideCalm(const FsSnapshot &snapshot);
  void guideIdle(const FsSnapshot &snapshot);
  void guideHit(const FsSnapshot &snapshot, int victim);
  bool guided() const { return m_guided; }

  /// Health found by the guided steps (the player's own), -1 if not started
  int healthCount(int player) const { return m_hpInit[player - 1] ? m_hp[player - 1].size() : -1; }
  const QVector<FsHealth> &health(int player) const { return m_hp[player - 1]; }
  static double valueAt(const FsSnapshot &snapshot, quint32 addr, quint8 type);
  static quint64 healthKey(const FsHealth &h) { return (static_cast<quint64>(h.addr) << 8) | h.type; }
  /// A result while health was being watched: which health values (keys) ran out
  /// during that fight, for each player
  void healthResult(int winner, const QSet<quint64> &emptied1, const QSet<quint64> &emptied2);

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
  /* Guided setup */
  bool changedDuringGuide(quint32 addr) const;
  void markChanges(const FsSnapshot &a, const FsSnapshot &b, QVector<QByteArray> &into);
  bool m_guided = false;
  FsSnapshot m_guidePrev;
  QVector<QByteArray> m_changed; /* per snapshot region: 1 where a byte changed during the guided steps */
  QVector<QByteArray> m_idleChanged; /* ...while nobody was touching anything */
  bool m_posInit[2] = { false, false };
  QVector<FsHealth> m_pos[2];
  QVector<FsHealth> m_dmg[2];
  bool m_hpInit[2] = { false, false };
  QVector<FsHealth> m_hp[2];
  QVector<quint8> m_hpMiss[2];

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
