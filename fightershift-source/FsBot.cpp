/* Automatic setup: Mix-Up plays the fights itself.
 *
 * The player starts one fight and presses F9. From then on Mix-Up controls
 * both controllers and reloads that moment as often as it needs:
 *
 *  1. Health: one player attacks while the other stands still, a few times
 *     each way. The values that went down only for the player being hit are
 *     each player's health.
 *  2. Knockouts: one player attacks until the other one's health runs out, a
 *     dozen times, alternating who wins. Mix-Up chose the winner, so every
 *     result it learns from is right, at the right moment.
 *     Before the first knockout the loser lands a few hits of its own. If the
 *     winner's health is full again after the knockout, the game plays rounds
 *     (a new round started); if not, it plays stocks, and the bot keeps going
 *     until the loser has no stocks left.
 *  3. Check: fresh fights at normal speed, watched the way a real match is.
 *     A result before the end, a wrong winner or a missed one starts the
 *     learning over (once). The speed is measured too: a Dolphin game that
 *     can't hold 57 fps gets dual core from its next launch.
 */

#include "FsGame.h"

#include <QDir>
#include <QHash>
#include <QtEndian>
#include <cstring>
#include <QRandomGenerator>
#include <QSettings>
#include <QRetroAudio.h>
#include "FsCatalog.h"

#define FS_BOT_SETTLE 20          // idle frames after the fight is reloaded
#define FS_BOT_IDLE 180           // hands-off frames at the start (timers, animations)
#define FS_BOT_HIT_FRAMES 360     // one health step: 6 s of walking over and attacking
#define FS_BOT_APPROACH 180       // frames spent walking toward the other player first
#define FS_BOT_APPROACH_MAX 900   // walking over takes at most 15 s
#define FS_BOT_ATTACK_FRAMES 150  // then attack this long
#define FS_BOT_NO_DAMAGE 180      // no damage for 3 s: try the other direction
#define FS_BOT_HIT_STEPS 6        // three each way
#define FS_BOT_HIT_STEPS_MAX 24   // at most this many attempts in all
#define FS_BOT_PRIME_MAX 420      // the loser gets this long to land a hit first
#define FS_BOT_FIGHT_MAX 6000     // a knockout should come within 100 s
#define FS_BOT_LABEL_AFTER 90     // the result is read 1.5 s after the knockout
#define FS_BOT_MATCH_OVER 720     // no health back 12 s after a knockout: the match is over
#define FS_BOT_RUNS_MAX 30        // knockouts before giving up
#define FS_BOT_TRIES 4            // failed attempts in a row before giving up
#define FS_BOT_VERIFY_RUNS 4
#define FS_BOT_VERIFY_MAX 18000   // a check fight that hasn't finished in 5 minutes doesn't count
#define FS_BOT_SPEED_FRAMES 1200  // 20 s of the first check fight at normal speed, to measure it
#define FS_BOT_SLOW_FPS 57.0
#define FS_BOT_MOVE_FRAMES 40     // a movement test: hold right this long, then left
#define FS_BOT_MOVE_TESTS 4       // two each
#define FS_BOT_WEAKEN_MAX 16      // health values per player the bot may write to
#define FS_BOT_WEAKEN_SHARE 0.03
#define FS_BOT_WIDE_MAX 512       // the wider list, when the health found doesn't end the fight
#define FS_BOT_WEAK_FIGHT 1500
#define FS_BOT_GROUP 32           // health candidates set low at once while confirming
#define FS_BOT_GROUPS_MAX 16
#define FS_BOT_CONFIRM_HIT 1200   // set low: a knockout should come within 20 s
#define FS_BOT_HUMAN_WAIT 1800    // the players get 30 s for each hit they're asked for
#define FS_BOT_HUMAN_STEPS 10     // hit steps at most, when the players land them
#define FS_BOT_CONFIRM_BACK 900   // ...and the health back within 15 s after it    // set low and still no knockout after 25 s: it wasn't the health  // what is left of the loser's health: one hit's worth

/* The same number for both players: each player's data is laid out the same
 * way, one player's a fixed distance after the other's. The distance most of
 * the candidate pairs share is that layout; the pairs at it are the real ones. */
static void fs_pair(const QVector<FsHealth> &a, const QVector<FsHealth> &b,
                    QVector<FsHealth> *outA, QVector<FsHealth> *outB)
{
  QHash<qint64, int> votes;

  if (a.size() * static_cast<qint64>(b.size()) > 4000000)
    return; /* too many to pair up */
  for (const FsHealth &x : a)
    for (const FsHealth &y : b)
      if (x.type == y.type && x.addr != y.addr)
      {
        const qint64 d = static_cast<qint64>(y.addr) - x.addr;
        if (qAbs(d) <= 0x10000)
          votes[d]++;
      }
  if (votes.isEmpty())
    return;

  qint64 best = 0;
  int bestVotes = 0;
  for (auto it = votes.constBegin(); it != votes.constEnd(); ++it)
    if (it.value() > bestVotes || (it.value() == bestVotes && qAbs(it.key()) < qAbs(best)))
    {
      best = it.key();
      bestVotes = it.value();
    }

  outA->clear();
  outB->clear();
  for (const FsHealth &x : a)
    for (const FsHealth &y : b)
      if (x.type == y.type && static_cast<qint64>(y.addr) - x.addr == best)
      {
        outA->append(x);
        outB->append(y);
      }
}

bool FsGame::botEnabled() const
{
  /* mixup.ini [setup] bot=false: the setup by hand (F9 steps, F5 / F6) instead */
  return QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
    .value("setup/bot", true).toBool();
}

void FsGame::botBegin()
{
  m_learner = FsLearner();
  m_guideStep = -1;
  m_bot = BotWaitFight;
  m_botRun = 0;
  m_botHitStep = 0;
  m_botHits[0] = m_botHits[1] = 0;
  m_botHitSteps = 0;
  m_botTries = 0;
  m_botType = -1;
  m_botVerifyFails = 0;
  m_botStepRequested = false;
  m_fightState.clear();
  m_botHp[0].clear();
  m_botHp[1].clear();
  for (int r = 0; r < 2; r++)
  {
    m_botWide[r].clear();
    m_botTier[r] = 0;
    m_botWritten[r].clear();
    m_botReverted[r].clear();
  }
  m_botWrites.clear();
  m_botWeakenedAt = 0;
  m_botStall = 0;
  m_botLastCount = 0;
  m_botFresh.clear();
  m_botConfirmVictim = 0;
  for (int r = 0; r < 2; r++)
  {
    m_botGroups[r].clear();
    m_botEmptiedOnly[r].clear();
  }
  m_botGroup.clear();
  m_botBadReadsBefore = m_badReads.load();
  m_botReadsNoisy = false;
  {
    /* mixup.ini [setup] bot_plays=true: Mix-Up plays the fights itself
     * (it can't land hits reliably in every game). By default the players
     * land the hits when asked and Mix-Up does everything else. */
    const QSettings ini(QDir::current().filePath("mixup.ini"), QSettings::IniFormat);
    m_botHuman = !ini.value("setup/bot_plays", false).toBool();
    m_botSim = qEnvironmentVariableIsSet("MIXUP_SIM_PLAYERS");
  }
  m_botAttackSeen = 0;
  m_botHitAt = 0;
  m_botPos[0].clear();
  m_botPos[1].clear();
  m_botMoveTest = 0;
  m_botDamage = false;
  m_botStock[0].clear();
  m_botStock[1].clear();
  m_botStockKOs[0] = m_botStockKOs[1] = 0;
  m_botWeakenAt = 0;
  m_botPreKO.clear();
  m_botStyle = fs_game_style(fs_match_key(m_rom.name));
  if (m_botStyle == FsStyleStocks || m_botStyle == FsStyleDamage)
    m_botType = 1; /* known: no need to find out */
  emit logMessage("auto setup: waiting for the player to start a fight and press F9");
  botStatus();
}

void FsGame::requestGuideStep()
{
  if (m_bot == BotWaitFight)
    m_botStepRequested = true;
  else
    m_guideStepRequested = true;
}

