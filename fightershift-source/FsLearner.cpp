#include "FsLearner.h"

#include <QRandomGenerator>
#include <algorithm>

#define FS_NEGATIVE_RESERVOIR 10

void FsLearner::reset()
{
  *this = FsLearner();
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
  QVector<FsCandidate> out = m_rule[player - 1];

  if (out.size() > maxCount)
  {
    std::shuffle(out.begin(), out.end(), *QRandomGenerator::global());
    out.resize(maxCount);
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
  for (const FsRegion &region : first)
  {
    for (int i = 0; i < region.data.size(); i++)
    {
      const quint32 addr = region.start + static_cast<quint32>(i);
      const quint8 value = static_cast<quint8>(region.data[i]);
      bool ok = true;

      for (const FsSnapshot *other : mustDiffer)
        if (byteAt(*other, addr) == value)
        {
          ok = false;
          break;
        }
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
        m_rule[r].append({ addr, value });
    }
  }
  m_init[r] = true;
}

void FsLearner::filterNegative(int r, const FsSnapshot &negative, const FsSnapshot *lastWin)
{
  QVector<FsCandidate> kept;

  kept.reserve(m_rule[r].size());
  for (const FsCandidate &c : m_rule[r])
    if (byteAt(negative, c.addr) != c.value || (lastWin && byteAt(*lastWin, c.addr) == c.value))
      kept.append(c);
  m_rule[r] = kept;
}

void FsLearner::filterRule(int r, const FsSnapshot &snapshot, bool mustEqual)
{
  QVector<FsCandidate> kept;

  kept.reserve(m_rule[r].size());
  for (const FsCandidate &c : m_rule[r])
    if ((byteAt(snapshot, c.addr) == c.value) == mustEqual)
      kept.append(c);
  m_rule[r] = kept;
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

  if (label == Negative)
  {
    for (int r = 0; r < 2; r++)
      if (m_init[r])
        filterNegative(r, snapshot, m_haveLastWin ? &m_lastWin : nullptr);
  }
  else
  {
    const int pos = (label == P1Win) ? 0 : 1;
    const int opp = 1 - pos;

    if (!m_init[pos])
      initRule(pos, snapshot);
    else
      filterRule(pos, snapshot, true);

    if (m_init[opp])
      filterRule(opp, snapshot, false);
  }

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
