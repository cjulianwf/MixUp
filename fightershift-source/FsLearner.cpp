#include "FsLearner.h"

#include <QRandomGenerator>
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <algorithm>

#define FS_NEGATIVE_RESERVOIR 10
#define FS_MISSES_ALLOWED 1
#define FS_WINS_TRUSTED 3      /* wins of each player before an outlier result is left out */
#define FS_COUNTER_START_MAX 9 /* a rounds-won counter is small before it goes up */

void FsLearner::reset()
{
  /* What the guided steps found stays: they aren't repeated */
  FsLearner fresh;
  fresh.m_guided = m_guided;
  fresh.m_guidePrev = m_guidePrev;
  fresh.m_changed = m_changed;
  fresh.m_idleChanged = m_idleChanged;
  for (int r = 0; r < 2; r++)
  {
    fresh.m_hpInit[r] = m_hpInit[r];
    fresh.m_hp[r] = m_hp[r];
    fresh.m_dmg[r] = m_dmg[r];
    fresh.m_pos[r] = m_pos[r];
    fresh.m_posInit[r] = m_posInit[r];
    fresh.m_hpMiss[r] = QVector<quint8>(m_hp[r].size(), 0);
  }
  *this = fresh;
}

int FsLearner::byteAt(const FsSnapshot &snapshot, quint32 addr)
{
  for (const FsRegion &r : snapshot)
    if (addr >= r.start && addr - r.start < static_cast<quint32>(r.data.size()))
      return static_cast<quint8>(r.data[static_cast<int>(addr - r.start)]);
  return -1;
}

int FsLearner::candidateCount(int player) const
{
  const int r = player - 1;

  if (r < 0 || r > 1 || !m_init[r])
    return -1;
  return m_rule[r].size();
}

bool FsLearner::complete(int minSamples) const
{
  return m_init[0] && m_init[1] && m_samples[P1Win] >= minSamples &&
         m_samples[P2Win] >= minSamples && !m_rule[0].isEmpty() && !m_rule[1].isEmpty();
}

QVector<FsCandidate> FsLearner::rule(int player, int maxCount) const
{
  const int r = player - 1;
  QVector<FsCandidate> out;

  /* Candidates that agreed with every round first */
  for (int miss = 0; miss <= FS_MISSES_ALLOWED; miss++)
  {
    QVector<FsCandidate> level;

    for (int i = 0; i < m_rule[r].size(); i++)
      if (m_miss[r].value(i) == miss)
        level.append(m_rule[r][i]);
    if (out.size() + level.size() > maxCount)
    {
      std::shuffle(level.begin(), level.end(), *QRandomGenerator::global());
      level.resize(maxCount - out.size());
    }
    out += level;
  }
  return out;
}

const FsSnapshot *FsLearner::storedWin(int ref) const
{
  if (ref < 0)
    return nullptr;
  const int label = ref / 1000;
  const int index = ref % 1000;
  return (label >= 1 && label <= 2 && index < m_wins[label].size()) ? &m_wins[label][index] : nullptr;
}

void FsLearner::initRule(int r, const FsSnapshot &first)
{
  const Label opposite = (r == 0) ? P2Win : P1Win;
  QVector<const FsSnapshot *> mustDiffer;

  for (const FsSnapshot &s : m_wins[opposite])
    mustDiffer << &s;

  m_rule[r].clear();
  m_miss[r].clear();
  for (const FsRegion &region : first)
  {
    for (int i = 0; i < region.data.size(); i++)
    {
      const quint32 addr = region.start + static_cast<quint32>(i);
      const quint8 value = static_cast<quint8>(region.data[i]);
      int miss = 0;

      /* Changed while the guided steps were only hitting: not a result */
      if (changedDuringGuide(addr))
        continue;

      for (const FsSnapshot *other : mustDiffer)
        if (byteAt(*other, addr) == value && ++miss > 0)
          break;
      bool ok = miss == 0;
      /* A negative only rules a value out if it wasn't already set at the
       * round end before it */
      for (int n = 0; ok && n < m_negatives.size(); n++)
        if (byteAt(m_negatives[n], addr) == value)
        {
          const FsSnapshot *before = storedWin(m_negativeWin.value(n, -1));
          if (!before || byteAt(*before, addr) != value)
            ok = false;
        }
      if (ok)
      {
        m_rule[r].append({ addr, value });
        m_miss[r].append(static_cast<quint8>(miss));
      }
    }
  }
  m_init[r] = true;
}