void FsGame::botStatus()
{
  QString text;
  const int winner = m_botRun % 2 + 1;

  if (m_botHuman && m_bot != BotWaitFight)
  {
    const int loser = 3 - winner;
    switch (m_bot)
    {
    case BotIdle:
    case BotMove:
      text = "SETUP - Hands off the controllers for a few seconds.";
      break;
    case BotHit:
    {
      const int victim = m_botHits[1] <= m_botHits[0] ? 2 : 1;
      text = QString("SETUP - Player %1: hit Player %2 once, then stop.  Player %2: don't attack "
                     "(walking forward to get past blocking is fine).  Hit number %3.")
               .arg(3 - victim).arg(victim).arg(m_botHitSteps + 1);
      break;
    }
    case BotConfirm:
      text = QString("SETUP - Player %1: hit Player %2 until they're knocked out (their health may "
                     "have been set almost empty).  If nothing happens, keep going: Mix-Up moves on by itself.")
               .arg(3 - m_botConfirmVictim).arg(m_botConfirmVictim);
      break;
    case BotPrime:
      text = QString("SETUP - Player %1: hit Player %2 once.").arg(loser).arg(winner);
      break;
    case BotFight:
      text = QString("SETUP - Player %1: knock out Player %2 (knockout %3).  Player %2: don't attack.")
               .arg(winner).arg(loser).arg(m_botRun + 1);
      break;
    case BotAfterKO:
      text = "SETUP - Hands off the controllers for a moment.";
      break;
    case BotVerify:
      text = QString("SETUP - Check fight %1 of %2: hands off for 15 seconds, then Player %3 knocks "
                     "out Player %4.").arg(m_botVerifyRun + 1).arg(FS_BOT_VERIFY_RUNS)
               .arg(m_botVerifyRun % 2 + 1).arg(2 - m_botVerifyRun % 2);
      break;
    case BotSaving:
    case BotLoading:
    case BotSettle:
      return; /* keep what is showing */
    default:
      break;
    }
    if (!text.isEmpty())
    {
      setStage(FsStageAuto, text);
      return;
    }
  }

  switch (m_bot)
  {
  case BotWaitFight:
    text = m_botHuman
      ? "SETUP - Start a fight with exactly 2 players and no computer players (turn the timer off "
        "if the game has that option).  The moment the fight begins, press F9.  Then follow the "
        "instructions here: Mix-Up asks for single hits and does the rest."
      : "AUTO SETUP - Pick any two characters and start a 2-player fight.  The moment "
        "the fight begins, press F9 and put both controllers down.  Mix-Up then plays "
        "the fights by itself and tells you when it's done (about 5 to 10 minutes).";
    break;
  case BotIdle:
  case BotMove:
    text = "AUTO SETUP - Finding where each player stands.  Hands off the controllers, "
           "Mix-Up is playing.";
    break;
  case BotHit:
    text = QString("AUTO SETUP - Finding each player's health (%1 of %2).  Hands off the "
                   "controllers, Mix-Up is playing.").arg(qMin(m_botHitStep + 1, FS_BOT_HIT_STEPS))
             .arg(FS_BOT_HIT_STEPS);
    break;
  case BotConfirm:
    text = QString("AUTO SETUP - Making sure which value is Player %1's health (%2 values set low).  "
                   "Hands off the controllers, Mix-Up is playing.")
             .arg(m_botConfirmVictim).arg(m_botGroup.size());
    break;
  case BotVerify:
    text = QString("AUTO SETUP - Checking the result detection (fight %1 of %2).  "
                   "Hands off the controllers.").arg(m_botVerifyRun + 1).arg(FS_BOT_VERIFY_RUNS);
    break;
  case BotSaving:
  case BotLoading:
  case BotSettle:
    return; /* keep what is showing */
  default:
    text = QString("AUTO SETUP - Learning how a fight ends: knockout %1 (Player %2 wins this "
                   "one).  Hands off the controllers, Mix-Up is playing.")
             .arg(m_botRun + 1).arg(winner);
    break;
  }
  setStage(FsStageAuto, text);
}

/* ------------------------------------------------------------ the pads */

void FsGame::botPads(QRetroInputJoypad *pads, int attacker, quint32 frame)
{
  for (int port = 0; port < 2; port++)
  {
    if (port + 1 != attacker)
    {
      pads[port].setOverride(true);
      continue;
    }
    const quint32 t = frame - m_botStepStart;

    /* A new plan every 40 frames: which way to move and whether to attack.
     * The first 2 s go straight at the other player, attacking now and then. */
    if (t % 40 == 0 || t < m_botSegment)
    {
      const int roll = static_cast<int>(m_botRng.bounded(100));

      m_botDir = roll < 55 ? 0 : roll < 70 ? 1 : roll < 80 ? 2 : roll < 90 ? 3 : 4;
      m_botAttack = m_botRng.bounded(100) < 80;
      if (t < FS_BOT_APPROACH)
      {
        m_botDir = 0;
        m_botAttack = roll < 50;
      }
    }
    m_botSegment = t;

    quint16 mask = 0;
    int lx = 0, ly = 0;
    /* Player 1 starts on the left in almost every fighting game. When no
     * damage has been done for a while, the players have probably swapped
     * sides: m_botFlip turns "toward" around. */
    bool towardRight = (port == 0) != m_botFlip;
    /* Better: where the players are now, when that is known */
    const int side = botSide(port + 1);
    if (side != 0)
      towardRight = side > 0;

    switch (m_botDir)
    {
    case 0: /* toward the other player */
    case 2: /* away */
    {
      const bool right = (m_botDir == 0) == towardRight;
      mask |= 1u << (right ? RETRO_DEVICE_ID_JOYPAD_RIGHT : RETRO_DEVICE_ID_JOYPAD_LEFT);
      lx = right ? 32767 : -32767;
      break;
    }
    case 3:
      mask |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
      ly = -32767;
      break;
    case 4:
      mask |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
      ly = 32767;
      break;
    default:
      break;
    }

    /* Tap a face button: 4 frames down, 4 up, a different one each time */
    if (m_botAttack && t % 8 < 4)
    {
      static const unsigned buttons[] = { RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_B,
                                          RETRO_DEVICE_ID_JOYPAD_X, RETRO_DEVICE_ID_JOYPAD_Y };
      if (t % 8 == 0)
        m_botButton = buttons[m_botRng.bounded(4)];
      mask |= 1u << m_botButton;
    }
    pads[port].setOverride(true, mask, static_cast<int16_t>(lx), static_cast<int16_t>(ly));
  }
}

/* While `target` is being attacked: no damage for 3 s means the attacker is
 * probably walking the wrong way, so turn around */
void FsGame::botSteer(int target, quint32 frame)
{
  const double hp = botHealth(target);

  if (hp < m_botSteerHp || m_botSteerFrame == 0 || frame < m_botSteerFrame)
  {
    m_botSteerHp = hp;
    m_botSteerFrame = frame;
  }
  else if (hp > m_botSteerHp)
    m_botSteerHp = hp; /* refilled (a new round or stock) */
  else if (frame - m_botSteerFrame >= FS_BOT_NO_DAMAGE)
  {
    m_botFlip = !m_botFlip;
    m_botSteerFrame = frame;
  }
}

/* +1: the other player is to this player's right; -1: to the left; 0: not known */
int FsGame::botSide(int player)
{
  const QVector<FsHealth> &mine = m_botPos[player - 1];
  const QVector<FsHealth> &theirs = m_botPos[2 - player];
  int votes = 0;

  for (int i = 0; i < mine.size() && i < theirs.size(); i++)
  {
    const double a = readHealth(mine[i]);
    const double b = readHealth(theirs[i]);
    if (a == a && b == b && a != b)
      votes += b > a ? 1 : -1;
  }
  return votes > 0 ? 1 : votes < 0 ? -1 : 0;
}

/* How far apart the players are, in the game's own units; -1 if not known */
double FsGame::botDistance()
{
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < m_botPos[0].size() && i < m_botPos[1].size(); i++)
    {
      const FsHealth &a = m_botPos[0][i];
      /* Floats first: a 16-bit half of a float isn't a distance */
      if (pass == 0 && a.type != FsHealth::F32BE && a.type != FsHealth::F32LE)
        continue;
      const double x = readHealth(a);
      const double y = readHealth(m_botPos[1][i]);
      if (x == x && y == y)
        return qAbs(x - y);
    }
  return -1;
}

/* What gets set low for this player: the health found, or (when that didn't
 * end the fight, or is too long a list) the wider list it was narrowed from.
 * Never values the game put straight back: those are copies. */
QVector<FsHealth> FsGame::botWriteList(int player)
{
  const int p = player - 1;
  const QVector<FsHealth> *src = nullptr;

  if (m_botWriteOverride)
    src = m_botWriteOverride;
  else if (m_botTier[p] == 0 && !m_botHp[p].isEmpty() && m_botHp[p].size() <= FS_BOT_WEAKEN_MAX)
    src = &m_botHp[p];
  else if (!m_botWide[p].isEmpty() && m_botWide[p].size() <= FS_BOT_WIDE_MAX)
    src = &m_botWide[p];
  else if (!m_botHp[p].isEmpty() && m_botHp[p].size() <= FS_BOT_WIDE_MAX)
    src = &m_botHp[p];
  QVector<FsHealth> out;
  if (src)
    for (const FsHealth &h : *src)
      if (!m_botReverted[p].contains(FsLearner::healthKey(h)))
        out.append(h);
  return out;
}

/* Set low from the wider list: any of those values running out is a knockout */
bool FsGame::botWriteOut(int player)
{
  const int p = player - 1;

  if (m_botTier[p] == 0 || m_botDamage)
    return false;
  for (const FsHealth &h : m_botWritten[p])
  {
    if (m_botReverted[p].contains(FsLearner::healthKey(h)))
      continue;
    const double v = readHealth(h);
    if (v == v && FsHealth::empty(v, h.type))
      return true;
  }
  return false;
}

static QString fs_type_name(quint8 type)
{
  switch (type)
  {
  case FsHealth::U8: return "8-bit";
  case FsHealth::U16BE: return "16-bit";
  case FsHealth::U16LE: return "16-bit LE";
  case FsHealth::F32BE: return "decimal";
  case FsHealth::F32LE: return "decimal LE";
  default: return "?";
  }
}

/* The player's idea (Juju's): leave the loser one hit's worth of health, so
 * the next hit is a real knockout that the game handles itself */
