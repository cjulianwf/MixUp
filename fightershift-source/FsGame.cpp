#include "FsGame.h"

#include <QDir>
#include <QFileInfo>
#include <QRetroAudio.h>
#include <QRetroOptions.h>
#include <QWidget>
#include <QtGlobal>

#define FS_NEGATIVE_EVERY 180        // frames between "normal gameplay" samples (3 s)
#define FS_NEGATIVE_HOLD 720         // a sample is held 12 s in case a round ends
#define FS_AFTER_LABEL_QUIET 900     // 15 s with no samples after a round-end label
#define FS_FIGHT_GUARD 1800          // ignore results for 30 s after character select
#define FS_STREAK_FRAMES 10          // a result must hold this many frames in a row
#define FS_ARM_FRAMES 60             // the result must read "off" this long before it may fire
#define FS_PLAY_SAMPLE_EVERY 120     // frames between "still fighting" samples
#define FS_RULE_MAX 48               // learning is done when each rule is this small
#define FS_WINS_MIN 3                // at least this many wins of each player
#define FS_WINS_GIVEUP 10            // after this many each, fall back to scoring by hand
#define FS_MAX_SNAPSHOT_BYTES (48u * 1024u * 1024u)
#define FS_STICK_TO_DPAD 16000

FsGame::FsGame(const FsRom &rom, const QString &corePath, QObject *parent)
  : QObject(parent)
  , m_rom(rom)
  , m_corePath(corePath)
{
  m_core = new QRetro();

  /* Every game starts fresh: no memory cards or battery saves carried over */
  m_core->setSavingEnabled(false);
  m_core->options()->setConfigAccess(QRetroOptions::NoRead);

  if (m_rom.core == "dolphin")
  {
    m_core->setEnvironmentCallbackSupported(RETRO_ENVIRONMENT_GET_SENSOR_INTERFACE, false);

    /* Dolphin's Vulkan renderer is buggy under QRetro (derailleur forces OpenGL
     * for the same reason): the picture only fills a corner of the window. */
    m_core->setPreferredRenderer(RETRO_HW_CONTEXT_OPENGL);
  }

  m_profile.load(m_rom.profilePath);

  /* Runs on the core's timing thread */
  connect(m_core, &QRetro::frameBegin, this, [this]() { onFrame(); }, Qt::DirectConnection);
  connect(this, &FsGame::profileChanged, this, &FsGame::saveProfile, Qt::QueuedConnection);
}

FsGame::~FsGame()
{
  if (m_core && !m_container)
    delete m_core;
}

QWidget *FsGame::createWidget(QWidget *parent)
{
  if (!m_container && m_core)
  {
    m_container = QWidget::createWindowContainer(m_core, parent);
    m_container->setFocusPolicy(Qt::StrongFocus);
  }
  return m_container;
}

bool FsGame::needsSetup() const
{
  return !m_profile.complete();
}

void FsGame::saveProfile()
{
  std::lock_guard<std::mutex> lock(m_profileLock);

  QFileInfo(m_rom.profilePath).dir().mkpath(".");
  if (!m_profile.save(m_rom.profilePath))
    emit logMessage("Could not save " + m_rom.profilePath);
}

bool FsGame::boot(QString *error)
{
  auto fail = [&](const QString &msg) {
    if (error)
      *error = msg;
    emit logMessage(msg);
    return false;
  };

  if (!m_core)
    return fail("No core for " + m_rom.name);
  if (m_booted)
    shutdown();

  /* Reset everything the timing thread uses before it starts running */
  m_frame = 0;
  m_playStart = 0;
  m_noSampleUntil = 0;
  m_recorded.clear();
  m_replayIndex = 0;
  m_pending.clear();
  m_learner.reset();
  m_streak[0] = m_streak[1] = 0;
  m_armed = false;
  m_lowFrames = 0;
  m_playSamples.clear();
  for (int i = 0; i < 4; i++)
  {
    m_last[i] = FsMacroEvent();
    m_target[i] = FsMacroEvent();
  }
  m_macroDoneRequested = false;
  m_labelRequested = 0;
  m_pruneRequested = false;
  m_undoRequested = false;
  m_hasBefore = false;
  m_stage = FsStagePlay;

  if (!m_core->loadCore(m_corePath.toUtf8().constData()))
    return fail("Could not load the emulator core: " + m_corePath);

  if (m_rom.core == "dolphin")
  {
    /* One CPU thread keeps emulation frame-exact, so recorded button
     * presses replay identically every boot. */
    m_core->options()->setOptionValue("dolphin_main_cpu_thread", "disabled");
    m_core->options()->setOptionValue("dolphin_fastmem", "disabled");
    m_core->options()->setOptionValue("dolphin_osd_enabled", "disabled");
    /* Native resolution keeps the fast-forwarded menu replay quick. Change "1" to "2"
     * for a sharper picture (the replay gets slower). */
    m_core->options()->setOptionValue("dolphin_efb_scale", "1");
  }

  if (!m_core->loadContent(m_rom.path.toUtf8().constData()))
  {
    m_core->unloadCore();
    return fail("Could not load the game: " + m_rom.path);
  }

  m_booted = true;
  m_phase = m_profile.hasMacro ? ReplayMacro : Recording;
  m_core->startCore();
  return true;
}