void FsLearner::filterNegative(int r, const FsSnapshot &negative, const FsSnapshot *lastWin)
{
  QVector<FsCandidate> kept;
  QVector<quint8> keptMiss;

  kept.reserve(m_rule[r].size());
  for (int i = 0; i < m_rule[r].size(); i++)
  {
    const FsCandidate &c = m_rule[r][i];
    if (byteAt(negative, c.addr) != c.value || (lastWin && byteAt(*lastWin, c.addr) == c.value))
    {
      kept.append(c);
      keptMiss.append(m_miss[r][i]);
    }
  }
  m_rule[r] = kept;
  m_miss[r] = keptMiss;
}

void FsLearner::filterRule(int r, const FsSnapshot &snapshot, bool mustEqual, Label label)
{
  /* Strict for the first rounds, while the candidates are many; after that one
   * disagreeing round per candidate is forgiven */
  const int allowed = m_samples[label] > FS_WINS_TRUSTED ? FS_MISSES_ALLOWED : 0;

  QVector<FsCandidate> kept;
  QVector<quint8> keptMiss;

  kept.reserve(m_rule[r].size());
  for (int i = 0; i < m_rule[r].size(); i++)
  {
    const FsCandidate &c = m_rule[r][i];
    int miss = m_miss[r][i];

    if ((byteAt(snapshot, c.addr) == c.value) != mustEqual)
      miss++;
    if (miss <= allowed)
    {
      kept.append(c);
      keptMiss.append(static_cast<quint8>(miss));
    }
  }
  m_rule[r] = kept;
  m_miss[r] = keptMiss;
}

void FsLearner::keepStored(const FsSnapshot &snapshot, Label label)
{
  if (m_init[0] && m_init[1])
    return;

  if (label == Negative)
  {
    if (m_negatives.size() < FS_NEGATIVE_RESERVOIR)
    {
      m_negatives.append(snapshot);
      m_negativeWin.append(m_lastWinRef);
    }
    else
    {
      const int i = QRandomGenerator::global()->bounded(FS_NEGATIVE_RESERVOIR);
      m_negatives[i] = snapshot;
      m_negativeWin[i] = m_lastWinRef;
    }
  }
  else
  {
    m_wins[label].append(snapshot);
    m_lastWinRef = label * 1000 + m_wins[label].size() - 1;
  }
}

void FsLearner::add(const FsSnapshot &snapshot, Label label)
{
  m_samples[label]++;
  m_reported[label]++;

  if (label == Negative)
  {
    for (int r = 0; r < 2; r++)
      if (m_init[r])
        filterNegative(r, snapshot, m_haveLastWin ? &m_lastWin : nullptr);
    counterNegative(snapshot);
  }
  else
  {
    const int pos = (label == P1Win) ? 0 : 1;
    const int opp = 1 - pos;
    const QVector<FsCandidate> rules[2] = { m_rule[0], m_rule[1] };
    const QVector<quint8> misses[2] = { m_miss[0], m_miss[1] };

    if (!m_init[pos])
      initRule(pos, snapshot);
    else
      filterRule(pos, snapshot, true, label);

    if (m_init[opp])
      filterRule(opp, snapshot, false, label);

    /* A result that no remaining candidate agrees with, after several that
     * all did, is far more likely a late or wrong button press than a sign
     * that everything so far was wrong: leave it out. */
    if (m_init[0] && m_init[1] && (m_rule[0].isEmpty() || m_rule[1].isEmpty()) &&
        !rules[0].isEmpty() && !rules[1].isEmpty() &&
        m_samples[label] > FS_WINS_TRUSTED && m_samples[label == P1Win ? P2Win : P1Win] >= FS_WINS_TRUSTED)
    {
      for (int r = 0; r < 2; r++)
      {
        m_rule[r] = rules[r];
        m_miss[r] = misses[r];
      }
      m_samples[label]--;
      m_ignored++;
      /* The counters and health values judge this result on their own */
      counterWin(snapshot, label);
      m_havePrevNeg = false; /* the next fight starts after this result */
      return;
    }
  }

  if (label != Negative)
    counterWin(snapshot, label);
  keepStored(snapshot, label);
  if (label != Negative)
  {
    m_lastWin = snapshot;
    m_haveLastWin = true;
  }

  /* Once both rules are running, later snapshots filter them directly */
  if (m_init[0] && m_init[1])
  {
    m_negatives.clear();
    m_negativeWin.clear();
    m_lastWinRef = -1;
    m_wins[P1Win].clear();
    m_wins[P2Win].clear();
  }
}