void FsGame::botWeaken(int player)
{
  const QVector<FsHealth> list = botWriteList(player);

  m_botWeakenedAt = 0;
  if (list.isEmpty())
  {
    emit logMessage(QString("auto setup: Player %1's health isn't narrowed down enough to set it low "
                            "(%2 values), so they fight it out")
      .arg(player).arg(qMax(m_botHp[player - 1].size(), m_botWide[player - 1].size())));
    return;
  }
  /* Floats first, then 16-bit, then single bytes, and never two writes to
   * the same bytes: a 16-bit number can be half of a float */
  QVector<FsHealth> order;
  for (quint8 type : { quint8(FsHealth::F32BE), quint8(FsHealth::F32LE), quint8(FsHealth::U16BE),
                       quint8(FsHealth::U16LE), quint8(FsHealth::U8) })
    for (const FsHealth &h : list)
      if (h.type == type)
        order.append(h);
  QSet<quint32> written;
  auto overlaps = [&](const FsHealth &h) {
    for (int j = 0; j < FsHealth::size(h.type); j++)
      if (written.contains(h.addr + static_cast<quint32>(j)))
        return true;
    for (int j = 0; j < FsHealth::size(h.type); j++)
      written.insert(h.addr + static_cast<quint32>(j));
    return false;
  };
  /* Read them all first: some overlap (a 16-bit number and its low byte) */
  QVector<double> now;
  for (const FsHealth &h : order)
    now.append(readHealth(h));

  m_botWrites.clear();
  m_botWritten[player - 1].clear();
  for (int i = 0; i < order.size(); i++)
  {
    const FsHealth &h = order[i];
    const double v = now[i];
    if (!(v == v) || overlaps(h))
      continue;

    double target;
    if (m_botDamage)
    {
      /* Smash-style: damage so high that the next hit sends them flying */
      target = h.type == FsHealth::U8 ? 250 : 300;
      if (v >= target)
        continue;
    }
    else
    {
      if (v <= 0)
        continue;
      target = v * FS_BOT_WEAKEN_SHARE;
      if (h.type != FsHealth::F32BE && h.type != FsHealth::F32LE)
        target = qMax(1.0, std::ceil(target));
      if (target >= v)
        continue;
    }

    uchar bytes[4] = { 0, 0, 0, 0 };
    switch (h.type)
    {
    case FsHealth::U8:
      bytes[0] = static_cast<uchar>(target);
      break;
    case FsHealth::U16BE:
      qToBigEndian(static_cast<quint16>(target), bytes);
      break;
    case FsHealth::U16LE:
      qToLittleEndian(static_cast<quint16>(target), bytes);
      break;
    case FsHealth::F32BE:
    case FsHealth::F32LE:
    {
      const float f = static_cast<float>(target);
      quint32 bits = 0;
      std::memcpy(&bits, &f, 4);
      if (h.type == FsHealth::F32BE)
        qToBigEndian(bits, bytes);
      else
        qToLittleEndian(bits, bytes);
      break;
    }
    default:
      continue;
    }
    const size_t n = m_core->memory().writeBuffer(bytes, h.addr, static_cast<size_t>(FsHealth::size(h.type)));
    const double back = readHealth(h);
    m_botWrites.append({ h, v, target });
    m_botWritten[player - 1].append(h);

    if (m_botWrites.size() <= 6)
      emit logMessage(QString("auto setup: write P%1 %2 %3 at 0x%4: %5 -> %6, %7 bytes written, reads back %8")
        .arg(player).arg(m_botDamage ? "damage" : "health").arg(fs_type_name(h.type))
        .arg(h.addr, 8, 16, QLatin1Char('0')).arg(v).arg(target).arg(n).arg(back));
  }
  if (m_botWrites.size() > 6)
    emit logMessage(QString("auto setup: ... %1 values written for P%2 in all")
      .arg(m_botWrites.size()).arg(player));
  if (!m_botWrites.isEmpty())
  {
    m_botWritePlayer = player;
    m_botWriteFrame = m_botNow;
    m_botWriteRead = false;
    m_botWeakenedAt = qMax<quint32>(1, m_botNow);
  }
}

/* A moment after a write: did it stay? A copy of the health (what the screen
 * shows, say) is put back by the game from the real one right away. */
void FsGame::botCheckWrites(quint32 frame)
{
  const int p = m_botWritePlayer - 1;

  if (m_botWrites.isEmpty() || p < 0)
    return;
  if (!m_botWriteRead && frame - m_botWriteFrame >= 2)
  {
    int kept = 0;
    for (const BotWrite &w : m_botWrites)
    {
      const double v = readHealth(w.h);
      if (v == v && qAbs(v - w.wrote) <= qAbs(v - w.before))
        kept++;
    }
    m_botWriteRead = true;
    emit logMessage(QString("auto setup: 2 frames later, %1 of %2 values for P%3 still hold what was written")
      .arg(kept).arg(m_botWrites.size()).arg(p + 1));
  }
  if (frame - m_botWriteFrame < 45)
    return;

  int reverted = 0;
  for (const BotWrite &w : m_botWrites)
  {
    const double v = readHealth(w.h);
    if (v == v && v != w.wrote && qAbs(v - w.before) < qAbs(v - w.wrote))
    {
      m_botReverted[p].insert(FsLearner::healthKey(w.h));
      reverted++;
    }
  }
  const int total = m_botWrites.size();
  m_botWrites.clear();
  if (!reverted)
    return;
  emit logMessage(QString("auto setup: the game put back %1 of the %2 values written for P%3 "
                          "(copies of the health, not the health itself)")
    .arg(reverted).arg(total).arg(p + 1));
  if (reverted == total && !m_botDamage && (m_bot == BotFight || m_bot == BotAfterKO))
  {
    /* None of them was the real health: the wider list, right away */
    if (m_botTier[p] == 0 && !m_botWide[p].isEmpty())
    {
      m_botTier[p] = 1;
      emit logMessage(QString("auto setup: setting P%1 low again from the wider list").arg(p + 1));
    }
    botWeaken(p + 1);
  }
}

void FsGame::botRelease(QRetroInputJoypad *pads)
{
  for (int port = 0; port < 2; port++)
    pads[port].setOverride(false);
}

/* Someone attacks `target`: Mix-Up itself, or the players (their own
 * controllers). Nobody (attacker 0): both controllers held still. */
void FsGame::botHands(QRetroInputJoypad *pads, int attacker, int target, quint32 frame)
{
  if (attacker == 0)
    botPads(pads, 0, frame);
  else if (!m_botHuman || m_botSim)
  {
    botPads(pads, attacker, frame);
    if (target)
      botSteer(target, frame);
  }
  else
    botRelease(pads);
}

/* A whole number, never a piece of one: a byte or 16-bit value that sits
 * inside a decimal (or a byte inside a 16-bit value) on the same list goes */
void FsGame::botPreferWhole(QVector<FsHealth> &list) const
{
  QVector<FsHealth> kept;
  for (const FsHealth &h : list)
  {
    bool inside = false;
    for (const FsHealth &o : list)
      if (FsHealth::size(o.type) > FsHealth::size(h.type) && h.addr >= o.addr &&
          h.addr + FsHealth::size(h.type) <= o.addr + FsHealth::size(o.type))
        inside = true;
    if (!inside)
      kept.append(h);
  }
  list = kept;
}

/* ------------------------------------------------------- health readings */

/* Most of this player's health values have run out */
bool FsGame::botOut(int player)
{
  const QVector<FsHealth> &list = m_botHp[player - 1];
  int out = 0;

  if (list.isEmpty())
    return false;
  for (const FsHealth &h : list)
  {
    const double v = readHealth(h);
    if (v == v && FsHealth::empty(v, h.type))
      out++;
  }
  return out >= (list.size() + 1) / 2;
}

double FsGame::botHealth(int player)
{
  double sum = 0;

  for (const FsHealth &h : m_botHp[player - 1])
  {
    const double v = readHealth(h);
    if (v == v)
      sum += v;
  }
  /* Damage goes up when hit: as "health", lower is worse either way */
  return m_botDamage ? -sum : sum;
}

/* After a knockout in a stock game: the loser's bytes that went down by one
 * (the stock count), narrowed with every knockout */
void FsGame::botStockScan(int loser, const FsSnapshot &before, const FsSnapshot &after)
{
  QVector<FsCandidate> &list = m_botStock[loser - 1];

  if (before.isEmpty() || after.isEmpty())
    return;
  if (m_botStockKOs[loser - 1] == 0)
  {
    list.clear();
    for (int i = 0; i < before.size() && i < after.size(); i++)
    {
      const int n = qMin(before[i].data.size(), after[i].data.size());
      const uchar *pb = reinterpret_cast<const uchar *>(before[i].data.constData());
      const uchar *pa = reinterpret_cast<const uchar *>(after[i].data.constData());
      for (int k = 0; k < n; k++)
        if (pb[k] >= 1 && pb[k] <= 9 && pa[k] + 1 == pb[k])
          list.append({ before[i].start + static_cast<quint32>(k), pa[k] });
      if (list.size() > 200000)
        break;
    }
  }
  else
  {
    QVector<FsCandidate> kept;
    for (const FsCandidate &c : list)
    {
      const int b = FsLearner::byteAt(before, c.addr);
      const int a = FsLearner::byteAt(after, c.addr);
      if (b >= 1 && a + 1 == b)
        kept.append({ c.addr, static_cast<quint8>(a) });
    }
    list = kept;
  }
  m_botStockKOs[loser - 1]++;
  emit logMessage(QString("auto setup: stock count, %1 possible values for Player %2 after %3 knockouts")
    .arg(list.size()).arg(loser).arg(m_botStockKOs[loser - 1]));
}

