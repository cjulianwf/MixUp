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
#include <QRandomGenerator>
#include <QSettings>
#include <QRetroAudio.h>

#define FS_BOT_SETTLE 20          // idle frames after the fight is reloaded
#define FS_BOT_IDLE 180           // hands-off frames at the start (timers, animations)
#define FS_BOT_HIT_FRAMES 240     // one health step: 4 s of attacking
#define FS_BOT_APPROACH 120       // frames spent walking toward the other player first
#define FS_BOT_NO_DAMAGE 180      // no damage for 3 s: try the other direction
#define FS_BOT_HIT_STEPS 6        // three each way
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
  m_botTries = 0;
  m_botType = -1;
  m_botVerifyFails = 0;
  m_botStepRequested = false;
  m_fightState.clear();
  m_botHp[0].clear();
  m_botHp[1].clear();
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

  switch (m_bot)
  {
  case BotWaitFight:
    text = "AUTO SETUP - Pick any two characters and start a 2-player fight.  The moment "
           "the fight begins, press F9 and put both controllers down.  Mix-Up then plays "
           "the fights by itself and tells you when it's done (about 5 to 10 minutes).";
    break;
  case BotIdle:
  case BotHit:
    text = QString("AUTO SETUP - Finding each player's health (%1 of %2).  Hands off the "
                   "controllers, Mix-Up is playing.").arg(qMin(m_botHitStep + 1, FS_BOT_HIT_STEPS))
             .arg(FS_BOT_HIT_STEPS);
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
    const bool towardRight = (port == 0) != m_botFlip;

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

void FsGame::botRelease(QRetroInputJoypad *pads)
{
  for (int port = 0; port < 2; port++)
    pads[port].setOverride(false);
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
  return sum;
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
  m_botStateResult = m_core->unserialize(m_fightState.constData(),
                                         static_cast<size_t>(m_fightState.size())) ? 1 : -1;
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
  m_botSteerFrame = 0;
  m_botSteerHp = 0;

  switch (next)
  {
  case BotIdle:
    m_learner.guideCalm(captureSnapshot());
    break;
  case BotHit:
    m_learnerBefore = m_learner;
    m_learner.guideBase(captureSnapshot());
    break;
  case BotPrime:
    m_botPrimeHp = botHealth(m_botRun % 2 + 1);
    m_botPrimed = false;
    break;
  case BotFight:
    m_noSampleUntil = frame + 120;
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
  if (QRetroAudio *audio = m_core->audio())
    audio->setMute(false);
  m_bot = BotOff;

  const double fps = m_botFps;
  {
    std::lock_guard<std::mutex> lock(m_profileLock);
    m_profile.botFps = static_cast<int>(fps + 0.5);
    if (m_rom.core == "dolphin" && fps > 0 && fps < FS_BOT_SLOW_FPS && !m_profile.dualCore)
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
    if (m_labelRequested.exchange(0))
      emit logMessage("auto setup: F5 / F6 ignored, start a fight and press F9 first");
    if (!m_botStepRequested.exchange(false))
      return true;
    m_bot = BotSaving;
    m_botStateResult = 0;
    if (QRetroAudio *audio = m_core->audio())
      audio->setMute(true);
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
      m_core->setFastForwarding(true);
      botLoad(BotIdle, frame);
    }
    return true;
  }

  case BotLoading:
  {
    botPads(pads, 0, frame);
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
      botStart(BotHit, frame); /* straight on: nobody has been hit yet */
    return true;

  case BotHit:
  {
    /* Whoever has been hit fewer times is the one standing still */
    const int victim = m_botHits[1] <= m_botHits[0] ? 2 : 1;
    const int attacker = 3 - victim;

    botPads(pads, attacker, frame);
    if (frame - m_botStepStart < FS_BOT_HIT_FRAMES)
      return true;

    m_learner.guideHit(captureSnapshot(), victim);
    if (m_learner.healthCount(victim) <= 0)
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
      m_botHitStep = m_botHits[0] + m_botHits[1];
      emit logMessage(QString("auto setup: health step %1 done, P1 %2 values, P2 %3")
        .arg(m_botHitStep).arg(m_learner.healthCount(1)).arg(m_learner.healthCount(2)));
    }
    if (m_botHits[0] < FS_BOT_HIT_STEPS / 2 || m_botHits[1] < FS_BOT_HIT_STEPS / 2)
    {
      botLoad(BotHit, frame);
      return true;
    }
    m_botTries = 0;
    m_botHp[0] = m_learner.health(1);
    m_botHp[1] = m_learner.health(2);
    if (m_botHp[0].isEmpty() || m_botHp[1].isEmpty())
    {
      botFail("no health values were found", frame);
      return true;
    }
    emit logMessage(QString("auto setup: health found, %1 values for P1 and %2 for P2")
      .arg(m_botHp[0].size()).arg(m_botHp[1].size()));
    botLoad(BotPrime, frame);
    return true;
  }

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
    botPads(pads, loser, frame);
    botSteer(winner, frame);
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

    botPads(pads, winner, frame);
    botSteer(loser, frame);
    watchFlips(frame);
    watchHealth(frame);
    if (frame >= m_noSampleUntil && frame % FS_NEGATIVE_EVERY == 0)
      takeNegative(frame);

    const bool out = botOut(loser);
    if (!out)
      m_botAlive = true;
    else if (m_botAlive)
    {
      m_botKOFrame = frame;
      m_botWinnerHpAtKO = botHealth(winner);
      m_botSnapTaken = false;
      m_bot = BotAfterKO;
      m_noSampleUntil = 0xFFFFFFFFu;
      emit logMessage(QString("auto setup: knockout, Player %1 won (%2 s into the fight)")
        .arg(winner).arg((frame - m_botStepStart) / 60));
      return true;
    }
    if (frame - m_botStepStart >= FS_BOT_FIGHT_MAX)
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

    if (m_botType == 0)
      label = true;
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
  const bool attacking = t >= attackFrom && !(m_botKOFrame && botOut(loser));

  /* Fast, except 20 s of fighting in the first check, which measures the
   * speed at normal speed (the detection itself counts frames, not time) */
  const bool measure = m_botVerifyRun == 0 && m_botVerifyTries == 0 &&
                       t >= attackFrom && t < attackFrom + FS_BOT_SPEED_FRAMES;
  m_core->setFastForwarding(!measure);
  if (measure)
  {
    if (!m_botFpsTimer.isValid())
      m_botFpsTimer.start();
    else if (m_botFpsTimer.elapsed() > 0)
      m_botFps = ++m_botFpsFrames * 1000.0 / m_botFpsTimer.elapsed();
  }
  botPads(pads, attacking ? winner : 0, frame);
  if (attacking)
    botSteer(loser, frame);

  const bool out = botOut(loser);
  if (!out)
  {
    if (m_botKOFrame)
      m_botRefilled = true;
    m_botAlive = true;
  }
  else if (m_botAlive && (!m_botKOFrame || m_botRefilled))
  {
    m_botKOFrame = frame; /* the latest knockout */
    m_botRefilled = false;
  }
  enum { Pending, Good, Early, Wrong, Missed, Void } verdict = Pending;

  if (m_botDetected)
  {
    if (m_botDetected != winner)
      verdict = Wrong;
    else if (!m_botKOFrame)
      verdict = Early;
    else if (frame - m_botDetectedFrame >= FS_BOT_MATCH_OVER || m_botType != 1)
      /* Stock games: right only if the loser doesn't come back after it */
      verdict = (m_botType == 1 && m_botRefilled) ? Early : Good;
  }
  else if (m_botKOFrame && !m_botRefilled && frame - m_botKOFrame >= FS_BOT_MATCH_OVER)
    verdict = Missed;
  else if (m_botKOFrame && m_botRefilled && m_botType == 0 && frame - m_botKOFrame >= FS_BOT_MATCH_OVER)
    verdict = Missed; /* a round ended and nothing fired */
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
    m_core->setFastForwarding(true);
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