int FsLearner::removeCandidates(int player, const QSet<quint64> &keys)
{
  const int r = player - 1;
  QVector<FsCandidate> kept;
  QVector<quint8> keptMiss;

  for (int i = 0; i < m_rule[r].size(); i++)
  {
    const FsCandidate &c = m_rule[r][i];
    if (!keys.contains((static_cast<quint64>(c.addr) << 8) | c.value))
    {
      kept.append(c);
      keptMiss.append(m_miss[r].value(i));
    }
  }
  if (kept.isEmpty())
    return 0;

  const int removed = m_rule[r].size() - kept.size();
  m_rule[r] = kept;
  m_miss[r] = keptMiss;
  return removed;
}

/* Keeps the entries `keep` says yes to; one disagreeing result is forgiven
 * once this many of that kind of result have been seen */
template <typename T, typename F>
static void fs_filter(QVector<T> &list, QVector<quint8> &miss, bool forgive, F keep)
{
  QVector<T> kept;
  QVector<quint8> keptMiss;

  for (int i = 0; i < list.size(); i++)
  {
    int m = miss.value(i);
    if (!keep(list[i]))
      m++;
    if (m <= (forgive ? FS_MISSES_ALLOWED : 0))
    {
      kept.append(list[i]);
      keptMiss.append(static_cast<quint8>(m));
    }
  }
  list = kept;
  miss = keptMiss;
}

void FsLearner::counterNegative(const FsSnapshot &negative)
{
  if (m_havePrevNeg)
    for (int r = 0; r < 2; r++)
    {
      /* During a fight a rounds-won counter only ever stays put, or goes back
       * to 0 when a new match starts */
      if (m_ctrInit[r])
        fs_filter(m_ctr[r], m_ctrMiss[r], false, [&](quint32 addr) {
          const int now = byteAt(negative, addr);
          return now == byteAt(m_prevNeg, addr) || now == 0;
        });
      /* Health and stocks only go down during a fight. Read as a signed byte
       * only for the ones that run out at -1: the low byte of a bigger health
       * number wraps from 0 to 255 as it goes down, which would pass that way. */
      if (m_zeroInit[r])
        fs_filter(m_zero[r], m_zeroMiss[r], false, [&](const FsCandidate &c) {
          const int before = byteAt(m_prevNeg, c.addr);
          const int now = byteAt(negative, c.addr);
          if (before < 0 || now < 0)
            return false;
          if (c.value == 0xFF)
            return static_cast<qint8>(now) <= static_cast<qint8>(before);
          return now <= before;
        });
    }
  /* Health doesn't come back during a fight */
  if (m_havePrevNeg)
    for (int r = 0; r < 2; r++)
      if (m_hpInit[r])
        fs_filter(m_hp[r], m_hpMiss[r], false, [&](const FsHealth &h) {
          const double before = valueAt(m_prevNeg, h.addr, h.type);
          const double now = valueAt(negative, h.addr, h.type);
          return now <= before;
        });
  m_prevNeg = negative;
  m_havePrevNeg = true;
}