/* 0: no stocks left, 1: some left, -1: not known */
int FsGame::botStocksLeft(int player)
{
  const QVector<FsCandidate> &list = m_botStock[player - 1];
  int zero = 0, read = 0;

  if (list.isEmpty() || list.size() > 2000)
    return -1;
  for (const FsCandidate &c : list)
  {
    quint8 v = 0;
    if (!m_core->memory().readValue<quint8>(&v, c.addr))
      continue;
    read++;
    zero += v == 0;
  }
  if (read == 0)
    return -1;
  return zero * 2 > read ? 0 : 1;
}

/* Found for sure (seen at two knockouts, and few): leave the loser one stock,
 * so a single knockout ends the match */
void FsGame::botLastStock(int player)
{
  const QVector<FsCandidate> &list = m_botStock[player - 1];

  if (m_botStockKOs[player - 1] < 2 || list.isEmpty() || list.size() > FS_BOT_WEAKEN_MAX)
    return;
  for (const FsCandidate &c : list)
  {
    quint8 v = 0;
    if (m_core->memory().readValue<quint8>(&v, c.addr) && v > 1)
      m_core->memory().writeValue<quint8>(1, c.addr);
  }
}

/* ------------------------------------------------ the fight's save state */

void FsGame::botSaveState()
{
  if (!m_core || !m_booted)
    return;
  const size_t size = m_core->serializeSize();
  QByteArray data(static_cast<int>(size), 0);

  if (size > 0 && m_core->serialize(data.data(), size))
  {
    m_fightState = data;
    m_botStateResult = 1;
  }
  else
    m_botStateResult = -1;
}

void FsGame::botLoadState()
{
  if (!m_core || !m_booted || m_fightState.isEmpty())
  {
    m_botStateResult = -1;
    return;
  }
  const bool loaded = m_core->unserialize(m_fightState.constData(), static_cast<size_t>(m_fightState.size()),
                                          isDolphin());
  if (!loaded && isDolphin())
  {
    /* Dolphin may be left half changed (see restoreState) and is stopped now:
     * give up on this setup and start the game again */
    botFail("the fight could not be reloaded, so the game starts again", m_frame);
    boot();
    return;
  }
  m_botStateResult = loaded ? 1 : -1;
}

/* Back to the start of the fight, then on to `next` */
void FsGame::botLoad(int next, quint32 frame)
{
  m_botNext = next;
  m_bot = BotLoading;
  m_botStepStart = frame;
  m_botStateResult = 0;
  m_pending.clear();
  clearFlipWatch();
  for (int r = 0; r < 2; r++)
  {
    m_hpEmptied[r].clear();
    m_hpFull[r].clear();
    m_hpTwice[r].clear();
  }
  m_noSampleUntil = 0xFFFFFFFFu;
  QMetaObject::invokeMethod(this, &FsGame::botLoadState, Qt::QueuedConnection);
}

/* The fight has been reloaded: start step `next` */
void FsGame::botStart(int next, quint32 frame)
{
  m_bot = next;
  m_botStepStart = frame;
  m_botSegment = 0;
  m_botRng.seed(QRandomGenerator::global()->generate());
  m_botAlive = false;
  m_botFlip = false;
  m_botWeakenAt = 0;
  m_botWeakenedAt = 0;
  m_botWrites.clear();
  m_botNow = frame;
  m_botSteerFrame = 0;
  m_botSteerHp = 0;

  switch (next)
  {
  case BotIdle:
    m_learner.guideCalm(captureSnapshot());
    break;
  case BotMove:
    m_botMoveA = captureSnapshot();
    break;
  case BotHit:
    m_botAttackSeen = 0;
    m_botHitAt = 0;
    m_botLastPress = 0;
    m_botSimAttack = 0;
    m_botLastVal.clear();
    m_botChanges.clear();
    m_botClose = false;
    m_botD0 = 0;
    m_botBestD = 1e30;
    m_learnerBefore = m_learner;
    {
      const FsSnapshot snap = captureSnapshot();
      if (m_botFresh.isEmpty())
        m_botFresh = snap; /* the fight as saved: health full */
      m_learner.guideBase(snap);
    }
    break;
  case BotConfirm:
  {
    m_botGroupStart.clear();
    m_botZeroAt.clear();
    m_botConfirmed.clear();
    m_botRefillAt = 0;
    for (const FsHealth &h : m_botGroup)
      m_botGroupStart[FsLearner::healthKey(h)] = readHealth(h);
    m_botBadReadsBefore = m_badReads.load();
    m_botWriteOverride = &m_botGroup;
    botWeaken(m_botConfirmVictim);
    m_botWriteOverride = nullptr;
    m_botWroteAt = frame;
    break;
  }
  case BotPrime:
    m_botPrimeHp = botHealth(m_botRun % 2 + 1);
    m_botPrimed = false;
    break;
  case BotFight:
    m_noSampleUntil = frame + 120;
    botLastStock(3 - (m_botRun % 2 + 1));
    botWeaken(3 - (m_botRun % 2 + 1));
    m_botPreKO.clear();
    break;
  case BotVerify:
    enterPhase(Playing, frame);
    m_botDetected = 0;
    m_botKOFrame = 0;
    m_botRefilled = false;
    break;
  default:
    break;
  }
  botStatus();
}

void FsGame::botFail(const QString &reason, quint32 frame)
{
  botRelease(m_core->input()->joypads());
  m_core->setFastForwarding(false);
  m_core->setFastForwardPresentRate(0.0);
  if (QRetroAudio *audio = m_core->audio())
    audio->setMute(false);
  m_bot = BotFailed;
  emit logMessage("auto setup: stopped, " + reason);

  {
    std::lock_guard<std::mutex> lock(m_profileLock);
    m_profile.hasRules = false;
    m_profile.manualScoring = false;
    for (int r = 0; r < 2; r++)
    {
      m_profile.rules[r].clear();
      m_profile.counters[r].clear();
      m_profile.zeros[r].clear();
      m_profile.health[r].clear();
    }
  }
  m_learner = FsLearner();
  m_pending.clear();
  clearFlipWatch();
  enterPhase(Learning, frame); /* the setup by hand, from its first step */
  m_noSampleUntil = frame + 120;
  setStage(FsStageLearn,
    QString("AUTO SETUP couldn't finish this game (%1).  Finish it by hand: follow the "
            "steps below.").arg(reason));
  guideStatus();
}

void FsGame::botFinish(quint32 frame)
{
  botRelease(m_core->input()->joypads());
  m_core->setFastForwarding(false);
  m_core->setFastForwardPresentRate(0.0);
  if (QRetroAudio *audio = m_core->audio())
    audio->setMute(false);
  m_bot = BotOff;

  const double fps = m_botFps;
  {
    std::lock_guard<std::mutex> lock(m_profileLock);
    m_profile.botFps = static_cast<int>(fps + 0.5);
    if (m_rom.core == "dolphin" && fps > 0 && fps < FS_BOT_SLOW_FPS && !m_profile.dualCore &&
        !m_fixed.singleCore)
    {
      m_profile.dualCore = true;
      emit logMessage(QString("auto setup: %1 fps at normal speed, too slow, so dual core is on "
                              "for this game from its next launch").arg(fps, 0, 'f', 1));
    }
  }
  emit profileChanged();
  emit logMessage(QString("auto setup: done. %1 of %2 check fights detected right, %3 fps at "
                          "normal speed, %4")
    .arg(m_botVerifyOk).arg(FS_BOT_VERIFY_RUNS).arg(fps, 0, 'f', 1)
    .arg(m_botType == 1 ? "a stock game" : m_botType == 0 ? "a game with rounds" : "rounds or stocks not seen"));
  enterPhase(Done, frame);
  setStage(FsStagePlay, QString());
  emit setupFinished();
}

void FsGame::reportWinner(int winner)
{
  if (m_bot == BotVerify)
  {
    m_botDetected = winner;
    m_botDetectedFrame = m_frame;
    return;
  }
  emit winnerDetected(winner);
}

/* --------------------------------------------------------- every frame */