void FsGame::shutdown()
{
  if (!m_core || !m_booted)
    return;

  m_phase = Idle;
  m_core->unloadCore();
  m_booted = false;
  m_stage = FsStagePlay;
}

void FsGame::requestMacroDone()
{
  m_macroDoneRequested = true;
}

void FsGame::requestLabel(int player)
{
  if (player == 1 || player == 2)
    m_labelRequested = player;
}

void FsGame::requestUndo()
{
  m_undoRequested = true;
}

void FsGame::requestPrune()
{
  m_pruneRequested = true;
}

void FsGame::setStage(int stage, const QString &text)
{
  m_stage = stage;
  emit stageChanged(stage, text);
}

/* ---------------------------------------------------------------- input */

void FsGame::recordInput(QRetroInputJoypad *pads, quint32 frame)
{
  if (frame == 0)
    return;

  /* What the core read during the previous frame */
  for (unsigned port = 0; port < 4; port++)
  {
    FsMacroEvent now;

    now.port = static_cast<quint8>(port);
    now.mask = static_cast<quint16>(pads[port].bitmask());
    now.lx = pads[port].analogStick(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
    now.ly = pads[port].analogStick(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);

    if (now.mask != m_last[port].mask || now.lx != m_last[port].lx || now.ly != m_last[port].ly)
    {
      now.frame = frame - 1;
      m_recorded.append(now);
      m_last[port] = now;
    }
  }
}

void FsGame::replayInput(QRetroInputJoypad *pads, quint32 frame)
{
  while (m_replayIndex < static_cast<size_t>(m_profile.macro.size()) &&
         m_profile.macro[static_cast<int>(m_replayIndex)].frame <= frame)
  {
    const FsMacroEvent &e = m_profile.macro[static_cast<int>(m_replayIndex)];

    if (e.port < 4)
      m_target[e.port] = e;
    m_replayIndex++;
  }

  for (unsigned port = 0; port < 4; port++)
  {
    uint16_t mask = m_target[port].mask;

    /* Menus often read the stick; mirror it onto the D-pad as well */
    if (m_target[port].ly < -FS_STICK_TO_DPAD)
      mask |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
    if (m_target[port].ly > FS_STICK_TO_DPAD)
      mask |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
    if (m_target[port].lx < -FS_STICK_TO_DPAD)
      mask |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
    if (m_target[port].lx > FS_STICK_TO_DPAD)
      mask |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;

    for (unsigned id = 0; id <= RETRO_DEVICE_ID_JOYPAD_R3; id++)
      pads[port].setForcedButton(id, (mask >> id) & 1);
  }
}

void FsGame::releaseInput(QRetroInputJoypad *pads)
{
  for (unsigned port = 0; port < 4; port++)
    for (unsigned id = 0; id <= RETRO_DEVICE_ID_JOYPAD_R3; id++)
      pads[port].setForcedButton(id, false);
}

/* --------------------------------------------------------------- memory */

FsSnapshot FsGame::captureSnapshot()
{
  FsSnapshot snapshot;
  const retro_memory_map *map = m_core->memory().memoryMaps();
  QVector<const char *> seen;
  size_t total = 0;

  if (!map || !map->descriptors)
    return snapshot;

  for (unsigned i = 0; i < map->num_descriptors; i++)
  {
    const retro_memory_descriptor &d = map->descriptors[i];

    if (!d.ptr || d.len <= d.offset)
      continue;

    const char *data = static_cast<const char *>(d.ptr) + d.offset;
    const size_t size = d.len - d.offset;

    /* Mirrors of the same memory only need to be stored once */
    if (seen.contains(data) || total + size > FS_MAX_SNAPSHOT_BYTES)
      continue;
    seen.append(data);
    total += size;

    FsRegion region;
    region.start = static_cast<quint32>(d.start);
    region.data = QByteArray(data, static_cast<int>(size));
    snapshot.append(region);
  }
  return snapshot;
}

void FsGame::takeNegative(quint32 frame)
{
  /* Commit samples old enough to be certainly "normal gameplay" */
  while (!m_pending.isEmpty() && frame - m_pending.first().frame >= FS_NEGATIVE_HOLD)
  {
    m_learner.add(m_pending.first().snapshot, FsLearner::Negative);
    m_pending.removeFirst();
  }
  m_pending.append({ frame, captureSnapshot() });
}

void FsGame::takeLabeled(int player, quint32 frame)
{
  /* Anything sampled in the last few seconds may already be the round ending */
  m_pending.clear();
  m_learner.add(captureSnapshot(), player == 1 ? FsLearner::P1Win : FsLearner::P2Win);
  m_noSampleUntil = frame + FS_AFTER_LABEL_QUIET;
  learnStatus();
}

void FsGame::learnStatus()
{
  const int w1 = m_learner.samples(FsLearner::P1Win);
  const int w2 = m_learner.samples(FsLearner::P2Win);
  const int c1 = m_learner.candidateCount(1);
  const int c2 = m_learner.candidateCount(2);
  QString next;

  if (w1 < FS_WINS_MIN && w1 <= w2)
    next = "Play another round and let PLAYER 1 win it.";
  else if (w2 < FS_WINS_MIN)
    next = "Play another round and let PLAYER 2 win it.";
  else
    next = "Play another round (either player can win). The program is still narrowing it down.";

  emit logMessage(QString("learn: P1 wins=%1 (%2 candidates), P2 wins=%3 (%4 candidates)")
    .arg(w1).arg(c1).arg(w2).arg(c2));

  setStage(FsStageLearn,
    QString("SETUP 2 of 2 - Learning who wins.  Recorded so far: Player 1 wins %1, Player 2 wins %2 "
            "(needs at least %3 of each).\n%4  As soon as the round is over and the result shows, "
            "press the matching button (F5 = Player 1 won, F6 = Player 2 won).  "
            "Pressed the wrong one? Press F7 to undo it.")
      .arg(w1).arg(w2).arg(FS_WINS_MIN).arg(next));
}

void FsGame::enterPhase(Phase phase, quint32 frame)
{
  m_phase = phase;
  if (phase == Playing)
  {
    m_playStart = frame;
    m_armed = false;
    m_lowFrames = 0;
    m_streak[0] = m_streak[1] = 0;
    m_playSamples.clear();

    if (m_profile.manualScoring)
      setStage(FsStageManual,
        QString("This game's round result can't be detected automatically.  When the round is "
                "over, press F5 if Player 1 won or F6 if Player 2 won and the program will "
                "switch games."));
  }
}

void FsGame::finishLearning(bool manual, quint32 frame)
{
  {
    std::lock_guard<std::mutex> lock(m_profileLock);

    m_profile.manualScoring = manual;
    m_profile.rules[0] = manual ? QVector<FsCandidate>() : m_learner.rule(1, FS_RULE_MAX);
    m_profile.rules[1] = manual ? QVector<FsCandidate>() : m_learner.rule(2, FS_RULE_MAX);
    m_profile.hasRules = true;
  }
  emit profileChanged();
  emit logMessage(manual ? "result not detectable: manual scoring" : "rules learned");
  enterPhase(Done, frame);
  setStage(FsStagePlay, QString());
  emit setupFinished();
}

/* The learned memory values that are true right now */
QVector<FsCandidate> FsGame::trueNow(int rule)
{
  QVector<FsCandidate> now;

  for (const FsCandidate &c : m_profile.rules[rule])
  {
    quint8 v = 0;

    if (m_core->memory().readValue<quint8>(&v, c.addr) && v == c.value)
      now.append(c);
  }
  return now;
}

/* Forgets values that were seen "true" at a moment no round could have ended */
void FsGame::dropCandidates(const QVector<FsCandidate> &drop)
{
  std::lock_guard<std::mutex> lock(m_profileLock);
  bool changed = false;

  for (int r = 0; r < 2; r++)
  {
    QVector<FsCandidate> kept;

    for (const FsCandidate &c : m_profile.rules[r])
    {
      bool bad = false;

      for (const FsCandidate &d : drop)
        if (d.addr == c.addr && d.value == c.value)
        {
          bad = true;
          break;
        }
      if (!bad)
        kept.append(c);
    }
    /* Never prune a rule down to nothing */
    if (!kept.isEmpty() && kept.size() != m_profile.rules[r].size())
    {
      m_profile.rules[r] = kept;
      changed = true;
    }
  }
  if (changed)
    emit profileChanged();
}

void FsGame::pruneTrueNow()
{
  QVector<FsCandidate> drop = trueNow(0);

  drop += trueNow(1);
  if (!drop.isEmpty())
    dropCandidates(drop);
}

/* ---------------------------------------------------------------- frame */

/* Timing thread, start of every emulated frame */
void FsGame::onFrame()
{
  int phase = m_phase.load();

  if (phase == Idle || !m_core)
    return;

  const quint32 frame = m_frame++;
  QRetroInputJoypad *pads = m_core->input()->joypads();

  /* First frame: tell the player what to do, or start the replay */
  if (frame == 0)
  {
    if (phase == Recording)
    {
      setStage(FsStageRecord,
        QString("SETUP 1 of 2 - First time with %1.  Play it by hand: get through the "
                "menus to the CHARACTER SELECT screen of a 2-player Versus match.  "
                "Then press F9 (or click the button).  The program will remember these "
                "steps and repeat them automatically from now on.").arg(m_rom.name));
      emit playable();
    }
    else if (phase == ReplayMacro)
    {
      QRetroAudio *audio = m_core->audio();
      if (audio)
        audio->setMute(true);
    }
  }

  /* The core changes its screen size while booting; ask the window to refit */
  if ((frame == 30 || frame == 150) && (phase == Recording || phase == Learning))
    emit playable();

  switch (phase)
  {
  case Recording:
  {
    recordInput(pads, frame);

    if (m_macroDoneRequested.exchange(false))
    {
      {
        std::lock_guard<std::mutex> lock(m_profileLock);
        m_profile.macro = m_recorded;
        m_profile.macroEnd = frame;
        m_profile.hasMacro = true;
      }
      emit profileChanged();
      emit logMessage(QString("macro saved: %1 events, ends at frame %2")
        .arg(m_recorded.size()).arg(frame));

      if (m_profile.hasRules)
        enterPhase(Playing, frame);
      else
      {
        enterPhase(Learning, frame);
        m_noSampleUntil = frame + 120;
        learnStatus();
      }
      return;
    }
    break;
  }

  case ReplayMacro:
  {
    m_core->setFastForwarding(true);
    replayInput(pads, frame);

    if (frame % 30 == 0 && m_profile.macroEnd > 0)
      emit replayProgress(static_cast<int>(100.0 * frame / m_profile.macroEnd));

    if (frame >= m_profile.macroEnd)
    {
      releaseInput(pads);
      m_core->setFastForwarding(false);
      if (QRetroAudio *audio = m_core->audio())
        audio->setMute(false);

      if (m_profile.hasRules)
        enterPhase(Playing, frame);
      else
      {
        enterPhase(Learning, frame);
        m_noSampleUntil = frame + 120;
        learnStatus();
      }
      emit playable();
      return;
    }
    break;
  }

  case Learning:
  {
    if (m_undoRequested.exchange(false) && m_hasBefore)
    {
      /* "I pressed the wrong one": go back to before the last answer */
      m_learner = m_learnerBefore;
      m_hasBefore = false;
      m_pending.clear();
      m_noSampleUntil = frame + 120;
      emit logMessage("learn: last answer undone");
      learnStatus();
      return;
    }

    const int label = m_labelRequested.exchange(0);

    if (label)
    {
      m_learnerBefore = m_learner;
      m_hasBefore = true;
      takeLabeled(label, frame);

      const int w1 = m_learner.samples(FsLearner::P1Win);
      const int w2 = m_learner.samples(FsLearner::P2Win);
      const int c1 = m_learner.candidateCount(1);
      const int c2 = m_learner.candidateCount(2);

      /* The results contradict each other: almost always a button pressed for the
       * wrong player. Start the winner learning over rather than learn nonsense. */
      if (c1 == 0 || c2 == 0)
      {
        m_learner.reset();
        m_pending.clear();
        m_noSampleUntil = frame + 120;
        emit logMessage("learn: results disagreed, starting over");
        setStage(FsStageLearn,
          QString("SETUP 2 of 2 - The rounds you reported didn't agree with each other (was a "
                  "button pressed for the wrong player?).  Starting the winner learning over.\n"
                  "Play another round and press F5 if Player 1 won or F6 if Player 2 won, the "
                  "moment the result shows."));
        return;
      }

      const bool narrowEnough = c1 >= 0 && c2 >= 0 && c1 <= FS_RULE_MAX && c2 <= FS_RULE_MAX;

      if (m_learner.complete(FS_WINS_MIN) && narrowEnough)
      {
        finishLearning(false, frame);
        return;
      }
      if (w1 >= FS_WINS_GIVEUP && w2 >= FS_WINS_GIVEUP)
      {
        finishLearning(true, frame);
        return;
      }
      learnStatus();
      return;
    }
    break;
  }

  case Playing:
  {
    if (m_profile.manualScoring)
      return; /* the player scores each round with F5 / F6 */

    if (m_pruneRequested.exchange(false))
    {
      /* "That switched too early": forget the values that were true just now */
      std::lock_guard<std::mutex> lock(m_profileLock);

      for (int r = 0; r < 2; r++)
      {
        QVector<FsCandidate> kept;

        for (const FsCandidate &c : m_profile.rules[r])
        {
          quint8 v = 0;
          if (!(m_core->memory().readValue<quint8>(&v, c.addr) && v == c.value))
            kept.append(c);
        }
        if (!kept.isEmpty())
          m_profile.rules[r] = kept;
      }
      m_streak[0] = m_streak[1] = 0;
      m_armed = false;
      m_lowFrames = 0;
      m_playSamples.clear();
      m_playStart = frame; /* restart the grace period */
      emit profileChanged();
      return;
    }

    /* Character select and loading are certainly not a round ending: any learned
     * value that reads "true" there was a coincidence, so drop it. */
    if (frame - m_playStart < FS_FIGHT_GUARD)
    {
      if (frame % 30 == 0)
        pruneTrueNow();
      return;
    }

    /* How many of each player's learned values are true right now. Most of a rule
     * is true at a real round end; almost none of it is at any other time. */
    int hits[2] = { 0, 0 };
    bool active[2] = { false, false };

    for (int r = 0; r < 2; r++)
    {
      const int n = m_profile.rules[r].size();
      const int needed = (n <= 1) ? 1 : qMax(2, (n + 4) / 5); /* 20%, at least 2 */

      hits[r] = trueNow(r).size();
      active[r] = n > 0 && hits[r] >= needed;
    }

    /* Keep a few "still fighting" samples; if a result fires later, anything that was
     * true that long before it was a coincidence and is dropped. */
    if (!active[0] && !active[1] && frame % FS_PLAY_SAMPLE_EVERY == 0)
    {
      TrueSample sample;

      sample.frame = frame;
      sample.trues = trueNow(0) + trueNow(1);
      m_playSamples.append(sample);
      while (m_playSamples.size() > 40)
        m_playSamples.removeFirst();
    }

    /* Only start watching once the result has read "off" for a while, so a value left
     * over from loading cannot fire straight away. */
    if (!m_armed)
    {
      m_lowFrames = (!active[0] && !active[1]) ? m_lowFrames + 1 : 0;
      if (m_lowFrames >= FS_ARM_FRAMES)
        m_armed = true;
      return;
    }

    for (int r = 0; r < 2; r++)
      m_streak[r] = active[r] ? m_streak[r] + 1 : 0;

    if (m_streak[0] >= FS_STREAK_FRAMES || m_streak[1] >= FS_STREAK_FRAMES)
    {
      const int winner = (m_streak[0] >= m_streak[1]) ? 1 : 2;
      QVector<FsCandidate> drop;

      for (const TrueSample &sample : m_playSamples)
        if (frame - sample.frame >= FS_NEGATIVE_HOLD)
          drop += sample.trues;
      if (!drop.isEmpty())
        dropCandidates(drop);

      enterPhase(Done, frame);
      emit winnerDetected(winner);
    }
    return;
  }

  case Done:
    /* "Switched too early": go back to watching */
    if (m_pruneRequested.load())
      m_phase = Playing;
    return;

  default:
    return;
  }

  /* "Normal gameplay" samples while recording or learning */
  if ((m_phase == Recording || m_phase == Learning) && frame >= 90 && frame >= m_noSampleUntil &&
      frame % FS_NEGATIVE_EVERY == 0)
    takeNegative(frame);
}