void FsLearner::counterWin(const FsSnapshot &win, Label label)
{
  /* Needs a moment of this same fight to compare with */
  if (!m_havePrevNeg)
    return;

  const int pos = (label == P1Win) ? 0 : 1;
  const int opp = 1 - pos;
  const Label oppLabel = (label == P1Win) ? P2Win : P1Win;
  /* From a player's 3rd win on, one disagreeing result per value is forgiven */
  const bool forgive = m_samples[label] >= FS_WINS_TRUSTED;
  const bool forgiveOpp = m_samples[oppLabel] >= FS_WINS_TRUSTED;

  /* Rounds-won counter: up by exactly one */
  if (!m_ctrInit[pos])
  {
    for (const FsRegion &region : win)
      for (int i = 0; i < region.data.size(); i++)
      {
        const quint32 addr = region.start + static_cast<quint32>(i);
        const int before = byteAt(m_prevNeg, addr);
        if (!changedDuringGuide(addr) && before >= 0 && before <= FS_COUNTER_START_MAX &&
            static_cast<quint8>(region.data[i]) == before + 1)
        {
          m_ctr[pos].append(addr);
          m_ctrMiss[pos].append(0);
        }
      }
    m_ctrInit[pos] = true;
  }
  else
    fs_filter(m_ctr[pos], m_ctrMiss[pos], forgive, [&](quint32 addr) {
      const int before = byteAt(m_prevNeg, addr);
      return before >= 0 && byteAt(win, addr) == before + 1;
    });
  if (m_ctrInit[opp])
    fs_filter(m_ctr[opp], m_ctrMiss[opp], forgiveOpp, [&](quint32 addr) {
      return byteAt(win, addr) == byteAt(m_prevNeg, addr);
    });

  /* The loser's health or stocks: fallen to this value since earlier in the fight */
  if (!m_zeroInit[pos])
  {
    for (const FsRegion &region : win)
      for (int i = 0; i < region.data.size(); i++)
      {
        const quint32 addr = region.start + static_cast<quint32>(i);
        const int now = static_cast<quint8>(region.data[i]);
        /* Health or stocks run out at 0, or at -1 */
        const int before = byteAt(m_prevNeg, addr);
        if (changedDuringGuide(addr))
          continue;
        if ((now == 0 && before > 0 && before < 0xFF) ||
            (now == 0xFF && before >= 0 && static_cast<qint8>(before) >= 0))
        {
          m_zero[pos].append({ addr, static_cast<quint8>(now) });
          m_zeroMiss[pos].append(0);
        }
      }
    m_zeroInit[pos] = true;
  }
  else
    fs_filter(m_zero[pos], m_zeroMiss[pos], forgive, [&](const FsCandidate &c) {
      return byteAt(win, c.addr) == c.value;
    });
  if (m_zeroInit[opp])
    fs_filter(m_zero[opp], m_zeroMiss[opp], forgiveOpp, [&](const FsCandidate &c) {
      return byteAt(win, c.addr) != c.value;
    });

  /* The next fight starts after this result */
  m_havePrevNeg = false;
}

/* ------------------------------------------------------------ guided setup */

double FsHealth::read(const uchar *b, quint8 type)
{
  switch (type)
  {
  case U8:
    return b[0];
  case U16BE:
    return qFromBigEndian<quint16>(b);
  case U16LE:
    return qFromLittleEndian<quint16>(b);
  case F32BE:
  case F32LE:
  {
    const quint32 bits = type == F32BE ? qFromBigEndian<quint32>(b) : qFromLittleEndian<quint32>(b);
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    /* Health as a float is an ordinary number, not huge or broken */
    if (!std::isfinite(f) || std::fabs(f) > 1.0e6f)
      return std::nan("");
    return f;
  }
  default:
    return std::nan("");
  }
}

double FsLearner::valueAt(const FsSnapshot &snapshot, quint32 addr, quint8 type)
{
  const int n = FsHealth::size(type);

  for (const FsRegion &r : snapshot)
    if (addr >= r.start && addr - r.start + static_cast<quint32>(n) <= static_cast<quint32>(r.data.size()))
      return FsHealth::read(reinterpret_cast<const uchar *>(r.data.constData()) + (addr - r.start), type);
  return std::nan("");
}

bool FsLearner::changedDuringGuide(quint32 addr) const
{
  if (!m_guided)
    return false;
  for (int i = 0; i < m_guidePrev.size() && i < m_changed.size(); i++)
  {
    const FsRegion &r = m_guidePrev[i];
    if (addr >= r.start && addr - r.start < static_cast<quint32>(m_changed[i].size()))
      return m_changed[i][static_cast<int>(addr - r.start)] != 0;
  }
  return false;
}

void FsLearner::markChanges(const FsSnapshot &a, const FsSnapshot &b, QVector<QByteArray> &into)
{
  if (into.size() != a.size())
  {
    into.clear();
    for (const FsRegion &r : a)
      into.append(QByteArray(r.data.size(), 0));
  }
  for (int i = 0; i < a.size() && i < b.size(); i++)
  {
    const int n = qMin(a[i].data.size(), qMin(b[i].data.size(), into[i].size()));
    const char *pa = a[i].data.constData();
    const char *pb = b[i].data.constData();
    char *flags = into[i].data();

    for (int k = 0; k < n; k++)
      if (pa[k] != pb[k])
        flags[k] = 1;
  }
}