/* Returns true when the rest of the frame (learning, watching) is skipped */
bool FsGame::botFrame(QRetroInputJoypad *pads, quint32 frame)
{
  m_botNow = frame;
  if (!m_botWrites.isEmpty())
    botCheckWrites(frame);
  /* F5 / F6 / F7 do nothing while the bot plays */
  if (m_bot != BotWaitFight)
  {
    if (m_labelRequested.exchange(0))
      emit logMessage("auto setup: F5 / F6 ignored, Mix-Up is playing the fights");
    m_undoRequested = false;
    m_guideStepRequested = false;
  }

  switch (m_bot)
  {
  case BotWaitFight:
    if (m_botStyle == FsStylePoints)
    {
      botFail("this game is won on points, not knockouts", frame);
      return true;
    }
    if (m_labelRequested.exchange(0))
      emit logMessage("auto setup: F5 / F6 ignored, start a fight and press F9 first");
    if (!m_botStepRequested.exchange(false))
      return true;
    m_bot = BotSaving;
    m_botStateResult = 0;
    if (QRetroAudio *audio = m_core->audio())
      audio->setMute(!m_botHuman);
    QMetaObject::invokeMethod(this, &FsGame::botSaveState, Qt::QueuedConnection);
    botPads(pads, 0, frame);
    return true;

  case BotSaving:
  {
    botPads(pads, 0, frame);
    const int result = m_botStateResult.load();
    if (result < 0)
    {
      m_bot = BotWaitFight;
      emit logMessage("auto setup: the fight could not be saved");
      botStatus();
      return true;
    }
    if (result > 0)
    {
      emit logMessage(QString("auto setup: fight saved (%1 MB), Mix-Up takes the controllers")
        .arg(m_fightState.size() / 1048576));
      if (!m_botHuman)
      {
        m_core->setFastForwarding(true);
        m_core->setFastForwardPresentRate(10.0); /* drawing less leaves more for the game */
      }
      botLoad(BotIdle, frame);
    }
    return true;
  }

  case BotLoading:
  {
    botPads(pads, 0, frame);
    if (frame - m_botStepStart >= 900)
    {
      /* Never hold the controllers on a load that doesn't finish */
      botFail("going back to the start of the fight didn't finish within 15 s", frame);
      return true;
    }
    const int result = m_botStateResult.load();
    if (result < 0)
    {
      botFail("the fight could not be reloaded", frame);
      return true;
    }
    if (result > 0)
    {
      m_bot = BotSettle;
      m_botStepStart = frame;
    }
    return true;
  }

  case BotSettle:
    botPads(pads, 0, frame);
    if (frame - m_botStepStart >= FS_BOT_SETTLE)
      botStart(m_botNext, frame);
    return true;

  case BotIdle:
    botPads(pads, 0, frame);
    if ((frame - m_botStepStart) % 20 == 0)
      m_learner.guideIdle(captureSnapshot());
    if (frame - m_botStepStart >= FS_BOT_IDLE)
      botLoad(BotMove, frame);
    return true;

  case BotMove:
  {
    /* Hold right, then left, with one player; the other stands still */
    const int player = m_botMoveTest % 2 + 1;
    const quint32 t = frame - m_botStepStart;

    for (int port = 0; port < 2; port++)
    {
      if (port + 1 != player || t >= 2 * FS_BOT_MOVE_FRAMES)
        pads[port].setOverride(true);
      else if (t < FS_BOT_MOVE_FRAMES)
        pads[port].setOverride(true, 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT, 32767, 0);
      else
        pads[port].setOverride(true, 1u << RETRO_DEVICE_ID_JOYPAD_LEFT, -32767, 0);
    }
    if (t == FS_BOT_MOVE_FRAMES)
      m_botMoveB = captureSnapshot();
    else if (t == 2 * FS_BOT_MOVE_FRAMES)
    {
      m_learner.moveTest(player, m_botMoveA, m_botMoveB, captureSnapshot());
      m_botMoveA.clear();
      m_botMoveB.clear();
      if (++m_botMoveTest < FS_BOT_MOVE_TESTS)
      {
        botLoad(BotMove, frame);
        return true;
      }
      fs_pair(m_learner.positions(1), m_learner.positions(2), &m_botPos[0], &m_botPos[1]);
      emit logMessage(QString("auto setup: positions, %1 values for P1 and %2 for P2, %3 pairs")
        .arg(m_learner.positionCount(1)).arg(m_learner.positionCount(2)).arg(m_botPos[0].size()));
      botLoad(BotHit, frame);
    }
    return true;
  }

  case BotHit:
  {
    /* Whoever has been hit fewer times is the one standing still */
    const int victim = m_botHits[1] <= m_botHits[0] ? 2 : 1;
    const int attacker = 3 - victim;

    if (m_botHuman)
    {
      /* The players: the attacker lands a hit. Seen in memory: something of
       * the victim's goes down (and, once known, the attacker's stays put).
       * A second after that the step is taken. */
      const quint32 t = frame - m_botStepStart;
      if (m_botSim)
      {
        /* Testing: play the players' part as they're told to: walk up, hit
         * for a second, stop */
        const double d = botDistance();
        if (!m_botSimAttack)
        {
          if (t == 1 || d < m_botBestD - 1e-3)
          {
            m_botBestD = d;
            m_botBestFrame = frame;
          }
          if (d < 0 || frame - m_botBestFrame >= 15 || t >= FS_BOT_APPROACH_MAX)
            m_botSimAttack = frame;
          for (int port = 0; port < 2; port++)
          {
            if (port + 1 != attacker)
              pads[port].setOverride(true);
            else
            {
              const bool right = botSide(attacker) >= 0 ? botSide(attacker) > 0 : port == 0;
              pads[port].setOverride(true, 1u << (right ? RETRO_DEVICE_ID_JOYPAD_RIGHT : RETRO_DEVICE_ID_JOYPAD_LEFT),
                                     right ? 32767 : -32767, 0);
            }
          }
        }
        else if (frame - m_botSimAttack < 60)
          botPads(pads, attacker, frame);
        else
          botPads(pads, 0, frame);
      }
      else
        botHands(pads, attacker, victim, frame);
      /* Health changes only when a hit lands. Values that keep changing
       * (counters, animation, noise) are watched every frame and dropped. */
      QSet<quint64> noisy;
      for (int r = 1; r <= 2; r++)
      {
        const QVector<FsHealth> &list = m_learner.health(r);
        if (m_learner.healthCount(r) <= 0 || list.size() > 4000)
          continue;
        for (const FsHealth &h : list)
        {
          const quint64 key = (static_cast<quint64>(r) << 48) ^ FsLearner::healthKey(h);
          const double v = readHealth(h);
          auto it = m_botLastVal.find(key);
          if (it != m_botLastVal.end() && it.value() != v && !(v != v && it.value() != it.value()))
            m_botChanges[key]++;
          m_botLastVal[key] = v;
        }
      }
      if (pads[attacker - 1].bitmask() & ((1 << RETRO_DEVICE_ID_JOYPAD_A) | (1 << RETRO_DEVICE_ID_JOYPAD_B) |
                                          (1 << RETRO_DEVICE_ID_JOYPAD_X) | (1 << RETRO_DEVICE_ID_JOYPAD_Y) |
                                          (1 << RETRO_DEVICE_ID_JOYPAD_L) | (1 << RETRO_DEVICE_ID_JOYPAD_R)))
      {
        if (!m_botAttackSeen)
          m_botAttackSeen = frame;
        m_botLastPress = frame;
      }
      /* The step ends once the attacker has stopped pressing for 1.5 s (they
       * were told: one hit, then stop). What went down is looked at then. */
      const bool ready = m_botAttackSeen && frame - m_botLastPress >= 90;
      if (!ready && t < FS_BOT_HUMAN_WAIT)
        return true;
      if (!ready)
        emit logMessage(QString("auto setup: no hit by Player %1 seen in 30 s").arg(attacker));
      /* Values that changed more than a few times in this step aren't health */
      for (int r = 1; r <= 2; r++)
      {
        QSet<quint64> busy;
        for (const FsHealth &h : m_learner.health(r))
          if (m_botChanges.value((static_cast<quint64>(r) << 48) ^ FsLearner::healthKey(h)) > 4)
            busy.insert(FsLearner::healthKey(h));
        if (!busy.isEmpty())
          m_learner.guideDrop(r, busy);
      }
      (void)noisy;
    }
    else
    {

    /* Walk over first (no attacks): until the distance stops shrinking or
     * is a small part of what it was. Then attack for a few seconds. */
    if (!m_botClose)
    {
      const double d = botDistance();
      const quint32 t = frame - m_botStepStart;
      if (d < 0)
        m_botClose = true; /* positions unknown: attack while walking, as before */
      else
      {
        if (t == 1 || m_botD0 <= 0)
          m_botD0 = d;
        if (d < m_botBestD - 1e-3 || t == 1)
        {
          m_botBestD = d;
          m_botBestFrame = frame;
        }
        if (d <= m_botD0 * 0.15 || frame - m_botBestFrame >= 15 || t >= FS_BOT_APPROACH_MAX)
        {
          m_botClose = true;
          m_botStepStart = frame - FS_BOT_HIT_FRAMES + FS_BOT_ATTACK_FRAMES;
        }
        for (int port = 0; port < 2; port++)
        {
          if (port + 1 != attacker)
            pads[port].setOverride(true);
          else
          {
            const bool right = botSide(attacker) >= 0 ? botSide(attacker) > 0 : port == 0;
            pads[port].setOverride(true, 1u << (right ? RETRO_DEVICE_ID_JOYPAD_RIGHT : RETRO_DEVICE_ID_JOYPAD_LEFT),
                                   right ? 32767 : -32767, 0);
          }
        }
        return true;
      }
    }
    botPads(pads, attacker, frame);
    if (frame - m_botStepStart < FS_BOT_HIT_FRAMES)
      return true;
    }

    m_learner.guideHit(captureSnapshot(), victim);
    /* A miss: nothing of the victim's went down. Smash-style games are
     * judged by damage going up instead; other games only fall back to that
     * after three tries, as many things go up when someone is hit. */
    const bool noHealth = m_learner.healthCount(victim) <= 0;
    const bool noDamage = m_learner.damage(victim).isEmpty();
    const bool missed = m_botStyle == FsStyleDamage ? noDamage : noHealth && (noDamage || m_botTries < 3);
    if (missed)
    {
      /* No hit landed, or this player's list started from a step where no
       * hit landed: forget the attempt, and after two the list as well */
      m_learner = m_learnerBefore;
      m_botTries++;
      if (m_botTries >= 2 && m_botHits[victim - 1] > 0)
      {
        m_learner.guideForget(victim);
        m_botHits[victim - 1] = 0;
      }
      if (m_botTries >= FS_BOT_TRIES * 2)
      {
        botFail(QString("Player %1 couldn't land a hit").arg(attacker), frame);
        return true;
      }
      emit logMessage(QString("auto setup: Player %1's attack missed, trying again").arg(attacker));
    }
    else
    {
      m_botTries = 0;
      m_botHits[victim - 1]++;
      /* The attacker's list came from a step where nothing landed: start it over */
      if ((m_botStyle == FsStyleDamage ? m_learner.damage(attacker).isEmpty() && m_botHits[attacker - 1] > 0
                                       : m_learner.healthCount(attacker) == 0) &&
          m_botHitSteps < FS_BOT_HIT_STEPS_MAX / 2)
      {
        m_learner.guideForget(attacker);
        m_botHits[attacker - 1] = 0;
      }
      m_botHitStep = m_botHits[0] + m_botHits[1];
      emit logMessage(QString("auto setup: health step %1 done, P1 %2 values, P2 %3")
        .arg(m_botHitStep).arg(m_learner.healthCount(1)).arg(m_learner.healthCount(2)));
    }
    /* Enough of them each way; or many steps and still unsure (games
     * without health): go on with what was found */
    /* Then more, until each player's list is short enough to set low, as
     * long as the steps still narrow it down */
    auto count = [&](int player) {
      int n = m_botStyle == FsStyleDamage ? -1 : m_learner.healthCount(player);
      if (n <= 0)
        n = m_learner.damage(player).size();
      return n;
    };
    if (!missed)
    {
      const int sum = count(1) + count(2);
      m_botStall = sum < m_botLastCount ? 0 : m_botStall + 1;
      m_botLastCount = sum;
    }
    const bool enough = m_botHits[0] >= FS_BOT_HIT_STEPS / 2 && m_botHits[1] >= FS_BOT_HIT_STEPS / 2;
    const bool shortLists = count(1) <= FS_BOT_WEAKEN_MAX && count(2) <= FS_BOT_WEAKEN_MAX;
    if ((!enough || (!shortLists && m_botStall < (m_botHuman ? 2 : 4))) &&
        ++m_botHitSteps < (m_botHuman ? FS_BOT_HUMAN_STEPS : FS_BOT_HIT_STEPS_MAX))
    {
      botLoad(BotHit, frame);
      return true;
    }
    m_botTries = 0;
    {
      /* Positions go down when a hit pushes someone back: they aren't health */
      QSet<quint32> posBytes;
      for (int r = 0; r < 2; r++)
        for (const FsHealth &h : m_learner.positions(r + 1))
          for (int j = 0; j < FsHealth::size(h.type); j++)
            posBytes.insert(h.addr + static_cast<quint32>(j));
      /* Both players' health sits at the same place in each player's data */
      auto narrow = [&](QVector<FsHealth> *lists) {
        for (int r = 0; r < 2; r++)
        {
          QVector<FsHealth> kept;
          for (const FsHealth &h : lists[r])
            if (!posBytes.contains(h.addr))
              kept.append(h);
          if (!kept.isEmpty())
            lists[r] = kept;
        }
        /* Short enough to set low as they are: no pairing (a wrong pairing
         * can throw the real health out) */
        if (lists[0].size() <= FS_BOT_WEAKEN_MAX && lists[1].size() <= FS_BOT_WEAKEN_MAX)
          return;
        QVector<FsHealth> a, b;
        fs_pair(lists[0], lists[1], &a, &b);
        if (a.isEmpty())
          return;
        /* Each value once per player (one may pair with several) */
        auto unique = [](const QVector<FsHealth> &list) {
          QVector<FsHealth> out;
          QSet<quint64> seen;
          for (const FsHealth &h : list)
            if (!seen.contains(FsLearner::healthKey(h)))
            {
              seen.insert(FsLearner::healthKey(h));
              out.append(h);
            }
          return out;
        };
        lists[0] = unique(a);
        lists[1] = unique(b);
      };
      /* Only numbers that look like full health when the fight starts */
      m_botReadsNoisy = m_badReads.load() > m_botBadReadsBefore;
      for (int r = 0; r < 2; r++)
      {
        m_botHp[r].clear();
        for (const FsHealth &h : m_learner.health(r + 1))
          if (botPlausible(h, FsLearner::valueAt(m_botFresh, h.addr, h.type)))
            m_botHp[r].append(h);
      }
      botPreferWhole(m_botHp[0]);
      botPreferWhole(m_botHp[1]);
      emit logMessage(QString("auto setup: %1 of P1's and %2 of P2's values look like full health "
                              "at the start of the fight")
        .arg(m_botHp[0].size()).arg(m_botHp[1].size()));
      for (int r = 0; r < 2; r++)
      {
        m_botWide[r].clear();
        for (const FsHealth &h : m_botHp[r])
          if (!posBytes.contains(h.addr))
            m_botWide[r].append(h);
      }
      narrow(m_botHp);

      /* Smash-style games: damage that goes up, instead of health */
      if (m_botStyle == FsStyleDamage || m_botHp[0].isEmpty() || m_botHp[1].isEmpty())
      {
        QVector<FsHealth> dmg[2] = { m_learner.damage(1), m_learner.damage(2) };
        narrow(dmg);
        if (!dmg[0].isEmpty() && !dmg[1].isEmpty())
        {
          for (int r = 0; r < 2; r++)
          {
            m_botWide[r].clear();
            for (const FsHealth &h : m_learner.damage(r + 1))
              if (!posBytes.contains(h.addr))
                m_botWide[r].append(h);
          }
          m_botHp[0] = dmg[0];
          m_botHp[1] = dmg[1];
          m_botDamage = true;
          m_botType = 1;
          emit logMessage(QString("auto setup: damage found (it goes up when hit), %1 values for P1 "
                                  "and %2 for P2: playing it as a stock game")
            .arg(dmg[0].size()).arg(dmg[1].size()));
        }
      }
    }
    if (m_botHp[0].isEmpty() || m_botHp[1].isEmpty())
    {
      botFail("no health values were found", frame);
      return true;
    }
    emit logMessage(QString("auto setup: %1 found, %2 values for P1 and %3 for P2 (%4 and %5 before pairing)")
      .arg(m_botDamage ? "damage" : "health").arg(m_botHp[0].size()).arg(m_botHp[1].size())
      .arg(m_botWide[0].size()).arg(m_botWide[1].size()));
    if (m_botDamage)
    {
      botLoad(BotPrime, frame);
      return true;
    }
    /* Make sure: set them low and see which run out at the knockout and
     * come back after it (the next round, or the next life) */
    botConfirmQueue();
    m_botConfirmVictim = 2;
    botConfirmNext(frame);
    return true;
  }

  case BotConfirm:
    return botConfirmFrame(pads, frame);

  case BotPrime:
  {
    /* The loser gets a few hits in, so a new round (the winner's health full
     * again) can be told from a lost stock (it stays down) */
    const int winner = m_botRun % 2 + 1;
    const int loser = 3 - winner;

    if (m_botType >= 0)
    {
      botStart(BotFight, frame);
      return true;
    }
    botHands(pads, loser, winner, frame);
    if (botHealth(winner) < m_botPrimeHp)
    {
      m_botPrimed = true;
      botStart(BotFight, frame);
    }
    else if (frame - m_botStepStart >= FS_BOT_PRIME_MAX)
      botStart(BotFight, frame);
    return true;
  }

  case BotFight:
  {
    const int winner = m_botRun % 2 + 1;
    const int loser = 3 - winner;

    botHands(pads, winner, loser, frame);
    watchFlips(frame);
    watchHealth(frame);
    if (frame >= m_noSampleUntil && frame % FS_NEGATIVE_EVERY == 0)
      takeNegative(frame);
    if (m_botWeakenAt && frame >= m_botWeakenAt)
    {
      botWeaken(loser);
      m_botWeakenAt = 0;
    }

    const bool wide = m_botTier[loser - 1] != 0;
    const bool out = wide ? botWriteOut(loser) : botOut(loser);
    if (!out)
      m_botAlive = true;
    else if (m_botAlive)
    {
      /* The loser's values that ran out are the real health from now on */
      {
        QVector<FsHealth> kept;
        for (const FsHealth &h : wide ? m_botWritten[loser - 1] : m_botHp[loser - 1])
        {
          const double v = readHealth(h);
          if (v == v && FsHealth::empty(v, h.type) &&
              !m_botReverted[loser - 1].contains(FsLearner::healthKey(h)))
            kept.append(h);
        }
        if (!kept.isEmpty())
          m_botHp[loser - 1] = kept;
        if (wide)
        {
          m_botTier[loser - 1] = 0;
          emit logMessage(QString("auto setup: Player %1's real health is %2 of the wider list")
            .arg(loser).arg(kept.size()));
        }
      }
      m_botKOFrame = frame;
      m_botWinnerHpAtKO = botHealth(winner);
      m_botSnapTaken = false;
      m_botStockScanned = false;
      m_bot = BotAfterKO;
      m_noSampleUntil = 0xFFFFFFFFu;
      emit logMessage(QString("auto setup: knockout, Player %1 won (%2 s into the fight)")
        .arg(winner).arg((frame - m_botStepStart) / 60));
      return true;
    }
    /* Stock games: a moment before each knockout, to find the stock count.
     * Taken only when the knockout hasn't happened yet this frame. */
    if (m_botType != 0 && (frame - m_botStepStart) % 30 == 1)
      m_botPreKO = captureSnapshot();
    const bool weakTimeout = m_botWeakenedAt && !m_botDamage && frame - m_botWeakenedAt >= FS_BOT_WEAK_FIGHT;
    if (weakTimeout && m_botTier[loser - 1] == 0 && m_botWide[loser - 1].size() > m_botHp[loser - 1].size() &&
        m_botWide[loser - 1].size() <= FS_BOT_WIDE_MAX)
    {
      /* Set low and hit, but no knockout: what was found isn't the health */
      m_botTier[loser - 1] = 1;
      emit logMessage(QString("auto setup: no knockout 25 s after setting Player %1 low, so that wasn't "
                              "the health: trying the wider list (%2 values)")
        .arg(loser).arg(m_botWide[loser - 1].size()));
      botLoad(m_botType >= 0 ? BotFight : BotPrime, frame);
      return true;
    }
    if (frame - m_botStepStart >= FS_BOT_FIGHT_MAX || weakTimeout)
    {
      if (++m_botTries >= FS_BOT_TRIES)
      {
        botFail("no knockout within 100 seconds", frame);
        return true;
      }
      emit logMessage("auto setup: no knockout in time, trying again");
      botLoad(m_botType >= 0 ? BotFight : BotPrime, frame);
    }
    return true;
  }

  case BotAfterKO:
  {
    const int winner = m_botRun % 2 + 1;
    const int loser = 3 - winner;

    botPads(pads, 0, frame);
    /* Values that flip after the knockout belong to the result: they mustn't
     * be dropped as "mid-fight" while the bot waits to see what comes next */
    if (!m_botSnapTaken)
      watchFlips(frame);
    watchHealth(frame);

    if (!m_botSnapTaken && frame - m_botKOFrame >= FS_BOT_LABEL_AFTER)
    {
      m_botSnap = captureSnapshot();
      m_botSnapFrame = frame;
      m_botSnapTaken = true;
    }
    if (!m_botSnapTaken)
      return true;

    bool label = false;

    /* Stock games: did that knockout take the last stock? */
    if (m_botType == 1 && !m_botStockScanned)
    {
      botStockScan(loser, m_botPreKO, m_botSnap);
      m_botStockScanned = true;
    }
    const int left = m_botType == 1 ? botStocksLeft(loser) : -1;

    if (m_botType == 0)
      label = true;
    else if (left == 0)
      label = true; /* the last stock: the match is over */
    else if (left > 0 && m_botDamage)
    {
      /* Stocks left. Give the loser 3 s to come back, then keep going */
      if (frame - m_botKOFrame < 180)
        return true;
      m_bot = BotFight;
      m_botAlive = false;
      m_botStepStart = frame;
      m_noSampleUntil = frame + 120;
      m_botWeakenAt = frame + 1;
      m_botPreKO.clear();
      return true;
    }
    else if (!botOut(loser))
    {
      /* Health came back */
      if (m_botType < 0 && m_botPrimed)
      {
        const bool winnerRefilled = botHealth(winner) > m_botWinnerHpAtKO;
        m_botType = winnerRefilled ? 0 : 1;
        emit logMessage(m_botType == 0 ? "auto setup: both players' health refilled, so this game plays rounds"
                                       : "auto setup: only the loser's health came back, so this game plays stocks");
      }
      if (m_botType == 0)
        label = true;
      else if (m_botType == 1)
      {
        /* A stock lost: keep going */
        m_bot = BotFight;
        m_botAlive = true;
        m_botStepStart = frame; /* each stock gets its own time limit */
        m_noSampleUntil = frame + 120;
        m_botPreKO.clear();
        botWeaken(loser);
        return true;
      }
      else
      {
        /* Couldn't tell rounds from stocks (the loser never landed a hit): again */
        emit logMessage("auto setup: couldn't tell rounds from stocks yet, running that knockout again");
        botLoad(BotPrime, frame);
        return true;
      }
    }
    else if (frame - m_botKOFrame >= FS_BOT_MATCH_OVER)
      label = true; /* the match is over */

    if (!label)
      return true;

    applyLabel(winner, m_botSnapFrame, &m_botSnap);
    m_botSnap.clear();
    if (m_phase.load() == Done)
    {
      if (m_profile.manualScoring)
        botFail("the knockouts didn't show a clear result in memory", frame);
      else
        botStartVerify(frame);
      return true;
    }
    m_botRun++;
    m_botTries = 0;
    if (m_botRun >= FS_BOT_RUNS_MAX)
    {
      botFail(QString("still learning after %1 knockouts").arg(m_botRun), frame);
      return true;
    }
    botLoad(m_botType >= 0 ? BotFight : BotPrime, frame);
    return true;
  }

  case BotVerify:
    return botVerifyFrame(pads, frame);

  default:
    return false;
  }
}