void FsLearner::guideCalm(const FsSnapshot &snapshot)
{
  m_guided = true;
  m_guidePrev = snapshot;
  m_changed.clear();
  m_idleChanged.clear();
  for (const FsRegion &r : snapshot)
  {
    m_changed.append(QByteArray(r.data.size(), 0));
    m_idleChanged.append(QByteArray(r.data.size(), 0));
  }
  for (int r = 0; r < 2; r++)
  {
    m_hpInit[r] = false;
    m_hp[r].clear();
    m_hpMiss[r].clear();
    m_dmg[r].clear();
  }
}

void FsLearner::moveTest(int player, const FsSnapshot &a, const FsSnapshot &b, const FsSnapshot &c)
{
  const int p = player - 1;
  const int other = 1 - p;
  auto movedRightLeft = [](double va, double vb, double vc) {
    return va == va && vb == vb && vc == vc && qAbs(vb) < 1e7 &&
           vb > va + 1e-3 && vc < vb - 1e-3;
  };

  if (!m_posInit[p])
  {
    for (int i = 0; i < a.size() && i < b.size() && i < c.size(); i++)
    {
      const int n = qMin(a[i].data.size(), qMin(b[i].data.size(), c[i].data.size()));
      const uchar *pa = reinterpret_cast<const uchar *>(a[i].data.constData());
      const uchar *pb = reinterpret_cast<const uchar *>(b[i].data.constData());
      const uchar *pc = reinterpret_cast<const uchar *>(c[i].data.constData());
      const char *idle = i < m_idleChanged.size() && m_idleChanged[i].size() >= n
                           ? m_idleChanged[i].constData() : nullptr;

      /* Positions are floats or 16-bit numbers; single bytes are too short */
      for (quint8 type = FsHealth::U16BE; type < FsHealth::TypeCount; type++)
      {
        const int size = FsHealth::size(type);
        for (int k = 0; k + size <= n; k += size)
        {
          if (idle)
          {
            bool moved = false;
            for (int j = 0; j < size; j++)
              moved |= idle[k + j] != 0;
            if (moved)
              continue;
          }
          if (movedRightLeft(FsHealth::read(pa + k, type), FsHealth::read(pb + k, type),
                             FsHealth::read(pc + k, type)))
            m_pos[p].append({ a[i].start + static_cast<quint32>(k), type });
        }
      }
    }
    m_posInit[p] = true;
  }
  else
  {
    QVector<FsHealth> kept;
    for (const FsHealth &h : m_pos[p])
      if (movedRightLeft(valueAt(a, h.addr, h.type), valueAt(b, h.addr, h.type), valueAt(c, h.addr, h.type)))
        kept.append(h);
    m_pos[p] = kept;
  }

  /* The other player stood still: their position didn't change */
  if (m_posInit[other])
  {
    QVector<FsHealth> kept;
    for (const FsHealth &h : m_pos[other])
    {
      const double va = valueAt(a, h.addr, h.type);
      if (va == va && va == valueAt(b, h.addr, h.type) && va == valueAt(c, h.addr, h.type))
        kept.append(h);
    }
    m_pos[other] = kept;
  }
}

void FsLearner::guideIdle(const FsSnapshot &snapshot)
{
  /* Nobody touched anything: whatever changed now is a timer, an animation...
   * never health. Marked, so it is left out of everything. */
  markChanges(m_guidePrev, snapshot, m_changed);
  markChanges(m_guidePrev, snapshot, m_idleChanged);
  m_guidePrev = snapshot;
}

void FsLearner::guideHit(const FsSnapshot &snapshot, int victim)
{
  const int v = victim - 1;
  const int other = 1 - v;

  /* The victim's health went down; the other player's stayed put */
  if (!m_hpInit[v])
  {
    /* Positions (found by the setup bot) change as players walk: not health */
    QSet<quint32> posBytes;
    for (int r = 0; r < 2; r++)
      for (const FsHealth &h : m_pos[r])
        for (int j = 0; j < FsHealth::size(h.type); j++)
          posBytes.insert(h.addr + static_cast<quint32>(j));
    for (int i = 0; i < snapshot.size() && i < m_guidePrev.size(); i++)
    {
      const FsRegion &now = snapshot[i];
      const FsRegion &before = m_guidePrev[i];
      const int n = qMin(now.data.size(), before.data.size());
      const uchar *pn = reinterpret_cast<const uchar *>(now.data.constData());
      const uchar *pb = reinterpret_cast<const uchar *>(before.data.constData());
      /* Only what changed by itself rules a value out: the other player's
       * health changed in the earlier steps too */
      const char *idle = i < m_idleChanged.size() ? m_idleChanged[i].constData() : nullptr;

      for (quint8 type = 0; type < FsHealth::TypeCount; type++)
      {
        const int size = FsHealth::size(type);
        const int step = size; /* aligned */
        for (int k = 0; k + size <= n; k += step)
        {
          bool moved = false;
          for (int j = 0; j < size && idle; j++)
            moved |= idle[k + j] != 0;
          if (moved)
            continue;
          const double a = FsHealth::read(pb + k, type);
          const double b = FsHealth::read(pn + k, type);
          /* A float must be a sensible number: two 16-bit numbers read as
           * one float come out as tiny nonsense (1e-38) that still "goes down" */
          const bool isFloat = type == FsHealth::F32BE || type == FsHealth::F32LE;
          if (isFloat && !(qAbs(a) <= 1e7 && qAbs(b) <= 1e7 && (a == 0 || qAbs(a) >= 0.01) &&
                           (b == 0 || qAbs(b) >= 0.01)))
            continue;
          if (a == a && b == b && b < a && a > 0 &&
              !posBytes.contains(now.start + static_cast<quint32>(k)))
          {
            m_hp[v].append({ now.start + static_cast<quint32>(k), type });
            m_hpMiss[v].append(0);
          }
          /* Damage that goes up when hit (Smash-style percent) */
          else if (a == a && b == b && b > a && a >= 0 && b < 100000 &&
                   !posBytes.contains(now.start + static_cast<quint32>(k)))
            m_dmg[v].append({ now.start + static_cast<quint32>(k), type });
        }
      }
    }
    m_hpInit[v] = true;
  }
  else
  {
    fs_filter(m_hp[v], m_hpMiss[v], false, [&](const FsHealth &h) {
      return valueAt(snapshot, h.addr, h.type) < valueAt(m_guidePrev, h.addr, h.type);
    });
    QVector<FsHealth> kept;
    for (const FsHealth &h : m_dmg[v])
      if (valueAt(snapshot, h.addr, h.type) > valueAt(m_guidePrev, h.addr, h.type))
        kept.append(h);
    m_dmg[v] = kept;
  }
  if (m_hpInit[other])
  {
    fs_filter(m_hp[other], m_hpMiss[other], false, [&](const FsHealth &h) {
      return valueAt(snapshot, h.addr, h.type) == valueAt(m_guidePrev, h.addr, h.type);
    });
    QVector<FsHealth> kept;
    for (const FsHealth &h : m_dmg[other])
      if (valueAt(snapshot, h.addr, h.type) == valueAt(m_guidePrev, h.addr, h.type))
        kept.append(h);
    m_dmg[other] = kept;
  }

  /* Anything that changed while only hits happened is not a stock count, a
   * round counter or a "who won" value */
  markChanges(m_guidePrev, snapshot, m_changed);
  m_guidePrev = snapshot;
}

void FsLearner::healthResult(int winner, const QSet<quint64> &emptied1, const QSet<quint64> &emptied2)
{
  /* Watched while the fight went on (the game may refill health before the
   * result is pressed): the loser's health ran out at some point, the winner's
   * never did */
  const int w = winner - 1;
  const int l = 1 - w;
  const QSet<quint64> *emptied[2] = { &emptied1, &emptied2 };
  const Label label = winner == 1 ? P1Win : P2Win;
  const bool forgive = m_samples[label] >= FS_WINS_TRUSTED;

  if (m_hpInit[l])
    fs_filter(m_hp[l], m_hpMiss[l], forgive, [&](const FsHealth &h) {
      return emptied[l]->contains(healthKey(h));
    });
  if (m_hpInit[w])
    fs_filter(m_hp[w], m_hpMiss[w], forgive, [&](const FsHealth &h) {
      return !emptied[w]->contains(healthKey(h));
    });
}