/* A number that can be full health: not a little-endian one on a big-endian
 * console, not 0xFFFF / 0xFF (an "unset" marker), not tiny, not huge */
bool FsGame::botPlausible(const FsHealth &h, double start) const
{
  if (!(start == start))
    return false;
  if (m_rom.core == "dolphin" && (h.type == FsHealth::U16LE || h.type == FsHealth::F32LE))
    return false;
  switch (h.type)
  {
  case FsHealth::U8:
    return start >= 20 && start < 255;
  case FsHealth::U16BE:
  case FsHealth::U16LE:
    return start >= 20 && start <= 30000;
  case FsHealth::F32BE:
  case FsHealth::F32LE:
    return start >= 1 && start <= 100000;
  default:
    return false;
  }
}

/* What to try, per player: the health found first, then the rest of the
 * wider list, a group at a time */
void FsGame::botConfirmQueue()
{
  for (int r = 0; r < 2; r++)
  {
    m_botGroups[r].clear();
    m_botEmptiedOnly[r].clear();
    m_botCopies[r].clear();
    QSet<quint64> done;
    QVector<FsHealth> group;
    auto add = [&](const QVector<FsHealth> &list) {
      for (const FsHealth &h : list)
      {
        if (done.contains(FsLearner::healthKey(h)))
          continue;
        done.insert(FsLearner::healthKey(h));
        group.append(h);
        if (group.size() >= FS_BOT_GROUP)
        {
          m_botGroups[r].append(group);
          group.clear();
        }
      }
      if (!group.isEmpty())
      {
        m_botGroups[r].append(group);
        group.clear();
      }
    };
    add(m_botHp[r]);
    add(m_botWide[r]);
    while (m_botGroups[r].size() > FS_BOT_GROUPS_MAX)
      m_botGroups[r].removeLast();
  }
}

void FsGame::botConfirmNext(quint32 frame)
{
  const int p = m_botConfirmVictim - 1;

  if (m_botGroups[p].isEmpty())
  {
    if (!m_botCopies[p].isEmpty())
    {
      /* Copies are fine for seeing a knockout; only setting health low is out */
      m_botHp[p] = m_botCopies[p];
      emit logMessage(QString("auto setup: only copies of Player %1's health were found (%2 values): "
                              "knockouts can be seen, but their health can't be set low, so fights take longer")
        .arg(p + 1).arg(m_botHp[p].size()));
    }
    else if (!m_botEmptiedOnly[p].isEmpty())
    {
      /* Ran out at a knockout but never came back: maybe that knockout ended
       * the match. The best there is. */
      m_botHp[p] = m_botEmptiedOnly[p];
      emit logMessage(QString("auto setup: Player %1's health: %2 values that ran out at a knockout "
                              "(they didn't come back, so not fully sure)")
        .arg(p + 1).arg(m_botHp[p].size()));
    }
    else
    {
      botFail(QString("couldn't make sure which value is Player %1's health").arg(p + 1), frame);
      return;
    }
    m_botConfirmVictim = m_botConfirmVictim == 2 ? 1 : 0;
    if (m_botConfirmVictim)
      botConfirmNext(frame);
    else
    {
      m_botWide[0] = m_botHp[0];
      m_botWide[1] = m_botHp[1];
      botLoad(BotPrime, frame);
    }
    return;
  }
  m_botGroup = m_botGroups[p].takeFirst();
  botLoad(BotConfirm, frame);
}

bool FsGame::botConfirmFrame(QRetroInputJoypad *pads, quint32 frame)
{
  const int victim = m_botConfirmVictim;
  const int attacker = 3 - victim;
  const int p = victim - 1;

  /* The game broke (Dolphin: reads from memory that isn't there): one of
   * those values wasn't health. Smaller groups. */
  if (!m_botReadsNoisy && m_badReads.load() > m_botBadReadsBefore)
  {
    emit logMessage(QString("auto setup: setting those %1 values low broke the game (bad memory reads), "
                            "trying them in smaller groups").arg(m_botGroup.size()));
    if (m_botGroup.size() > 1)
    {
      const int half = m_botGroup.size() / 2;
      m_botGroups[p].prepend(m_botGroup.mid(half));
      m_botGroups[p].prepend(m_botGroup.mid(0, half));
    }
    m_botGroup.clear();
    botConfirmNext(frame);
    return true;
  }

  for (const FsHealth &h : m_botGroup)
  {
    const quint64 key = FsLearner::healthKey(h);
    const double v = readHealth(h);
    if (!(v == v))
      continue;
    if (!m_botZeroAt.contains(key))
    {
      if (FsHealth::empty(v, h.type))
        m_botZeroAt[key] = frame;
    }
    else if (!FsHealth::empty(v, h.type) && frame - m_botZeroAt[key] < 60)
      m_botZeroAt.remove(key); /* empty for a moment only: a flicker, not a knockout */
    else if (frame - m_botZeroAt[key] >= 60 && v >= 0.5 * m_botGroupStart.value(key) &&
             !m_botConfirmed.contains(h))
    {
      m_botConfirmed.append(h);
      if (!m_botRefillAt)
        m_botRefillAt = frame;
    }
  }
  botHands(pads, attacker, victim, frame);

  if (m_botRefillAt && frame - m_botRefillAt >= 30)
  {
    bool held = false;
    for (const FsHealth &h : m_botConfirmed)
      held |= !m_botReverted[p].contains(FsLearner::healthKey(h));
    for (const FsHealth &h : m_botConfirmed)
      if (!m_botCopies[p].contains(h))
        m_botCopies[p].append(h);
    if (!held)
    {
      /* The game put all of them back when they were set low: copies (what
       * the screen shows, say). The knockout came from fighting. Keep looking. */
      emit logMessage(QString("auto setup: found %1 copies of Player %2's health, still looking for the "
                              "one the game uses").arg(m_botConfirmed.size()).arg(victim));
      botConfirmNext(frame);
      return true;
    }
    m_botConfirmed = m_botCopies[p];
    m_botHp[p] = m_botConfirmed;
    QStringList where;
    for (const FsHealth &h : m_botConfirmed.mid(0, 4))
      where << QString("0x%1").arg(h.addr, 8, 16, QLatin1Char('0'));
    emit logMessage(QString("auto setup: Player %1's health confirmed, %2 values (%3): they ran out "
                            "at the knockout and came back after it")
      .arg(victim).arg(m_botConfirmed.size()).arg(where.join(", ")));
    m_botGroups[p].clear();
    m_botConfirmVictim = victim == 2 ? 1 : 0;
    if (m_botConfirmVictim)
      botConfirmNext(frame);
    else
    {
      m_botWide[0] = m_botHp[0];
      m_botWide[1] = m_botHp[1];
      botLoad(BotPrime, frame);
    }
    return true;
  }

  quint32 firstZero = 0;
  for (auto it = m_botZeroAt.constBegin(); it != m_botZeroAt.constEnd(); ++it)
    if (!firstZero || it.value() < firstZero)
      firstZero = it.value();
  if (!firstZero && frame - m_botWroteAt >= (m_botHuman ? FS_BOT_HUMAN_WAIT : FS_BOT_CONFIRM_HIT))
  {
    emit logMessage(QString("auto setup: those %1 values didn't run out within %3 s: not Player %2's health")
      .arg(m_botGroup.size()).arg(victim).arg(m_botHuman ? 30 : 20));
    botConfirmNext(frame);
    return true;
  }
  if (firstZero && !m_botRefillAt && frame - firstZero >= (m_botHuman ? 1500u : FS_BOT_CONFIRM_BACK))
  {
    for (const FsHealth &h : m_botGroup)
      if (m_botZeroAt.contains(FsLearner::healthKey(h)) && !m_botEmptiedOnly[p].contains(h))
        m_botEmptiedOnly[p].append(h);
    emit logMessage(QString("auto setup: %1 of those values ran out but didn't come back in time")
      .arg(m_botZeroAt.size()));
    (void)0;
    botConfirmNext(frame);
    return true;
  }
  return true;
}

void FsGame::botStartVerify(quint32 frame)
{
  emit logMessage("auto setup: learned, now checking it with fresh fights");
  m_botVerifyRun = 0;
  m_botVerifyOk = 0;
  m_botVerifyBad = 0;
  m_botVerifyTries = 0;
  m_botFpsFrames = 0;
  m_botFpsTimer.invalidate();
  m_botFps = 0;
  m_botNext = BotVerify;
  botLoad(BotVerify, frame);
}

/* One check fight. The detection runs as in a real match (the Playing code
 * after this); the bot plays and judges what it reports. */
bool FsGame::botVerifyFrame(QRetroInputJoypad *pads, quint32 frame)
{
  const int winner = m_botVerifyRun % 2 + 1;
  const int loser = 3 - winner;
  const quint32 t = frame - m_botStepStart;

  /* Nothing can fire in the first 15 s of a fight, so wait those out first */
  const quint32 attackFrom = FS_FIGHT_GUARD + 60;
  if (t == attackFrom)
    botWeaken(loser);
  const bool outNow = botOut(loser);
  const int left = m_botType == 1 ? botStocksLeft(loser) : -1;
  const bool attacking = t >= attackFrom && left != 0 &&
                         !(m_botType == 0 && m_botKOFrame) && (m_botDamage || !outNow);

  /* Fast, except 20 s of fighting in the first check, which measures the
   * speed at normal speed (the detection itself counts frames, not time) */
  const bool measure = m_botVerifyRun == 0 && m_botVerifyTries == 0 &&
                       t >= attackFrom && t < attackFrom + FS_BOT_SPEED_FRAMES;
  m_core->setFastForwarding(!measure && !m_botHuman);
  if (measure)
  {
    if (!m_botFpsTimer.isValid())
      m_botFpsTimer.start();
    else if (m_botFpsTimer.elapsed() > 0)
      m_botFps = ++m_botFpsFrames * 1000.0 / m_botFpsTimer.elapsed();
  }
  botHands(pads, attacking ? winner : 0, loser, frame);

  /* Knockouts (a round, or one stock) */
  if (!outNow)
    m_botAlive = true;
  else if (m_botAlive)
  {
    m_botAlive = false;
    m_botKOFrame = frame;
    if (m_botDetected)
      m_botRefilled = true; /* here: a knockout after the result fired */
    if (m_botType == 1)
      m_botWeakenAt = frame + 180; /* the next stock, once they're back */
  }
  if (m_botWeakenAt && frame >= m_botWeakenAt)
  {
    if (m_botDamage || !outNow)
    {
      botWeaken(loser);
      m_botWeakenAt = 0;
    }
    else
      m_botWeakenAt = frame + 30; /* not back yet */
  }

  enum { Pending, Good, Early, Wrong, Missed, Void } verdict = Pending;
  const bool quiet = m_botKOFrame && frame - m_botKOFrame >= FS_BOT_MATCH_OVER;

  if (m_botDetected)
  {
    if (m_botDetected != winner)
      verdict = Wrong;
    else if (!m_botKOFrame)
      verdict = Early;
    else if (m_botType != 1 || left == 0)
      verdict = Good;
    else if (left > 0)
      verdict = Early; /* stocks were still left */
    else if (m_botRefilled)
      verdict = Early; /* stocks unknown: another knockout came after it */
    else if (frame - m_botDetectedFrame >= FS_BOT_MATCH_OVER)
      verdict = Good;
  }
  else if (quiet && (m_botType != 1 || left <= 0))
    verdict = Missed;
  else if (t >= FS_BOT_VERIFY_MAX)
    verdict = Void;

  if (verdict == Pending)
    return false; /* the Playing code watches as usual */

  static const char *names[] = { "", "right", "too early", "wrong player", "missed", "no knockout, not counted" };
  emit logMessage(QString("auto setup: check fight %1 (Player %2 should win): %3")
    .arg(m_botVerifyRun + 1).arg(winner).arg(names[verdict]));

  if (verdict == Void)
  {
    if (++m_botVerifyTries >= FS_BOT_TRIES)
    {
      botFail("the check fights never got to a knockout", frame);
      return true;
    }
  }
  else
  {
    m_botVerifyTries = 0;
    if (verdict == Good)
      m_botVerifyOk++;
    else
      m_botVerifyBad++;
    m_botVerifyRun++;
  }

  if (m_botVerifyBad > 0)
  {
    /* Learn again from more knockouts; the second time it fails, give up */
    if (++m_botVerifyFails >= 2)
    {
      botFail("the result detection failed its check twice", frame);
      return true;
    }
    emit logMessage("auto setup: the check failed, learning again with more knockouts");
    {
      std::lock_guard<std::mutex> lock(m_profileLock);
      m_profile.hasRules = false;
      for (int r = 0; r < 2; r++)
      {
        m_profile.rules[r].clear();
        m_profile.counters[r].clear();
        m_profile.zeros[r].clear();
        m_profile.health[r].clear();
      }
    }
    m_learner.reset(); /* keeps the health found at the start */
    m_botRun = 0;
    m_botTries = 0;
    m_core->setFastForwarding(!m_botHuman);
    enterPhase(Learning, frame);
    m_guideStep = -1;
    botLoad(m_botType >= 0 ? BotFight : BotPrime, frame);
    return true;
  }

  if (m_botVerifyRun >= FS_BOT_VERIFY_RUNS)
  {
    botFinish(frame);
    return true;
  }
  enterPhase(Done, frame); /* nothing fires while the fight is reloaded */
  botLoad(BotVerify, frame);
  return true;
}
