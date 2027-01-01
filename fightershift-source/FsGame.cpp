#include "FsGame.h"
#include "FsThreadLoad.h"

#include "FsCatalog.h"
#include "FsLibrary.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <cstring>
#include <thread>
#include <QStringList>
#include <QSettings>
#include <QRandomGenerator>
#include <QSet>

#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <QCryptographicHash>
#include <QRetroAudio.h>
#include <QRetroOptions.h>
#include <QWidget>
#include <QtGlobal>

#define FS_FLIP_WATCH_MAX 20000      // values per rule checked every other frame while learning
#define FS_NEGATIVE_HOLD 720         // a sample is held 12 s in case a round ends
#define FS_AFTER_LABEL_QUIET 900     // 15 s with no samples after a round-end label
#define FS_TEACH_MISSES 2           // F5 / F6 presses in a row with the rule unlit before relearning
#define FS_FIGHT_MOMENT_AGE 300     // a fight moment for counters is at least 5 s before the result
#define FS_COUNTER_MAX 24           // most round-win counters / health values a usable rule may have
#define FS_STREAK_FRAMES 10          // a result must hold this many frames in a row
#define FS_ARM_FRAMES 60             // the result must read "off" this long before it may fire
#define FS_PLAY_SAMPLE_EVERY 120     // frames between "still fighting" samples
#define FS_RULE_MAX 48               // learning is done when each rule is this small; such a rule needs 20% lit
#define FS_RULE_BIG 6000             // ...or, after FS_WINS_BIG wins each, this small
#define FS_RULE_STORE 1500           // at most this many values are kept per rule
#define FS_WINS_MIN 3                // at least this many wins of each player
#define FS_WINS_BIG 6                // wins each before a larger rule is accepted
#define FS_WINS_GIVEUP 12            // after this many each, fall back to scoring by hand
#define FS_MAX_SNAPSHOT_BYTES (48u * 1024u * 1024u)
#define FS_STICK_TO_DPAD 16000
#define FS_FLYCAST_BOOT_FRAMES 32    // derailleur SonicShuffle::bootFrames(): Flycast loads its state after this many frames
#define FS_DOLPHIN_BOOT_FRAMES 120   // derailleur: Dolphin runs this many frames before a state is loaded
#define FS_SWANSTATION_BOOT_FRAMES 32 // PS1: SwanStation's system is running once retro_load_game returns
#define FS_LRPS2_BOOT_FRAMES 120     // PS2: LRPS2 opens its GS on the first frames; the state loads after
#define FS_WARMUP_MIN 30             // idle frames after a state load (so the RNG differs)
#define FS_WARMUP_RANGE 150

/* The built-in game file of a title. One that is on two consoles has a file
 * for each: "<key>_<core>.json" is used first, then "<key>.json". */
static QString fs_game_file(const QString &key, const QString &core)
{
  const QString own = ":/mixup/games/" + key + "_" + core + ".json";
  return QFile::exists(own) ? own : ":/mixup/games/" + key + ".json";
}

FsGame::FsGame(const FsRom &rom, const QString &corePath, QObject *parent)
  : QObject(parent)
  , m_rom(rom)
  , m_corePath(corePath)
{
  m_core = new QRetro();

  /* N64 games read their saves (unlocks) from save/<ROM name>.sav, which the
   * saves folder fills in. The other cores keep their own memory cards. */
  /* PlayStation games keep theirs on SwanStation's "Libretro" memory card,
   * which QRetro saves the same way (save/<game name>.srm). PS2 games use
   * LRPS2's shared memory cards (system/pcsx2/memcards). */
  m_core->setSavingEnabled(m_rom.core == "mupen64plus" || m_rom.core == "swanstation");
  m_core->options()->setConfigAccess(QRetroOptions::NoRead);
  /* These two were opened, closed and freed many times in a row with their
   * Windows files. Flycast, SwanStation and the N64 core weren't tested yet, so they stay
   * in memory until Mix-Up closes, as before. */
  m_core->setFreeLibraryOnUnload(m_rom.core == "pcsx2" || m_rom.core == "dolphin");

  if (m_rom.core == "dolphin")
  {
    m_core->setEnvironmentCallbackSupported(RETRO_ENVIRONMENT_GET_SENSOR_INTERFACE, false);

    /* Dolphin's Vulkan renderer is buggy under QRetro (derailleur forces OpenGL
     * for the same reason): the picture only fills a corner of the window. */
    m_core->setPreferredRenderer(RETRO_HW_CONTEXT_OPENGL);
  }
  /* PS2 (LRPS2): OpenGL too. LRPS2's own order on Windows is D3D12, D3D11,
   * then OpenGL; QRetro only has OpenGL and Vulkan, and its Vulkan path is
   * the one that only filled a corner of the window for Dolphin. LRPS2 asks
   * for the frontend's preferred context first (libretro_select_hw_render),
   * and its "OpenGL" renderer option is set in boot(). */
  if (m_rom.core == "pcsx2")
    m_core->setPreferredRenderer(RETRO_HW_CONTEXT_OPENGL_CORE);

  m_profile.load(m_rom.profilePath);

  /* Who-wins rules that older learners got wrong for these games (they threw
   * away values a game keeps until the next result, finished too early, or
   * kept values that also turn on mid-fight, like a lost stock): learn them
   * again, once. The recorded menu steps are kept. */
  /* Learner 10 (9 let the low byte of a health number pass as health; 8 checked counters against too few moments of each fight; 7 finished before them; 6 needed a sample kept from the same fight, which quick rounds lacked) also finds round-win counters and health / stocks reaching 0,
   * which is what these two games need */
  const QString relearnKey = fs_match_key(m_rom.name);
  if (m_profile.hasRules && !m_profile.manualScoring && m_profile.learner < 15 &&
      (relearnKey == QLatin1String("digimonrumblearena2") ||
       relearnKey == QLatin1String("narutoclashofninja2")))
  {
    m_profile.hasRules = false;
    m_profile.rules[0].clear();
    m_profile.rules[1].clear();
    m_profile.counters[0].clear();
    m_profile.counters[1].clear();
    m_profile.zeros[0].clear();
    m_profile.zeros[1].clear();
    m_profile.health[0].clear();
    m_profile.health[1].clear();
    m_profile.misses = 0;
    m_profile.learner = 15;
    QFileInfo(m_rom.profilePath).dir().mkpath(".");
    m_profile.save(m_rom.profilePath);
  }

  /* Built-in game files, the way derailleur ships per-game code. A file with
   * fixed addresses (like derailleur's dr_value_t, taken from RetroAchievements'
   * code notes) always wins: who won is read straight from the game's memory,
   * so nothing is learned for it, and rules learned before are not used. */
  {
    FsProfile builtin;
    const QString path = fs_game_file(relearnKey, m_rom.core);

    if (QFile::exists(path) && builtin.load(path) && builtin.fixed.valid() &&
        (builtin.fixed.core.isEmpty() || builtin.fixed.core == m_rom.core))
    {
      m_fixed = builtin.fixed;
      /* Dual core once the menu steps are recorded (they're recorded on one
       * CPU thread, so they replay exactly) */
      if (m_fixed.dualCore && m_profile.hasMacro)
        m_profile.dualCore = true;
      else if (m_fixed.singleCore)
        m_profile.dualCore = false;
      m_profile.hasRules = true;
      m_profile.manualScoring = false;
      m_builtin = true;
      if (!m_profile.hasMacro && builtin.hasMacro)
      {
        m_profile.hasMacro = true;
        m_profile.macro = builtin.macro;
        m_profile.macroEnd = builtin.macroEnd;
      }
      QFileInfo(m_rom.profilePath).dir().mkpath(".");
      m_profile.save(m_rom.profilePath);
    }
  }
  if (!m_profile.hasRules)
  {
    FsProfile builtin;
    const QString path = fs_game_file(relearnKey, m_rom.core);

    if (QFile::exists(path) && builtin.load(path) && builtin.hasRules)
    {
      m_profile.hasRules = true;
      m_profile.manualScoring = builtin.manualScoring;
      for (int r = 0; r < 2; r++)
      {
        m_profile.rules[r] = builtin.rules[r];
        m_profile.counters[r] = builtin.counters[r];
        m_profile.zeros[r] = builtin.zeros[r];
        m_profile.health[r] = builtin.health[r];
      }
      m_profile.misses = 0;
      m_profile.learner = builtin.learner;
      m_profile.dualCore = builtin.dualCore;
      m_builtin = true;
      QFileInfo(m_rom.profilePath).dir().mkpath(".");
      m_profile.save(m_rom.profilePath);
    }
  }

  /* Runs on the core's timing thread */
  connect(m_core, &QRetro::frameBegin, this, [this]() { onFrame(); }, Qt::DirectConnection);
  /* Sound device messages (buffer size, restarts) go in mixup.log too */
  connect(m_core, &QRetro::onCoreLog, this, [this](int level, const QString &msg) {
    /* Sound device messages, and QRetro's frame timing ones: whether frames
     * miss the display's refresh, and what the refresh is */
    m_coreLogCount++;
    if (msg.startsWith("Audio") || msg.startsWith("Display refresh") || msg.startsWith("Slow frame") ||
        msg.startsWith("OpenGL:") || msg.startsWith("Core freed") || msg.startsWith("The core stays in memory") ||
        msg.startsWith("Last 10 s") || msg.startsWith("The core is overrunning") ||
        /* Dolphin's own warnings about its system files and fonts */
        msg.contains("System Directory") ||
        msg.contains("font", Qt::CaseInsensitive) || msg.contains("IPL") ||
        /* Mix-Up's Dolphin core: how busy its graphics thread is */
        msg.contains("GameCube graphics:") ||
        /* ...where each frame's time goes, and its second OpenGL context for
         * building shaders (or why there is none) */
        msg.contains("Frame times:") || msg.contains("Created WGL") || msg.contains("Shared context:") ||
        msg.contains("did not finish its FIFO batch"))
      emit logMessage(msg.trimmed());
    else if (msg.contains("Suppressed popup"))
    {
      /* A game reading memory that isn't there (Dolphin's "invalid read"):
       * counted, so the setup bot can tell a write of its own broke the game.
       * Only the first few go in the log: a broken game makes thousands. */
      if (msg.contains("Invalid read") || msg.contains("Invalid write"))
        m_badReads++;
      if (++m_popupCount <= 5)
        emit logMessage(msg.trimmed());
      else if (!m_popupTimer.isValid() || m_popupTimer.elapsed() > 10000)
      {
        emit logMessage(QString("dolphin: %1 warnings so far (only the first 5 are shown), latest: %2")
          .arg(m_popupCount).arg(msg.trimmed().left(160)));
        m_popupTimer.start();
      }
    }
    /* Everything else Dolphin calls an error, such as why a checkpoint could
     * not be loaded. QRetro lets only the first ones of each start through. */
    else if (level == RETRO_LOG_ERROR && isDolphin())
      emit logMessage("dolphin error: " + msg.trimmed().left(400));
  }, Qt::QueuedConnection);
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

bool FsGame::usesAnalogStick(const QString &key)
{
  /* PS1 games get no such list: Mix-Up gives them the Digital Controller,
   * which has no stick at all. */
  static const char *analogGames[] = { "powerstone", "powerstone2", "soulcalibur",
                                         /* PS2. DBZ Budokai 3 must stay off this list: the stick does
                                          * nothing in its pause and after-fight menus, and its menu code
                                          * at 0x224BB0 (USA disc) moves with the D-pad only. Infinite
                                          * World's (0x2504C0) takes the stick as well */
                                         "dragonballzinfiniteworld",
                                         "godzillasavetheearth", "godzillaunleashed",
                                         "dragonballzbudokaitenkaichi", "dragonballzbudokaitenkaichi2", "superdragonballz",
                                         "grimadventuresofbillymandythe",
                                         "saintseiyathesanctuary", "saintseiyathehades",
                                         "warofthemonsters", "mobilesuitgundamfederationvszeon",
                                         "mobilesuitgundamgundamvszetagundam",
                                         "shonenjumpsonepiecegrandadventure",
                                         "shonenjumpsonepiecegrandbattle" };
  for (const char *g : analogGames)
    if (key == QLatin1String(g))
      return true;
  return false;
}

bool FsGame::turnsWithStick(const QString &key)
{
  /* Virtual-On moves with the D-pad only. In its own code (USA disc, control
   * type A at 0x8C0D7134) the analog stick turns the Virtuaroid left and right
   * and is a special button up and down. So the left stick must press the
   * D-pad without also reaching the game as the analog stick, or walking
   * sideways would turn too and walking forward would press the special. */
  return key == QLatin1String("cybertroopersvirtualonoratoriotangram");
}

bool FsGame::ignoresStick(const QString &key)
{
  return key == QLatin1String("mortalkombatdeadlyalliance");
}

bool FsGame::needsSetup() const
{
  return !m_profile.complete();
}

FsSetupNeed FsGame::setupNeed() const
{
  if (!m_profile.hasMacro)
    return m_profile.hasRules ? FsSetupMenus : FsSetupFull;
  if (!m_profile.hasRules)
    return FsSetupWinner;
  /* boot() asks for F9 again when there is no quick start it can load. N64
   * games replay their menu steps instead, so they don't need one. */
  if (checkpointsEnabled() && !checkpointUsable())
    return FsSetupQuickStart;
  return FsSetupReady;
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
  m_bootCount++;
  m_frame = 0;
  m_playStart = 0;
  m_noSampleUntil = 0;
  m_recorded.clear();
  m_replayIndex = 0;
  m_pending.clear();
  clearFlipWatch();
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
  m_teachRequested = 0;
  m_speedFrame = 0;
  m_hasBefore = false;
  m_stage = FsStagePlay;
  m_bot = BotOff;
  m_fightState.clear();
  if (m_core->input())
    botRelease(m_core->input()->joypads());

  if (!m_core->loadCore(m_corePath.toUtf8().constData()))
    return fail("Could not load the emulator core: " + m_corePath);

  /* A checkpoint that froze the emulator last time (see restoreState) is set
   * aside as <name>.state.froze, so it can't freeze Mix-Up again */
  if (QFile::exists(statePath() + ".loading"))
  {
    QFile::remove(statePath() + ".loading");
    if (QFile::exists(statePath()))
    {
      QFile::remove(statePath() + ".froze");
      QFile::rename(statePath(), statePath() + ".froze");
      QFile::remove(statePath() + ".core");
      emit logMessage("checkpoint froze the emulator the last time it was loaded, so it is set aside "
                      "(renamed to .state.froze)");
    }
  }

  /* Each checkpoint belongs to the core that wrote it (see coreStamp). When
   * the core changes, the checkpoint is kept aside under that core's id
   * (<name>.state.core-<id>) instead of being thrown away, and the one kept
   * for the current core, if any, comes back. So switching between cores
   * doesn't cost any setups. Builds of a core whose save states are the same
   * (compatibleCoreStamps) share their checkpoints. */
  if (checkpointsEnabled())
  {
    const QString current = coreStamp();
    const QStringList compatible = compatibleCoreStamps(current);
    const QString keptForCurrent = statePath() + ".core-" + current.mid(4, 12);
    QFile stamp(statePath() + ".core");
    if (QFile::exists(statePath()) && stamp.open(QIODevice::ReadOnly))
    {
      const QString made = QString::fromUtf8(stamp.readAll()).trimmed();
      stamp.close();
      /* Builds before this one wrote "<file size> <file time>": the same size
       * is taken as the same core (copying a core again changes its time) */
      const bool legacy = !made.startsWith(QLatin1String("md5:"));
      bool otherBuild = false;
      const bool same = checkpointFits(made, &otherBuild);
      if (same && (legacy || otherBuild) && stamp.open(QIODevice::WriteOnly | QIODevice::Truncate))
      {
        stamp.write(current.toUtf8());
        stamp.close();
      }
      if (otherBuild)
        emit logMessage("checkpoint made with another build of this emulator core: kept, the save states are the same");
      if (!same)
      {
        if (legacy)
        {
          QFile::remove(statePath());
          QFile::remove(statePath() + ".core");
          emit logMessage("checkpoint was made with a different emulator core: booting the long way, "
                          "and a new checkpoint is saved at character select");
        }
        else
        {
          const QString keep = statePath() + ".core-" + made.mid(4, 12);
          QFile::remove(keep);
          QFile::remove(keep + ".core");
          QFile::rename(statePath(), keep);
          QFile::rename(statePath() + ".core", keep + ".core");
          emit logMessage("checkpoint belongs to another emulator core: kept aside for when that core is back");
        }
      }
    }
    if (!QFile::exists(statePath()) && QFile::exists(keptForCurrent))
    {
      QFile::rename(keptForCurrent, statePath());
      QFile::remove(statePath() + ".core");
      QFile::rename(keptForCurrent + ".core", statePath() + ".core");
      emit logMessage("checkpoint made earlier with this emulator core is back");
    }
    for (const QString &other : compatible)
    {
      const QString kept = statePath() + ".core-" + other.mid(4, 12);
      if (QFile::exists(statePath()) || !QFile::exists(kept) || !QFile::rename(kept, statePath()))
        continue;
      QFile::remove(kept + ".core");
      QFile::remove(statePath() + ".core");
      QFile newStamp(statePath() + ".core");
      if (newStamp.open(QIODevice::WriteOnly | QIODevice::Truncate))
        newStamp.write(current.toUtf8());
      emit logMessage("checkpoint made with another build of this emulator core is back: the save states are the same");
    }
  }

  if (m_rom.core == "dolphin")
  {
    /* One CPU thread keeps emulation frame-exact, so recorded button
     * presses replay identically every boot. */
    m_core->options()->setOptionValue("dolphin_main_cpu_thread", "disabled");
    /* derailleur keeps fastmem off. Turning it on made no difference to speed
     * in testing and a game hung on its second boot, so it stays off.
     * mixup.ini [dolphin] fastmem=true turns it on. */
    /* A built-in game file can turn it on for its game ("fastmem": true):
     * Def Jam's does. With Mix-Up's fixed Dolphin core it took a fight there
     * from 57.7 to 60.2 fps on average (46.6 on derailleur's core with
     * fastmem off). */
    bool fastmem = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                     .value("dolphin/fastmem", false).toBool();
    {
      QFile gameFile(fs_game_file(fs_match_key(m_rom.name), m_rom.core));
      if (gameFile.open(QIODevice::ReadOnly) &&
          QJsonDocument::fromJson(gameFile.readAll()).object().value("fixed").toObject().value("fastmem").toBool(false))
        fastmem = true;
    }
    m_core->options()->setOptionValue("dolphin_fastmem", fastmem ? "enabled" : "disabled");
    m_core->options()->setOptionValue("dolphin_osd_enabled", "disabled");
    /* Native resolution keeps the fast-forwarded menu replay quick. Change "1" to "2"
     * for a sharper picture (the replay gets slower). */
    m_core->options()->setOptionValue("dolphin_efb_scale", "1");
    /* derailleur's defaults for every GameCube game (DrRetro::applyQuirks):
     * "Skip EFB copy to RAM" on and normal texture cache accuracy. Both are
     * big speed settings, and options persist in the core's config.ini, so set
     * them every boot instead of relying on whatever was saved last. */
    m_core->options()->setOptionValue("dolphin_efb_to_texture", "enabled");
    m_core->options()->setOptionValue("dolphin_texture_cache_accuracy", "128");
    const QString key = fs_match_key(m_rom.name);
    /* Dual core (the CPU on its own thread) for the Clash of Ninja games, which
     * slow down to about 48 fps in fights single-threaded on the player's PC.
     * derailleur keeps it off because save states are less dependable with it:
     * watch for trouble when these games come back from their checkpoint. */
    /* While a game is being set up, dual core stays off: the setup goes back
     * to the start of the fight with a save state again and again, and
     * derailleur keeps dual core off because save states aren't dependable
     * with it (a load can hang). Setup is played at normal speed anyway. */
    const bool settingUp = !m_profile.hasRules &&
      !QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat).value("setup/bot_plays", false).toBool();
    /* Dual core is standalone Dolphin's default and much faster: the CPU and
     * the GPU each get a thread. Mix-Up kept it off so recorded menu presses
     * replay frame-exactly, but a game with a checkpoint starts right at
     * character select and replays nothing, so it can have it.
     * mixup.ini [dolphin] dual_core=false turns this off again. */
    const bool dualCoreForPlay = !settingUp && !m_skipRestore && m_profile.hasMacro &&
      checkpointsEnabled() && QFile::exists(statePath()) &&
      QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat).value("dolphin/dual_core", true).toBool();
    if (m_fixed.singleCore)
      emit logMessage("dolphin: dual core off for this game (set in its built-in file)");
    else if (settingUp && (key == QLatin1String("narutoclashofninja") || key == QLatin1String("narutoclashofninja2") ||
                      m_profile.dualCore))
      emit logMessage("dolphin: dual core off while this game is set up (save states are more dependable)");
    else if ((key == QLatin1String("narutoclashofninja") || key == QLatin1String("narutoclashofninja2") ||
         m_profile.dualCore || dualCoreForPlay))
    {
      m_core->options()->setOptionValue("dolphin_main_cpu_thread", "enabled");
      emit logMessage(m_profile.dualCore || key.startsWith(QLatin1String("narutoclashofninja"))
                        ? "dolphin: dual core on for this game"
                        : "dolphin: dual core on (the game starts from its checkpoint, like standalone Dolphin)");
    }

    /* Wii games: which controller each player holds. Every Wii fighting game
     * in Mix-Up's list also takes the GameCube controller (Brawl, Tatsunoko
     * vs. Capcom, Tenkaichi 2 and 3, Clash of Ninja Revolution 1-3, MK
     * Armageddon, Castlevania Judgment, Guilty Gear, SNK
     * collections...), the closest thing to an Xbox / PlayStation pad, so
     * that is the default rather than the core's upright Wii Remote.
     * mixup.ini [controls] wii_<game key>=classic gives one game the Classic
     * Controller instead (also: nunchuk, sideways, upright). */
    {
      const QString romDir = QFileInfo(m_rom.path).absolutePath();
      const bool wiiGame = romDir.split('/').contains(QLatin1String("Wii"), Qt::CaseInsensitive) ||
                           m_rom.path.endsWith(QLatin1String(".wbfs"), Qt::CaseInsensitive) ||
                           m_rom.path.endsWith(QLatin1String(".wad"), Qt::CaseInsensitive);
      QString device = QStringLiteral("frontend");
      if (wiiGame)
      {
        device = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                   .value("controls/wii_" + key, "gamecube").toString().trimmed().toLower();
        static const char *allowed[] = { "gamecube", "classic", "classic_pro", "nunchuk", "sideways", "upright" };
        bool ok = false;
        for (const char *a : allowed)
          ok |= device == QLatin1String(a);
        if (!ok)
          device = QStringLiteral("gamecube");
        /* GameCube controllers on Wii go in the Wii's own ports 1-4 */
        m_core->options()->setOptionValue("dolphin_alt_gc_ports_on_wii", "disabled");
        emit logMessage(QString("controls: Wii game, each player has a %1")
          .arg(device == QLatin1String("gamecube") ? "GameCube controller" :
               device.startsWith(QLatin1String("classic")) ? "Classic Controller" :
               device == QLatin1String("nunchuk") ? "Wii Remote + Nunchuk" : "Wii Remote"));
      }
      m_core->options()->setOptionValue("dolphin_wiimote_default_device", device.toUtf8().constData());
      /* The same choice as a controller type on ports 1-4 (what RetroArch's
       * Controls > Port N > Device Type sets). Every Dolphin core since 2025
       * takes this, including the one in derailleur; the option above only
       * exists in cores from late October 2026 on. Applied in onFrame. */
      m_wiiPortDevice = 0;
      m_wiiPortLogged = false;
      if (wiiGame)
      {
        /* Device ids from DolphinLibretro/Input.cpp: (n << 8) | RETRO_DEVICE_JOYPAD */
        m_wiiPortDevice = device == QLatin1String("gamecube")    ? ((6u << 8) | RETRO_DEVICE_JOYPAD) :
                          device == QLatin1String("classic")     ? ((4u << 8) | RETRO_DEVICE_JOYPAD) :
                          device == QLatin1String("classic_pro") ? ((5u << 8) | RETRO_DEVICE_JOYPAD) :
                          device == QLatin1String("nunchuk")     ? ((3u << 8) | RETRO_DEVICE_JOYPAD) :
                          device == QLatin1String("sideways")    ? ((2u << 8) | RETRO_DEVICE_JOYPAD) :
                                                                   RETRO_DEVICE_JOYPAD;
      }
    }

    /* Dolphin's own logging. At the core's default (Info, every category)
     * Dolphin also turns on OpenGL's debug output (OGLGfx: GL_DEBUG_OUTPUT
     * whenever HOST_GPU logging is on, which cores before June 2026 always
     * had), and the driver then reports on every buffer and draw: slow.
     * While playing, only notices; during setup Info stays on, since the
     * setup counts Dolphin's "invalid read" warnings. */
    m_core->options()->setOptionValue("dolphin_log_host_gpu_enabled", "disabled");
    m_core->options()->setOptionValue("dolphin_log_memmap_enabled", "disabled");
    m_core->options()->setOptionValue("dolphin_log_video_enabled", "disabled");
    m_core->options()->setOptionValue("dolphin_log_level", settingUp ? "4" : "1");

    /* The core's own default (derailleur leaves it alone). Set every boot because
     * an earlier test build turned it on for Clash of Ninja and options persist. */
    m_core->options()->setOptionValue("dolphin_efb_access_enable", "disabled");
    /* How Dolphin builds the shaders a game needs. 0 = build each one the first
     * time it is drawn, while the game waits (the core's default); 2 = draw with
     * all-purpose shaders while the right one is built in the background, so new
     * characters and effects don't stop the game. The all-purpose shaders are
     * built once and kept for all GameCube and Wii games with the same graphics
     * settings (OpenGL-uber-pipeline-*.cache has no game id). Mode 2 needs a core
     * that can open a second OpenGL context: the log line "Failed to create
     * shared context for shader compiling" means it can't, and then it builds
     * them while the game waits as well. Set every boot, because options persist.
     * To compare for one game:
     * mixup.ini [dolphin-<game key>] dolphin_shader_compilation_mode=0 */
    m_core->options()->setOptionValue("dolphin_shader_compilation_mode", "2");
    m_core->options()->setOptionValue("dolphin_wait_for_shaders", "disabled");
    /* Full emulated processor speed unless test mode changes it live (F4).
     * Set every boot because options persist between games. */
    m_core->options()->setOptionValue("dolphin_cpu_clock_rate", "1.00");
    m_cpuClock = 100;
    m_cpuClockRequested = 0;
    emit logMessage(QString("dolphin: fastmem %1").arg(fastmem ? "on" : "off"));
    /* For testing: mixup.ini [dolphin-<game key>] dolphin_* = value sets any core
     * option for that game, e.g. [dolphin-narutoclashofninja2] dolphin_bbox_enabled=enabled */
    {
      QSettings ini(QDir::current().filePath("mixup.ini"), QSettings::IniFormat);
      ini.beginGroup("dolphin-" + key);
      for (const QString &option : ini.childKeys())
        if (option.startsWith("dolphin_"))
        {
          const QByteArray value = ini.value(option).toString().toUtf8();
          m_core->options()->setOptionValue(option.toUtf8().constData(), value.constData());
          emit logMessage(QString("dolphin: mixup.ini sets %1 = %2").arg(option, QString::fromUtf8(value)));
        }
    }

    /* Games that use the GameCube's built-in font read it from these files
     * (Dolphin's EXI_DeviceIPL.cpp). Without them their text comes out broken. */
    const QDir gc(QString::fromUtf8(m_core->directories()->get(QRetroDirectories::System)) +
                  "/dolphin-emu/Sys/GC");
    /* Dolphin's own free copies ship inside Mix-Up, so put back any that are missing */
    QStringList installed, failed;
    for (const char *file : { "font_western.bin", "font_japanese.bin" })
    {
      const QString name = QLatin1String(file);
      if (gc.exists(name))
        continue;
      gc.mkpath(".");
      if (QFile::copy(":/mixup/" + name, gc.filePath(name)))
      {
        QFile::setPermissions(gc.filePath(name), QFile::ReadOwner | QFile::WriteOwner |
                                                 QFile::ReadUser | QFile::WriteUser);
        installed << name;
      }
      else
        failed << name;
    }
    if (installed.isEmpty() && failed.isEmpty())
      emit logMessage(QString("dolphin: GameCube fonts found in %1").arg(gc.path()));
    if (!installed.isEmpty())
      emit logMessage(QString("dolphin: GameCube fonts were missing, installed %1 in %2")
        .arg(installed.join(", "), gc.path()));
    if (!failed.isEmpty())
      emit logMessage(QString("dolphin: MISSING %1 in %2 and could not install them (games that use the console font show broken text)")
        .arg(failed.join(", "), gc.path()));
  }

  /* PlayStation (SwanStation) and PlayStation 2 (LRPS2) */
  if (m_rom.core == QLatin1String("swanstation") || m_rom.core == QLatin1String("pcsx2"))
  {
    const QString key = fs_match_key(m_rom.name);
    const QString systemDir = QString::fromUtf8(m_core->directories()->get(QRetroDirectories::System));
    QSettings ini(QDir::current().filePath("mixup.ini"), QSettings::IniFormat);

    if (m_rom.core == QLatin1String("swanstation"))
    {
      /* The BIOS: SwanStation looks at every file in the system folder (not
       * its subfolders) and picks a PS1 BIOS by its checksum, whatever its
       * name (HostInterface::FindBIOSImageInDirectory). 512 KB is a PS1 BIOS. */
      bool bios = false;
      for (const QFileInfo &f : QDir(systemDir).entryInfoList(QDir::Files))
        bios |= f.size() == 512 * 1024;
      if (!bios)
      {
        m_core->unloadCore();
        return fail(QString("%1 needs a PlayStation BIOS: copy a PS1 BIOS file (for example scph5501.bin, "
                            "512 KB, dumped from your own console) into %2 and start the game again")
                      .arg(m_rom.name, QDir::toNativeSeparators(systemDir)));
      }
      /* Software drawing at the PS1's own resolution, like the GameCube games'
       * native resolution: no OpenGL / Vulkan context to share with Qt, and
       * a PS1 frame costs the CPU next to nothing. mixup.ini
       * [swanstation-<game>] swanstation_GPU_Renderer=OpenGL to change it. */
      m_core->options()->setOptionValue("swanstation_GPU_Renderer", "Software");
      /* Skip the Sony / PlayStation logos: straight to the game */
      m_core->options()->setOptionValue("swanstation_BIOS_PatchFastBoot", "true");
      /* Unlocks on a memory card QRetro keeps (setSavingEnabled above) */
      m_core->options()->setOptionValue("swanstation_MemoryCards_Card1Type", "Libretro");
      m_core->options()->setOptionValue("swanstation_Display_ShowOSDMessages", "false");
    }
    else
    {
      /* The BIOS: LRPS2 reads system/pcsx2/bios and offers every BIOS it
       * finds there (4 to 8 MB files), the first one by default */
      const QDir biosDir(systemDir + "/pcsx2/bios");
      QDir().mkpath(biosDir.path());
      bool bios = false;
      for (const QFileInfo &f : biosDir.entryInfoList(QDir::Files))
        bios |= f.size() >= 4 * 1024 * 1024 && f.size() <= 8 * 1024 * 1024;
      if (!bios)
      {
        m_core->unloadCore();
        return fail(QString("%1 needs a PlayStation 2 BIOS: copy a PS2 BIOS file (for example "
                            "SCPH-70012.bin, 4 MB, dumped from your own console) into %2 and start the game again")
                      .arg(m_rom.name, QDir::toNativeSeparators(biosDir.path())));
      }
      m_core->options()->setOptionValue("pcsx2_renderer", "OpenGL");
      m_core->options()->setOptionValue("pcsx2_fastboot", "enabled");
      /* MTVU (VU1 on its own thread): standalone PCSX2's default, and its
       * game database turns it off for the games it breaks. LRPS2 leaves
       * it off on PCs. mixup.ini [pcsx2-<game>] pcsx2_mtvu=disabled. */
      m_core->options()->setOptionValue("pcsx2_mtvu", "enabled");
      /* One memory card for every PS2 game, like a real console */
      m_core->options()->setOptionValue("pcsx2_shared_memory_cards", "enabled");
      m_core->options()->setOptionValue("pcsx2_upscale_multiplier", "1x (Native)");
      m_core->options()->setOptionValue("pcsx2_enable_cheats", "disabled");
    }

    /* This game's own options (built-in game file, "core_options") */
    for (auto it = m_fixed.coreOptions.constBegin(); it != m_fixed.coreOptions.constEnd(); ++it)
      if (it.key().startsWith(m_rom.core + "_"))
      {
        const QByteArray value = it.value().toUtf8();
        m_core->options()->setOptionValue(it.key().toUtf8().constData(), value.constData());
        emit logMessage(QString("%1: %2 = %3 for this game").arg(m_rom.core, it.key(), it.value()));
      }

    /* For testing: mixup.ini [swanstation-<game key>] / [pcsx2-<game key>]
     * sets any of the core's options for that game */
    ini.beginGroup(m_rom.core + "-" + key);
    for (const QString &option : ini.childKeys())
      if (option.startsWith(m_rom.core + "_"))
      {
        const QByteArray value = ini.value(option).toString().toUtf8();
        m_core->options()->setOptionValue(option.toUtf8().constData(), value.constData());
        emit logMessage(QString("%1: mixup.ini sets %2 = %3").arg(m_rom.core, option, QString::fromUtf8(value)));
      }
    ini.endGroup();
  }

  /* derailleur (SonicShuffleHost): Flycast crashes if its content loads before
   * the game window has a native surface, so make sure it has one. */
  if (m_rom.core == "flycast")
    m_core->create();

  m_core->resetCoreErrors();
  m_coreErrorsTold = QRetro::CORE_ERRORS_SHOWN;
  if (!m_core->loadContent(m_rom.path.toUtf8().constData()))
  {
    m_core->unloadCore();
    return fail("Could not load the game: " + m_rom.path);
  }

  m_restoreState = !m_skipRestore && m_profile.hasMacro && checkpointsEnabled() &&
                   QFile::exists(statePath());
  m_skipRestore = false;
  m_keepCheckpoint = m_loadFailed;
  m_loadFailed = false;
  m_stateResult = 0;
  m_restoreTries = 0;
  /* From here until handOver, a freeze is blamed on the checkpoint (see
   * restoreState), whether it comes while the state loads or just before */
  if (m_restoreState)
  {
    QFile marker(statePath() + ".loading");
    if (marker.open(QIODevice::WriteOnly | QIODevice::Truncate))
      marker.write(QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8());
  }
  m_restoreAt = m_rom.core == "flycast"     ? FS_FLYCAST_BOOT_FRAMES :
                m_rom.core == "swanstation" ? FS_SWANSTATION_BOOT_FRAMES :
                m_rom.core == "pcsx2"       ? FS_LRPS2_BOOT_FRAMES : FS_DOLPHIN_BOOT_FRAMES;
  /* For tests: mixup.ini [test] checkpoint_frame=N loads the checkpoint after
   * exactly N frames. What a Wii game has open at that moment decides whether
   * some Dolphin cores can load it. */
  {
    const int at = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                     .value("test/checkpoint_frame", 0).toInt();
    m_restoreAtSet = m_restoreState && at > 0;
    if (m_restoreAtSet)
      m_restoreAt = static_cast<quint32>(at);
  }
  m_bootTimer.start();
  emit logMessage(QString("boot %1: %2").arg(m_rom.name, m_restoreState ? "from checkpoint" : "full boot"));
  {
    /* Which core file this is, so a log shows plainly whether it is the
     * Dolphin core from derailleur or another build */
    const QFileInfo coreFile(m_corePath);
    emit logMessage(QString("core: %1 (%2 bytes, file date %3)")
                      .arg(coreFile.fileName()).arg(coreFile.size())
                      .arg(coreFile.lastModified().toString("yyyy-MM-dd HH:mm")));
  }

  /* Controls for this game, set on every boot for all four ports:
   * - GameCube and Wii: Dolphin gives the GameCube's A to the pad's right face
   *   button (B on Xbox, Circle on PlayStation), and the Classic Controller's
   *   a too. Swap A/B and X/Y so each button does what its label says (Xbox
   *   A = A, X = X...). Wii games get their controller in the Dolphin block.
   * - Dreamcast: most of these games only read the D-pad, so the left stick
   *   also presses the D-pad. Not for the games that move with the stick
   *   themselves (3D movement), where a light tilt must stay a light tilt. */
  {
    const QString key = fs_match_key(m_rom.name);
    const bool swapFace = m_rom.core == QLatin1String("dolphin") &&
      !QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat).value("controls/gamecube_core_layout", false).toBool();
    /* Games that move with the stick themselves (3D arenas), where a light
     * tilt must stay a light tilt. PS1 games get no such list: Mix-Up gives
     * them the Digital Controller, which has no stick at all. */
    bool stickToDpad = (m_rom.core == QLatin1String("flycast") || m_rom.core == QLatin1String("swanstation") ||
                        m_rom.core == QLatin1String("pcsx2")) && !usesAnalogStick(key);
    /* GameCube games read the stick themselves, except the few that don't */
    stickToDpad = stickToDpad || (m_rom.core == QLatin1String("dolphin") && ignoresStick(key));
    /* The game's analog stick moves over to the right stick */
    const bool turnStick = m_rom.core == QLatin1String("flycast") && turnsWithStick(key);
    QRetroInputJoypad *pads = m_core->input()->joypads();
    /* PS2 buttons are pressure sensitive: LRPS2 reads how hard each one is
     * pressed, and takes a press from the keyboard, a recorded replay or the
     * setup bot (which say "1", meaning on) as barely touched. */
    const bool fullPress = m_rom.core == QLatin1String("pcsx2");
    for (unsigned port = 0; port < 4; port++)
    {
      pads[port].setFaceButtonSwap(swapFace);
      pads[port].setAnalogStickToDigitalPad(stickToDpad);
      /* A game that reads the D-pad and the stick must not count a push twice */
      pads[port].setStickInStepWithPad(stickToDpad);
      pads[port].clearAnalogStickRemaps();
      if (turnStick)
        pads[port].setAnalogStickRemap(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_INDEX_ANALOG_RIGHT);
      pads[port].setDigitalFullPress(fullPress);
    }
    /* PlayStation pads by position, the way every PC game does it: Xbox A /
     * Nintendo B (the bottom button) is Cross, the right one Circle, the left
     * one Square, the top one Triangle */
    if (m_rom.core == QLatin1String("swanstation") || m_rom.core == QLatin1String("pcsx2"))
      emit logMessage("controls: PlayStation buttons by position (bottom = Cross, right = Circle, "
                      "left = Square, top = Triangle)");
    if (swapFace)
      emit logMessage("controls: buttons follow the pad's labels (A = A, B = B, X = X, Y = Y)");
    if (stickToDpad)
      emit logMessage("controls: the left stick also works as the D-pad");
    if (turnStick)
      emit logMessage("controls: the right stick is the game's analog stick (turning)");
  }
  if (m_builtin)
  {
    if (fixedMode())
      emit logMessage(QString("who-wins rules: built into Mix-Up for this game (fixed addresses: %1), "
                              "no setup needed").arg(m_fixed.source));
    else
      emit logMessage("who-wins rules: built into Mix-Up for this game, no setup needed");
    m_builtin = false;
  }

  m_booted = true;
  /* A game with no checkpoint it can load: the recorded menu presses are not
   * fast-forwarded to make a new one, because they can't be trusted to stop
   * at character select. Instead it is set up once more (F9 at character
   * select), which saves the checkpoint. Dreamcast games from the start; GameCube
   * and Wii games too, since a replay recorded on a different Dolphin core
   * stopped in Budokai's options menu and was saved as its checkpoint. */
  bool replay = m_profile.hasMacro;
  if (replay && (m_rom.core == "flycast" || m_rom.core == "swanstation" || m_rom.core == "pcsx2" ||
                 m_rom.core == "dolphin") &&
      checkpointsEnabled() && !m_restoreState)
  {
    /* PlayStation games too: they load their discs on threads of their own
     * (SwanStation's read-ahead, LRPS2's CDVD), so fast-forwarded presses
     * don't land the same way every boot either. They only ever start from
     * the checkpoint. */
    replay = false;
    if (!m_keepCheckpoint)
      emit logMessage(QString("%1 game without a checkpoint: set it up once more (F9 at character select)")
                        .arg(fs_system_for_core(m_rom.core)));
  }
  m_phase = replay ? ReplayMacro : Recording;
  m_core->startCore();
  return true;
}

void FsGame::shutdown()
{
  if (!m_core || !m_booted)
    return;

  /* Mix-Up moving on (or closed) before the game was handed over: keep the
   * checkpoint, unless it had loaded and the game then stopped running */
  const bool stalledAfterLoad = m_stateResult.load() > 0 && m_frame <= m_warmupStart + 30;
  if (!stalledAfterLoad)
    QFile::remove(statePath() + ".loading");
  m_phase = Idle;
  m_core->unloadCore();
  m_booted = false;
  m_stage = FsStagePlay;
}

/* ----------------------------------------------------------- checkpoint */

QString FsGame::statePath() const
{
  QString path = m_rom.profilePath;

  if (path.endsWith(".json", Qt::CaseInsensitive))
    path.chop(5);
  return path + ".state";
}

bool FsGame::checkpointsEnabled() const
{
  /* Dolphin, and Flycast as derailleur does for Sonic Shuffle (it loads a
   * savestate 32 frames after boot): replaying the menu presses at high speed
   * does not land the same way on Flycast, so a Dreamcast game could start
   * mid-fight. Creating a file called NO-QUICK-LOAD.txt next to the program
   * switches it off. */
  return (m_rom.core == "dolphin" || m_rom.core == "flycast" || m_rom.core == "swanstation" ||
          m_rom.core == "pcsx2") && !QFile::exists("NO-QUICK-LOAD.txt");
}

/* Whether a checkpoint with this stamp loads in the core in use. `otherBuild`:
 * it was made with another build of the core whose save states are the same. */
bool FsGame::checkpointFits(const QString &made, bool *otherBuild) const
{
  const QString current = coreStamp();
  const bool legacy = !made.startsWith(QLatin1String("md5:"));
  /* Old-style stamps only had the file size: 16806534 bytes is derailleur's Dolphin core */
  const QString madeAs = legacy && made.section(' ', 0, 0) == QLatin1String("16806534")
                             ? QStringLiteral("md5:73e9598809a2e389bfe7ccf31f2c689f") : made;
  *otherBuild = compatibleCoreStamps(current).contains(madeAs); /* never contains the current core itself */
  return *otherBuild || (legacy ? made.section(' ', 0, 0) == QString::number(QFileInfo(m_corePath).size())
                                : made == current);
}

/* Whether boot() will find a checkpoint to start from. Follows its steps
 * without moving any file. */
bool FsGame::checkpointUsable() const
{
  /* One that froze the emulator last time is set aside at the next boot */
  if (QFile::exists(statePath()) && !QFile::exists(statePath() + ".loading"))
  {
    QFile stamp(statePath() + ".core");
    bool otherBuild = false;
    if (!stamp.open(QIODevice::ReadOnly) ||
        checkpointFits(QString::fromUtf8(stamp.readAll()).trimmed(), &otherBuild))
      return true;
  }
  /* One kept aside for this core comes back */
  const QString current = coreStamp();
  for (const QString &core : QStringList{ current } + compatibleCoreStamps(current))
    if (QFile::exists(statePath() + ".core-" + core.mid(4, 12)))
      return true;
  return false;
}

void FsGame::restoreState()
{
  if (!m_core || !m_booted || m_phase.load() != Restoring)
    return;
  /* A marker that stays on disk while the checkpoint loads and until the
   * game is handed over (handOver). If loading the checkpoint freezes the
   * emulator, and with it Mix-Up, the marker is still there when Mix-Up is
   * started again, and boot() sets that checkpoint aside instead of loading
   * it a second time. */
  {
    QFile marker(statePath() + ".loading");
    if (marker.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
      marker.write(QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8());
      marker.close();
    }
  }
  /* Dolphin tries again by itself, and a load that failed for good may have
   * changed half of the emulator. It is stopped before its next frame and
   * loaded afresh. The other cores can turn a checkpoint down because it came
   * too early in their boot, so for them it is tried again (see onFrame). */
  const bool dolphinCore = isDolphin();
  if (m_restoreAtSet)
  {
    /* The game stands still here (see onFrame) */
    QStringList files;
    const QDir tmp(QDir::current().filePath("save/User/Wii/tmp"));
    for (const QFileInfo &f : tmp.entryInfoList(QDir::Files | QDir::Hidden, QDir::Name))
      files << QString("%1 (%2)").arg(f.fileName()).arg(f.size());
    emit logMessage(QString("test: loading the checkpoint after frame %1; the Wii's temporary folder has %2 file(s)%3")
      .arg(m_restoreAt).arg(files.size()).arg(files.isEmpty() ? QString() : ": " + files.join(", ")));
  }
  const bool loaded = m_core->unserializeFromFile(statePath(), dolphinCore);
  if (m_restoreAtSet)
  {
    emit logMessage(QString("test: the core says the checkpoint %1").arg(loaded ? "loaded" : "did not load"));
    if (loaded || !dolphinCore)
      m_core->unpause();
  }
  if (!loaded)
    QFile::remove(statePath() + ".loading");
  if (!loaded && dolphinCore)
  {
    fallbackBoot();
    return;
  }
  m_stateResult = loaded ? 1 : -1;
}

/* Runs on the emulation thread between frames, where calling the core is
 * safe. The core lists its controller types once the game has loaded and
 * QRetro then picks the first one (the Wii Remote), so this checks every
 * frame and switches a port back whenever it isn't the chosen type. */
void FsGame::applyWiiPorts()
{
  QRetroInput *input = m_core->input();
  const std::vector<QRetroControllerPort> &ports = input->controllerPorts();
  int applied = 0, offered = 0;

  for (unsigned p = 0; p < 4 && p < ports.size(); p++)
  {
    bool has = false;
    for (const QRetroControllerType &t : ports[p].types)
      has |= t.id == m_wiiPortDevice;
    if (!has)
      continue;
    offered++;
    if (ports[p].selectedId != m_wiiPortDevice)
    {
      input->setSelectedControllerType(p, m_wiiPortDevice);
      applied++;
    }
  }
  if (applied && !m_wiiPortLogged)
  {
    m_wiiPortLogged = true;
    emit logMessage(QString("controls: Wii ports 1-%1 set to the chosen controller").arg(offered));
  }
  else if (!m_wiiPortLogged && !ports.empty() && !offered && m_frame > 120)
  {
    m_wiiPortLogged = true;
    emit logMessage("controls: this Dolphin core does not offer the chosen Wii controller");
  }
}

/* Which core made a checkpoint: a save state only loads in the core version
 * that wrote it (a newer Dolphin reads an older state as garbage and the game
 * hangs). Identified by the core file's contents, so copying the same core in
 * again keeps its checkpoints. "md5:" and the hash in hex. Hashed once per
 * file version (size and time), not on every boot. */
QString FsGame::coreStamp() const
{
  static std::mutex cacheLock;
  static QHash<QString, QString> cache;
  const QFileInfo info(m_corePath);
  const QString key = QString("%1|%2|%3").arg(info.absoluteFilePath()).arg(info.size())
                        .arg(info.lastModified().toMSecsSinceEpoch());
  {
    std::lock_guard<std::mutex> guard(cacheLock);
    const auto it = cache.constFind(key);
    if (it != cache.constEnd())
      return it.value();
  }
  QCryptographicHash hash(QCryptographicHash::Md5);
  QFile file(m_corePath);
  if (file.open(QIODevice::ReadOnly))
    hash.addData(&file);
  const QString stamp = "md5:" + QString::fromLatin1(hash.result().toHex());
  std::lock_guard<std::mutex> guard(cacheLock);
  cache.insert(key, stamp);
  return stamp;
}

/* Different builds of a core whose save states are the same, by coreStamp():
 * a checkpoint made with one loads in the others. Returns the others in the
 * given core's group, or nothing. Only add a build here after checking that
 * it loads the other's checkpoints. */
QStringList FsGame::compatibleCoreStamps(const QString &stamp)
{
  static const QList<QStringList> groups = {
    { "md5:73e9598809a2e389bfe7ccf31f2c689f",    // dolphin_libretro.dll from derailleur
      "md5:5b61c1d8c5c853f62a5e1fe53f0739ab",    // Mix-Up's Dolphin core, faster hand-off
      "md5:9325a3b7a70c6313bc395110ec5fdb55",    // the same, with background shader building on Windows
      "md5:7d49ad3cca5ac1e85837c1fa7e0e5f82",    // the same, with a safer graphics queue and frame times in the log
      "md5:6aac931812c0fc14863a185df700da31" },  // the same, with a safer checkpoint load and a shorter graphics wait
    { "md5:07b32a561a915d5e5476508bec7d9924",    // pcsx2_libretro.dll from libretro, v2.0.0-e101b841
      "md5:35f73ae098ebde8a97cef9f97d978116" },  // Mix-Up's PS2 core: the same version with the palette fix (ps2-core)
  };
  for (const QStringList &group : groups)
    if (group.contains(stamp))
    {
      QStringList others = group;
      others.removeAll(stamp);
      return others;
    }
  return {};
}

void FsGame::saveCheckpoint()
{
  if (!m_core || !m_booted)
    return;

  const int phase = m_phase.load();
  if (phase != Learning && phase != Playing)
    return;

  const QString path = statePath();
  const QString tmp = path + ".tmp";

  QFileInfo(path).dir().mkpath(".");
  QElapsedTimer timer;
  timer.start();
  if (m_core->serializeToFile(tmp, false))
  {
    const qint64 bytes = QFileInfo(tmp).size();
    QFile::remove(path);
    QFile::rename(tmp, path);
    QFile stamp(path + ".core");
    if (stamp.open(QIODevice::WriteOnly | QIODevice::Truncate))
      stamp.write(coreStamp().toUtf8());
    emit logMessage(QString("checkpoint saved (%1 MB, %2 ms)").arg(bytes / 1048576).arg(timer.elapsed()));
  }
  else
  {
    QFile::remove(tmp);
    emit logMessage(QString("checkpoint not saved: the emulator could not give a complete save state, or the file "
                            "could not be written%1")
                      .arg(QFile::exists(path) ? QString("; the checkpoint from before is kept") : QString()));
  }
}

void FsGame::fallbackBoot()
{
  if (!m_booted)
    return;
  /* The checkpoint itself is most likely fine (a file it needed was in use, for
   * example), so it stays for the next start. F8 deletes it. */
  emit logMessage("checkpoint could not be loaded this time: starting the game from the beginning. The checkpoint "
                  "is kept and tried again at the next start (if it keeps failing: F9 at character select, then F8, "
                  "to make a new one)");
  m_skipRestore = true;
  m_loadFailed = true;
  /* Loading a checkpoint is fast-forwarded and silent; this start is played */
  m_core->setFastForwarding(false);
  if (QRetroAudio *audio = m_core->audio())
    audio->setMute(false);
  boot();
}

/* F8: the game's checkpoint starts it in the wrong place (a menu, not
 * character select). The checkpoint is deleted and the game boots from the
 * start, to be set up once more with F9 at character select. Who-wins rules
 * are kept. */
void FsGame::redoMenuSteps()
{
  if (!m_booted)
    return;
  emit logMessage("F8: checkpoint deleted; go to character select and press F9 to save a new one");
  m_phase = Idle;
  QFile::remove(statePath());
  QFile::remove(statePath() + ".core");
  m_skipRestore = true;
  boot();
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

void FsGame::requestTeach(int player)
{
  if (player == 1 || player == 2)
    m_teachRequested = player;
}

void FsGame::requestSnapshot(int player)
{
  if (player == 1 || player == 2)
    m_snapRequested = player;
}

/* ------------------------------------------------------ snapshot recording */

#define FS_SNAP_EVERY 120              // a sample every 2 s of the fight
#define FS_SNAP_AFTER 600              // the "start" sample: 10 s after the fight starts
#define FS_SNAP_MAX_RESULTS 8          // results kept per game
#define FS_SNAP_MAX_BYTES (100u * 1024u * 1024u) // all of Wii MEM1 + MEM2

static QByteArray fs_snap_flat(const FsSnapshot &s)
{
  QByteArray out;
  for (const FsRegion &r : s)
    out += r.data;
  return out;
}

static QString fs_snap_regions(const FsSnapshot &s)
{
  QString out;
  qint64 at = 0;
  for (const FsRegion &r : s)
  {
    out += QString("region start=0x%1 size=0x%2 file_offset=0x%3\n")
             .arg(r.start, 8, 16, QChar('0')).arg(r.data.size(), 0, 16).arg(at, 0, 16);
    at += r.data.size();
  }
  return out;
}

/* Written on a thread of its own: compressing 100 MB takes a moment. The
 * later samples are stored as the difference from the first, which
 * compresses to almost nothing. */
static void fs_snap_write(QString dir, QString info, FsSnapshot early, FsSnapshot before, FsSnapshot now)
{
  std::thread([dir, info, early, before, now]() {
    QDir().mkpath(dir);
    const QByteArray base = fs_snap_flat(early);
    auto save = [&](const QString &name, const QByteArray &data) {
      QFile f(dir + "/" + name);
      if (f.open(QIODevice::WriteOnly))
        f.write(qCompress(data, 6));
    };
    auto diff = [&](const FsSnapshot &s) {
      QByteArray d = fs_snap_flat(s);
      const int n = qMin(d.size(), base.size());
      char *p = d.data();
      const char *q = base.constData();
      for (int i = 0; i < n; i++)
        p[i] ^= q[i];
      return d;
    };
    save("1-start.bin.z", base);
    save("2-before.xor.z", diff(before));
    save("3-result.xor.z", diff(now));
    QFile f(dir + "/info.txt");
    if (f.open(QIODevice::WriteOnly | QIODevice::Text))
      f.write((info + fs_snap_regions(early)).toUtf8());
  }).detach();
}

void FsGame::snapshotFrame(int phase, quint32 frame)
{
  const bool fight = phase == Learning || phase == Playing;

  if (!fight || (fixedMode() && !m_fixed.snapshots))
  {
    m_snapPhase = false;
    m_snapRequested = 0;
    return;
  }
  if (!m_snapPhase)
  {
    /* A new fight: start over */
    m_snapPhase = true;
    m_snapFrom = frame;
    m_snapEarly.clear();
    m_snapRecent[0].clear();
    m_snapRecent[1].clear();
  }

  const QString key = fs_match_key(m_rom.name);
  QDir root = QFileInfo(m_rom.profilePath).dir();
  root.cdUp();
  const QString gameDir = root.absoluteFilePath("snapshots/" + key);
  if (m_snapSaved < 0)
    m_snapSaved = QDir(gameDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size();

  if (const int player = m_snapRequested.exchange(0))
  {
    if (m_snapSaved >= FS_SNAP_MAX_RESULTS)
      emit logMessage(QString("snapshot: %1 results are saved for this game already; "
                              "send the snapshots folder and that's all that's needed").arg(m_snapSaved));
    else if (m_snapEarly.isEmpty())
      emit logMessage("snapshot: not saved, the fight was too short (play at least 15 s before pressing F5/F6)");
    else
    {
      /* "Before": the older recent sample, 2 to 4 s before the press */
      const FsSnapshot &before = !m_snapRecent[1].isEmpty() ? m_snapRecent[1] :
                                 !m_snapRecent[0].isEmpty() ? m_snapRecent[0] : m_snapEarly;
      const quint32 beforeFrame = !m_snapRecent[1].isEmpty() ? m_snapRecentFrame[1] :
                                  !m_snapRecent[0].isEmpty() ? m_snapRecentFrame[0] : m_snapEarlyFrame;
      const FsSnapshot now = captureSnapshot(FS_SNAP_MAX_BYTES);
      m_snapSaved++;
      const QString name = QString("%1-P%2won").arg(m_snapSaved, 2, 10, QChar('0')).arg(player);
      const QString info = QString("game=%1\ncore=%2\nwinner=P%3\nstart_frame=%4\nbefore_frame=%5\nresult_frame=%6\n")
                             .arg(m_rom.name, m_rom.core).arg(player).arg(m_snapEarlyFrame).arg(beforeFrame).arg(frame);
      fs_snap_write(gameDir + "/" + name, info, m_snapEarly, before, now);
      emit logMessage(QString("snapshot: saved result %1 of %2 (Player %3 won) in snapshots\\%4\\%5")
                        .arg(m_snapSaved).arg(FS_SNAP_MAX_RESULTS).arg(player).arg(key, name));
    }
    /* The next fight's samples start from here */
    m_snapFrom = frame;
    m_snapEarly.clear();
    m_snapRecent[0].clear();
    m_snapRecent[1].clear();
    return;
  }

  if (m_snapSaved >= FS_SNAP_MAX_RESULTS || frame - m_snapFrom < FS_SNAP_AFTER ||
      (frame - m_snapFrom) % FS_SNAP_EVERY != 0)
    return;
  if (m_snapEarly.isEmpty())
  {
    m_snapEarly = captureSnapshot(FS_SNAP_MAX_BYTES);
    m_snapEarlyFrame = frame;
    return;
  }
  m_snapRecent[1] = m_snapRecent[0];
  m_snapRecentFrame[1] = m_snapRecentFrame[0];
  m_snapRecent[0] = captureSnapshot(FS_SNAP_MAX_BYTES);
  m_snapRecentFrame[0] = frame;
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

FsSnapshot FsGame::captureSnapshot(quint32 maxBytes)
{
  const quint32 cap = maxBytes ? maxBytes : FS_MAX_SNAPSHOT_BYTES;
  FsSnapshot snapshot;
  const retro_memory_map *map = m_core->memory().memoryMaps();
  QVector<const char *> seen;
  size_t total = 0;

  if (!map || !map->descriptors || map->num_descriptors == 0)
  {
    /* Cores without a memory map (Flycast, mupen64plus-next) only expose their
     * main RAM, which QRetro reads from address 0. Snapshot that instead. */
    QByteArray ram(cap, Qt::Uninitialized);
    const size_t got = m_core->memory().readBuffer(ram.data(), 0, static_cast<size_t>(ram.size()));

    if (got > 0)
    {
      FsRegion region;
      region.start = 0;
      region.data = QByteArray(ram.constData(), static_cast<int>(got)); /* only what was read */
      snapshot.append(region);
    }
    return snapshot;
  }

  for (unsigned i = 0; i < map->num_descriptors; i++)
  {
    const retro_memory_descriptor &d = map->descriptors[i];

    if (!d.ptr || d.len <= d.offset)
      continue;

    const char *data = static_cast<const char *>(d.ptr) + d.offset;
    const size_t size = d.len - d.offset;

    /* Mirrors of the same memory only need to be stored once */
    if (seen.contains(data) || total + size > cap)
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

void FsGame::takeLabeled(int player, quint32 frame, const FsSnapshot *snapshot)
{
  /* The counters and health values compare the result with a moment of the
   * same fight: the latest sample from at least 5 s before it (rounds played
   * quickly during setup often end before any sample has been kept) */
  for (const PendingNegative &p : m_pending)
    if (frame - p.frame >= FS_FIGHT_MOMENT_AGE)
      m_learner.fightSample(p.snapshot);
  /* Anything sampled in the last few seconds may already be the round ending */
  m_pending.clear();
  clearFlipWatch();
  /* The loser's health has to have run out exactly once in the fight */
  m_hpEmptied[2 - player].subtract(m_hpTwice[2 - player]);
  m_learner.healthResult(player, m_hpEmptied[0], m_hpEmptied[1]);
  m_hpTwice[0].clear();
  m_hpTwice[1].clear();
  m_hpEmptied[0].clear();
  m_hpEmptied[1].clear();
  m_hpFull[0].clear();
  m_hpFull[1].clear();
  m_learner.add(snapshot ? *snapshot : captureSnapshot(), player == 1 ? FsLearner::P1Win : FsLearner::P2Win);
  m_noSampleUntil = frame + FS_AFTER_LABEL_QUIET;
  learnStatus();
}

void FsGame::clearFlipWatch()
{
  m_pendingFlips.clear();
  for (int r = 0; r < 2; r++)
  {
    m_flipKeys[r].clear();
    m_offSince[r].clear();
  }
}

void FsGame::watchFlips(quint32 frame)
{
  if (frame % 2 || frame < m_noSampleUntil)
    return;

  /* Flips old enough that no round end came after them: drop those values */
  QSet<quint64> drop[2];
  while (!m_pendingFlips.isEmpty() && frame - m_pendingFlips.first().frame >= FS_NEGATIVE_HOLD)
  {
    const PendingFlip &f = m_pendingFlips.first();
    drop[f.player - 1].insert(f.key);
    m_flipKeys[f.player - 1].remove(f.key);
    m_pendingFlips.removeFirst();
  }
  for (int r = 0; r < 2; r++)
    if (!drop[r].isEmpty())
    {
      const int removed = m_learner.removeCandidates(r + 1, drop[r]);
      if (removed > 0)
        emit logMessage(QString("learn: P%1 rule: %2 values dropped (they turned on mid-fight), %3 left")
          .arg(r + 1).arg(removed).arg(m_learner.candidateCount(r + 1)));
    }

  for (int r = 0; r < 2; r++)
  {
    if (!m_learner.started(r + 1) || m_learner.candidateCount(r + 1) > FS_FLIP_WATCH_MAX)
      continue;
    for (const FsCandidate &c : m_learner.candidates(r + 1))
    {
      const quint64 key = (static_cast<quint64>(c.addr) << 8) | c.value;
      quint8 v = 0;
      const bool on = m_core->memory().readValue<quint8>(&v, c.addr) && v == c.value;

      if (!on)
        m_offSince[r].insert(key);
      else if (m_offSince[r].contains(key) && !m_flipKeys[r].contains(key))
      {
        m_pendingFlips.append({ frame, r + 1, key });
        m_flipKeys[r].insert(key);
      }
    }
  }
}

/* ------------------------------------------------------------ guided steps */

#define FS_GUIDE_IDLE_FRAMES 180   // 3 s with hands off the controllers
#define FS_GUIDE_DONE 6

void FsGame::watchHealth(quint32 frame)
{
  /* Every other frame: which health values have run out in this fight. A KO
   * can be over (and the health refilled) by the time the result is pressed. */
  if (frame % 2)
    return;
  for (int r = 0; r < 2; r++)
  {
    if (m_learner.healthCount(r + 1) <= 0 || m_learner.healthCount(r + 1) > FS_FLIP_WATCH_MAX)
      continue;
    for (const FsHealth &h : m_learner.health(r + 1))
    {
      const double v = readHealth(h);
      if (v != v)
        continue;
      const quint64 key = FsLearner::healthKey(h);
      /* Still empty from the last result doesn't count: it has to have been
       * above empty in this fight first */
      if (!FsHealth::empty(v, h.type))
        m_hpFull[r].insert(key);
      else if (m_hpFull[r].remove(key))
      {
        /* Ran out, came back and ran out again in one fight: that is a stock
         * being lost (Digimon and other stock games), not the end of a round */
        if (m_hpEmptied[r].contains(key))
          m_hpTwice[r].insert(key);
        m_hpEmptied[r].insert(key);
      }
    }
  }
}

void FsGame::guideFrame(quint32 frame)
{
  /* Results can't be taught until the steps are done */
  if (m_labelRequested.exchange(0))
    emit logMessage("guide: F5 / F6 ignored, finish the steps first (F9 after each)");
  m_undoRequested = false;

  if (m_guideStep == 1)
  {
    if (frame % 20 == 0)
      m_learner.guideIdle(captureSnapshot());
    if (frame >= m_idleUntil)
    {
      m_guideStep = 2;
      emit logMessage("guide: hands-off part done");
      guideStatus();
    }
    m_guideStepRequested = false;
    return;
  }

  if (!m_guideStepRequested.exchange(false))
    return;

  switch (m_guideStep)
  {
  case 0:
    m_learner.guideCalm(captureSnapshot());
    m_idleUntil = frame + FS_GUIDE_IDLE_FRAMES;
    m_guideStep = 1;
    break;
  case 2:
  case 4:
    m_learner.guideHit(captureSnapshot(), 2);
    m_guideStep++;
    break;
  case 3:
  case 5:
    m_learner.guideHit(captureSnapshot(), 1);
    m_guideStep++;
    break;
  default:
    return;
  }
  emit logMessage(QString("guide: step done, health values P1 %1, P2 %2")
    .arg(m_learner.healthCount(1)).arg(m_learner.healthCount(2)));

  if (m_guideStep >= FS_GUIDE_DONE)
  {
    m_guideStep = -1;
    m_noSampleUntil = frame + 120;
    learnStatus();
    return;
  }
  guideStatus();
}

void FsGame::guideStatus()
{
  QString step;

  switch (m_guideStep)
  {
  case 0:
    step = "Start a fight.  Once it is going and NOBODY is being hit, press F9, then let go "
           "of both controllers for 3 seconds.";
    break;
  case 1:
    step = "Hands off both controllers for 3 seconds...";
    break;
  case 2:
  case 4:
    step = "PLAYER 1: hit Player 2 a few times (don't knock them out, and don't get hit "
           "yourself).  Then press F9.";
    break;
  case 3:
  case 5:
    step = "PLAYER 2: hit Player 1 a few times (don't knock them out, and don't get hit "
           "yourself).  Then press F9.";
    break;
  default:
    return;
  }
  if (m_bot == BotFailed)
    step.prepend("AUTO SETUP couldn't finish this game, so this part is done by hand.\n");
  setStage(FsStageLearn,
    QString("SETUP 2 of 2 - Finding each player's health (step %1 of 5).\n%2\n"
            "No health bars (stock games like Digimon)? Do these steps anyway: hits "
            "still count, just don't make anyone lose a stock.")
      .arg(m_guideStep <= 1 ? 1 : m_guideStep).arg(step));
}

void FsGame::learnStatus()
{
  if (botActive())
  {
    botStatus();
    return;
  }
  if (m_guideStep >= 0)
  {
    guideStatus();
    return;
  }
  const int w1 = m_learner.samples(FsLearner::P1Win);
  const int w2 = m_learner.samples(FsLearner::P2Win);
  const int c1 = m_learner.candidateCount(1);
  const int c2 = m_learner.candidateCount(2);
  QString next;

  if (w1 < FS_WINS_MIN && w1 <= w2)
    next = "Play another round (or stock match) and let PLAYER 1 win it.";
  else if (w2 < FS_WINS_MIN)
    next = "Play another round (or stock match) and let PLAYER 2 win it.";
  else
    next = QString("Play another round (either player can win). Still narrowing it down "
                   "(%1 / %2 possibilities left).").arg(c1).arg(c2);

  emit logMessage(QString("learn: P1 wins=%1 (%2 candidates, %5 counters, %7 stock, %9 health), "
                          "P2 wins=%3 (%4 candidates, %6 counters, %8 stock, %10 health)")
    .arg(w1).arg(c1).arg(w2).arg(c2)
    .arg(m_learner.counterCount(1)).arg(m_learner.counterCount(2))
    .arg(m_learner.zeroCount(1)).arg(m_learner.zeroCount(2))
    .arg(m_learner.healthCount(1)).arg(m_learner.healthCount(2)));

  setStage(FsStageLearn,
    QString("SETUP 2 of 2 - Learning who wins.  Recorded so far: Player 1 wins %1, Player 2 wins %2 "
            "(needs at least %3 of each).\n%4  As soon as the winner is shown (end of the round, or of "
            "the whole match in stock games like Digimon or Smash), "
            "press the matching button (F5 = Player 1 won, F6 = Player 2 won).  "
            "Pressed the wrong one? Press F7 to undo it.\n"
            "TIP: pick DIFFERENT characters, sides and stages each time - it learns much faster.  "
            "In stock games, BOTH players should lose a stock before the match ends, so it "
            "learns that a lost stock is not the end.")
      .arg(w1).arg(w2).arg(FS_WINS_MIN).arg(next));
}

void FsGame::enterPhase(Phase phase, quint32 frame)
{
  m_phase = phase;
  /* The guided steps come first, once per setup */
  if (phase == Learning)
  {
    m_guideStep = m_learner.guided() ? -1 : 0;
    /* Mix-Up plays the fights itself, unless it already tried and gave up */
    if (m_bot == BotOff && botEnabled())
      botBegin();
  }
  if (phase == Playing)
  {
    m_liveWait = 0;
    m_liveLost[0] = m_liveLost[1] = -2;
    m_liveSeen[0] = m_liveSeen[1] = false;
    m_rearmRequested = false;
    m_playStart = frame;
    m_armed = false;
    m_lowFrames = 0;
    m_streak[0] = m_streak[1] = 0;
    m_playSamples.clear();
    m_seenFalse.clear();
    m_eligible[0] = m_eligible[1] = 0;
    m_lastHits[0] = m_lastHits[1] = 0;
    m_ctrPrev.clear();
    m_ctrHit.clear();
    m_zeroSeen.clear();
    m_hpSeen.clear();
    m_fixedAlive[0] = m_fixedAlive[1] = false;
    m_fixedBase.clear();
    m_fixedDraw = 0;
    m_fixedLast[0] = m_fixedLast[1] = -2;
    m_fixedLogs = 0;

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
    m_profile.rules[0] = manual ? QVector<FsCandidate>() : m_learner.rule(1, FS_RULE_STORE);
    m_profile.rules[1] = manual ? QVector<FsCandidate>() : m_learner.rule(2, FS_RULE_STORE);
    /* Round-win counters, when a small set of them survived */
    const int cc1 = m_learner.counterCount(1);
    const int cc2 = m_learner.counterCount(2);
    const bool useCounters = !manual && cc1 >= 1 && cc2 >= 1 &&
                             cc1 <= FS_COUNTER_MAX && cc2 <= FS_COUNTER_MAX;
    m_profile.counters[0] = useCounters ? m_learner.counters(1) : QVector<quint32>();
    m_profile.counters[1] = useCounters ? m_learner.counters(2) : QVector<quint32>();
    const int z1 = m_learner.zeroCount(1);
    const int z2 = m_learner.zeroCount(2);
    const bool useZeros = !manual && z1 >= 1 && z2 >= 1 && z1 <= FS_COUNTER_MAX && z2 <= FS_COUNTER_MAX;
    m_profile.zeros[0] = useZeros ? m_learner.zeros(1) : QVector<FsCandidate>();
    m_profile.zeros[1] = useZeros ? m_learner.zeros(2) : QVector<FsCandidate>();
    const int h1 = m_learner.healthCount(1);
    const int h2 = m_learner.healthCount(2);
    const bool useHealth = !manual && h1 >= 1 && h2 >= 1 && h1 <= FS_COUNTER_MAX && h2 <= FS_COUNTER_MAX;
    m_profile.health[0] = useHealth ? m_learner.health(1) : QVector<FsHealth>();
    m_profile.health[1] = useHealth ? m_learner.health(2) : QVector<FsHealth>();
    m_profile.hasRules = true;
    m_profile.learner = 15;
  }
  emit profileChanged();
  emit logMessage(manual ? "result not detectable: manual scoring"
                  : counterMode() ? QString("rules learned: round-win counters, %1 for P1 and %2 for P2")
                                      .arg(m_profile.counters[0].size()).arg(m_profile.counters[1].size())
                  : zeroMode() ? QString("rules learned: stock values, %1 for P1's win and %2 for P2's")
                                   .arg(m_profile.zeros[0].size()).arg(m_profile.zeros[1].size())
                  : healthMode() ? QString("rules learned: health, %1 values for P1 and %2 for P2")
                                     .arg(m_profile.health[0].size()).arg(m_profile.health[1].size())
                  : QString("rules learned"));
  enterPhase(Done, frame);
  if (botActive())
    return; /* the setup bot checks the result first */
  setStage(FsStagePlay, QString());
  emit setupFinished();
}

double FsGame::readHealth(const FsHealth &h)
{
  uchar bytes[4] = { 0, 0, 0, 0 };
  for (int i = 0; i < FsHealth::size(h.type); i++)
    if (!m_core->memory().readValue<quint8>(&bytes[i], h.addr + static_cast<quint32>(i)))
      return std::nan("");
  return FsHealth::read(bytes, h.type);
}

/* A console address (as derailleur and RetroAchievements write it) in the
 * core's own address space. Dolphin maps the console's addresses as they are
 * (0x80000000 MEM1, 0x90000000 MEM2). Mupen64Plus-Next and Flycast have no
 * memory map: QRetro reads their main RAM from 0, so the console's cached /
 * uncached segment bits are dropped (N64 0x80000000 / 0xA0000000, Dreamcast
 * 0x8C000000 / 0x0C000000 / 0xAC000000: 16 MB of RAM). */
quint32 FsGame::fixedAddress(quint32 addr) const
{
  if (m_rom.core == QLatin1String("mupen64plus"))
    return addr & 0x1FFFFFFFu;
  if (m_rom.core == QLatin1String("flycast"))
    return addr & 0x00FFFFFFu;
  /* PS1 (SwanStation): its 2 MB of RAM from 0. RetroAchievements writes
   * 0x000000-0x1FFFFF; the console's own addresses (GameShark) add the
   * 0x80000000 / 0xA0000000 segment bits. */
  if (m_rom.core == QLatin1String("swanstation"))
    return (addr & 0x1F000000u) == 0 ? (addr & 0x001FFFFFu) : addr;
  /* PS2 (LRPS2): the EE's 32 MB of RAM from 0, as RetroAchievements writes
   * it. PCSX2 patches and cheat codes use 0x20000000 / 0x30000000 too. */
  if (m_rom.core == QLatin1String("pcsx2"))
    return (addr & 0x0E000000u) == 0 ? (addr & 0x01FFFFFFu) : addr;
  return addr;
}

/* A 32-bit number at a console address, in the console's own byte order.
 * Dolphin marks its RAM big-endian, so QRetro already swaps it; Mupen64Plus
 * keeps RDRAM in host-order 32-bit words, so a whole word reads as is (only
 * smaller reads are "word-flipped", as derailleur's DrRetroN64 does); the
 * Dreamcast is little-endian like the PC. */
bool FsGame::readFixedU32(quint32 addr, quint32 *out)
{
  return m_core->memory().readValue<quint32>(out, fixedAddress(addr));
}

/* Dolphin's OnFrame patches for this disc (see FsFixed::Patch). Dolphin's
 * PatchEngine writes them once per frame; so does this, after each frame. The
 * disc's id is checked once it is in RAM, so a patch never touches another
 * region's disc. */
void FsGame::applyPatches(quint32 frame)
{
  if (m_rom.core != QLatin1String("dolphin"))
    return;
  for (const FsFixed::Patch &p : m_fixed.patches)
  {
    char id[7] = { 0, 0, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 6; i++)
      if (!m_core->memory().readValue<char>(&id[i], 0x80000000u + static_cast<quint32>(i)))
        return;
    if (QLatin1String(id) != p.gameId)
    {
      if (m_patchState == 0 && id[0] != 0)
      {
        m_patchState = -1;
        emit logMessage(QString("patch \"%1\" not used: it is for disc %2, this disc is %3")
                          .arg(p.name, p.gameId, QString::fromLatin1(id)));
      }
      continue;
    }
    bool ok = false;
    if (p.size == 4)
      ok = m_core->memory().writeValue<quint32>(p.value, p.addr);
    else if (p.size == 2)
      ok = m_core->memory().writeValue<quint16>(static_cast<quint16>(p.value), p.addr);
    else
      ok = m_core->memory().writeValue<quint8>(static_cast<quint8>(p.value), p.addr);
    if (m_patchState == 0 && ok)
    {
      m_patchState = 1;
      emit logMessage(QString("patch \"%1\" (Dolphin's own fix for disc %2) on from frame %3")
                        .arg(p.name, p.gameId).arg(frame));
    }
  }
}

bool FsGame::readFixed(const FsFixedValue &v, double *out)
{
  quint32 addr = v.addr;

  for (quint32 offset : v.follow)
  {
    quint32 ptr = 0;
    if (!readFixedU32(addr, &ptr) || ptr == 0)
      return false;
    addr = ptr + offset;
  }

  /* Real N64 addresses are read word-flipped; RetroAchievements ones are not */
  const bool n64 = m_rom.core == QLatin1String("mupen64plus") && !m_fixed.rawN64;
  const quint32 at = fixedAddress(addr);
  quint32 raw = 0;

  switch (FsFixedValue::size(v.type))
  {
  case 1:
  {
    quint8 b = 0;
    if (!m_core->memory().readValue<quint8>(&b, n64 ? (at ^ 3u) : at))
      return false;
    raw = b;
    break;
  }
  case 2:
  {
    quint16 h = 0;
    if (!m_core->memory().readValue<quint16>(&h, n64 ? (at ^ 2u) : at))
      return false;
    raw = h;
    break;
  }
  default:
    if (!m_core->memory().readValue<quint32>(&raw, at))
      return false;
    break;
  }
  if (v.mask)
    raw &= v.mask;

  switch (v.type)
  {
  case FsFixedValue::S8: *out = static_cast<qint8>(raw); break;
  case FsFixedValue::S16: *out = static_cast<qint16>(raw); break;
  case FsFixedValue::S32: *out = static_cast<qint32>(raw); break;
  case FsFixedValue::F32:
  {
    float f;
    std::memcpy(&f, &raw, sizeof(f));
    if (!std::isfinite(f))
      return false;
    *out = f;
    break;
  }
  default: *out = raw; break;
  }
  return true;
}

int FsGame::fixedLost(int player)
{
  /* Lost if every test of any one group is true; -1 if nothing was readable */
  int result = -1;

  for (int g = 0; g < m_fixed.lost[player - 1].size(); g++)
  {
    const int r = fixedGroupLost(player, g);
    if (r == 1)
      return 1;
    result = qMax(result, r);
  }
  return result;
}

int FsGame::fixedGroupLost(int player, int group)
{
  const QVector<FsFixedTest> &tests = m_fixed.lost[player - 1][group];

  for (int i = 0; i < tests.size(); i++)
  {
    const FsFixedTest &t = tests[i];
    double a = 0, b = t.number;
    if (!readFixed(t.value, &a) || (t.hasOther && !readFixed(t.other, &b)))
      return -1;
    if (t.op == FsFixedTest::Rises)
    {
      /* A counter: its value when this fight was first readable is the base.
       * If it goes down (a new match), that is the new base. */
      const int key = (player - 1) * 10000 + group * 100 + i;
      auto base = m_fixedBase.find(key);
      if (base == m_fixedBase.end() || a < *base)
      {
        m_fixedBase[key] = a;
        return 0;
      }
      if (!(a > *base))
        return 0;
      continue;
    }
    if (t.op == FsFixedTest::In ? !t.numbers.contains(a) : !FsFixedTest::compare(a, t.op, b))
      return 0;
  }
  return 1;
}

/* The game file's extra values (round, damage...), for mixup.log */
QString FsGame::fixedShow()
{
  QString out;

  for (int i = 0; i < m_fixed.show.size(); i++)
  {
    double v = 0;
    out += QString("; %1 %2").arg(m_fixed.showNames.value(i))
                             .arg(readFixed(m_fixed.show[i], &v) ? QString::number(v) : QString("?"));
  }
  return out;
}

/* What the fixed addresses read now, for mixup.log */
QString FsGame::fixedDescribe(int player)
{
  QStringList parts;

  for (const QVector<FsFixedTest> &group : m_fixed.lost[player - 1])
  for (const FsFixedTest &t : group)
  {
    double a = 0, b = t.number;
    const bool okA = readFixed(t.value, &a);
    const bool okB = !t.hasOther || readFixed(t.other, &b);
    parts << QString("%1%2").arg(okA ? QString::number(a) : QString("?"))
                            .arg(t.hasOther ? QString(" vs %1").arg(okB ? QString::number(b) : QString("?"))
                                            : QString());
  }
  return parts.join(", ");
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

/* Character select has been reached: hand the game over to the players */
void FsGame::handOver(quint32 frame)
{
  QFile::remove(statePath() + ".loading"); /* the checkpoint loaded and the game runs */
  emit logMessage(QString("ready at frame %1 after %2 ms")
    .arg(frame).arg(m_bootTimer.elapsed()));
  releaseInput(m_core->input()->joypads());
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
}

/* Forgets values that were seen "true" at a moment no round could have ended */
void FsGame::dropCandidates(const QVector<FsCandidate> &drop)
{
  std::lock_guard<std::mutex> lock(m_profileLock);
  QSet<quint64> bad;
  bool changed = false;

  for (const FsCandidate &d : drop)
    bad.insert((static_cast<quint64>(d.addr) << 8) | d.value);

  for (int r = 0; r < 2; r++)
  {
    QVector<FsCandidate> kept;

    for (const FsCandidate &c : m_profile.rules[r])
      if (!bad.contains((static_cast<quint64>(c.addr) << 8) | c.value))
        kept.append(c);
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

/* The player says "player X won this round" while the result is showing,
 * because the program missed it or credited the wrong player. Apply the same
 * test the learner uses to the saved rules:
 *  - the winner's values must all be true at that player's win, so the ones
 *    that are false right now are dropped;
 *  - the other player's values must all be false at this player's win, so the
 *    ones that are true right now are dropped.
 * Every correction makes the rules smaller and more exact. */
void FsGame::teach(int player)
{
  if (fixedMode())
  {
    /* Fixed addresses aren't learned: just record what they read, so a wrong
     * address can be found from mixup.log */
    emit logMessage(QString("F%1 pressed: P1 %2, P2 %3 (fixed addresses; nothing to relearn)")
      .arg(player == 1 ? 5 : 6).arg(fixedDescribe(1), fixedDescribe(2)));
    return;
  }
  const int win = player - 1;
  const int lose = 1 - win;
  const QVector<FsCandidate> winTrue = trueNow(win);
  const QVector<FsCandidate> loseTrue = trueNow(lose);
  int before[2];
  int after[2];
  bool relearn = false;

  {
    std::lock_guard<std::mutex> lock(m_profileLock);

    before[0] = m_profile.rules[0].size();
    before[1] = m_profile.rules[1].size();

    /* Health: the loser's must have run out at this result */
    if (healthMode())
    {
      QVector<FsHealth> kept;
      for (const FsHealth &h : m_profile.health[lose])
      {
        const double v = readHealth(h);
        if (v == v && FsHealth::empty(v, h.type))
          kept.append(h);
      }
      if (kept.isEmpty())
      {
        m_profile.health[0].clear();
        m_profile.health[1].clear();
        emit logMessage("correction: the health values didn't match this result; "
                        "using the learned values instead");
      }
      else
        m_profile.health[lose] = kept;
    }

    /* Health / stocks: the loser's values must read 0 at this result */
    if (zeroMode())
    {
      QVector<FsCandidate> kept;
      for (const FsCandidate &c : m_profile.zeros[win])
      {
        quint8 v = 0;
        if (m_core->memory().readValue<quint8>(&v, c.addr) && v == c.value)
          kept.append(c);
      }
      if (kept.isEmpty())
      {
        m_profile.zeros[0].clear();
        m_profile.zeros[1].clear();
        emit logMessage("correction: the health / stock values didn't match this result; "
                        "using the learned values instead");
      }
      else
        m_profile.zeros[win] = kept;
    }

    /* Only trust the press if some of the winner's rule reads true: a press
     * long after the result screen would otherwise wipe out a good rule. */
    if (winTrue.size() >= 2 && winTrue.size() < m_profile.rules[win].size())
      m_profile.rules[win] = winTrue;

    /* The winner's rule isn't lit at all while the result is showing: the
     * learned values belong to something else. Twice in a row means the rule
     * is wrong, so the game learns who wins again the next time it comes up
     * (the recorded menu steps are kept). */
    if (winTrue.size() >= 2 || winTrue.size() == m_profile.rules[win].size())
      m_profile.misses = 0;
    else if (++m_profile.misses >= FS_TEACH_MISSES)
    {
      m_profile.misses = 0;
      m_profile.hasRules = false;
      m_profile.rules[0].clear();
      m_profile.rules[1].clear();
    m_profile.counters[0].clear();
    m_profile.counters[1].clear();
    m_profile.zeros[0].clear();
    m_profile.zeros[1].clear();
    m_profile.health[0].clear();
    m_profile.health[1].clear();
      relearn = true;
    }

    if (!loseTrue.isEmpty() && loseTrue.size() < m_profile.rules[lose].size())
    {
      QSet<quint64> bad;
      QVector<FsCandidate> kept;

      for (const FsCandidate &c : loseTrue)
        bad.insert((static_cast<quint64>(c.addr) << 8) | c.value);
      for (const FsCandidate &c : m_profile.rules[lose])
        if (!bad.contains((static_cast<quint64>(c.addr) << 8) | c.value))
          kept.append(c);
      m_profile.rules[lose] = kept;
    }

    after[0] = m_profile.rules[0].size();
    after[1] = m_profile.rules[1].size();
  }
  emit profileChanged();
  if (relearn)
  {
    emit logMessage(QString("correction: player %1's rule was not lit at %2 presses in a row: "
                            "this game will learn who wins again next time").arg(player).arg(FS_TEACH_MISSES));
    return;
  }
  emit logMessage(QString("correction context: P1 %1 of %2 flipped, P2 %3 of %4 flipped")
    .arg(m_lastHits[0]).arg(m_eligible[0]).arg(m_lastHits[1]).arg(m_eligible[1]));
  emit logMessage(QString("correction: player %1 won. P1 rule %2 -> %3 values (%4 true), "
                          "P2 rule %5 -> %6 values (%7 true)")
    .arg(player)
    .arg(before[0]).arg(after[0]).arg(win == 0 ? winTrue.size() : loseTrue.size())
    .arg(before[1]).arg(after[1]).arg(win == 1 ? winTrue.size() : loseTrue.size()));
}

/* ---------------------------------------------------------------- frame */

/* Timing thread, start of every emulated frame */
/* A result for the learner (F5 / F6, or the setup bot): learn from it, then
 * decide whether learning is done */
void FsGame::applyLabel(int label, quint32 frame, const FsSnapshot *snapshot)
{
  const int ignoredBefore = m_learner.ignored();

  m_learnerBefore = m_learner;
  m_hasBefore = true;
  takeLabeled(label, frame, snapshot);

  const int w1 = m_learner.samples(FsLearner::P1Win);
  const int w2 = m_learner.samples(FsLearner::P2Win);
  const int c1 = m_learner.candidateCount(1);
  const int c2 = m_learner.candidateCount(2);

  /* The results contradict each other: almost always a button pressed for the
   * wrong player. Start the winner learning over rather than learn nonsense. */
  /* Only when the counters and the health values have nothing left either:
   * stock games often leave the old-style values with nothing in common */
  const bool newAlive = (m_learner.counterCount(1) > 0 && m_learner.counterCount(2) > 0) ||
                        (m_learner.zeroCount(1) > 0 && m_learner.zeroCount(2) > 0) ||
                        (m_learner.healthCount(1) > 0 && m_learner.healthCount(2) > 0);
  if ((c1 == 0 || c2 == 0) && !newAlive)
  {
    m_learner.reset();
    m_pending.clear();
  clearFlipWatch();
    m_noSampleUntil = frame + 120;
    emit logMessage("learn: results disagreed, starting over");
    setStage(FsStageLearn,
      QString("SETUP 2 of 2 - The rounds you reported didn't agree with each other (was a "
              "button pressed for the wrong player?).  Starting the winner learning over.\n"
              "Play another round and press F5 if Player 1 won or F6 if Player 2 won, the "
              "moment the result shows."));
    return;
  }

  if (m_learner.ignored() > ignoredBefore)
    emit logMessage("learn: that result disagreed with every earlier round, so it was left out "
                    "(pressed late, or for the wrong player?)");

  /* Small enough after the minimum rounds. (Finishing at up to 200 values
   * left Digimon with rules that were mostly wrong; one odd round no longer
   * wipes the learning out, so it can take the extra rounds.) */
  const bool narrowEnough = c1 >= 0 && c2 >= 0 && c1 <= FS_RULE_MAX && c2 <= FS_RULE_MAX;
  /* Some games keep many values that all say "this player won" (a rule that is
   * big but still consistent). With enough rounds seen, a big rule is fine: the
   * detector needs a large share of it to be true at once. */
  const bool bigEnough = c1 >= 0 && c2 >= 0 && c1 <= FS_RULE_BIG && c2 <= FS_RULE_BIG &&
                         w1 >= FS_WINS_BIG && w2 >= FS_WINS_BIG;

  /* A small set of round-win counters is the surest sign of all */
  const int cc1 = m_learner.counterCount(1);
  const int cc2 = m_learner.counterCount(2);
  const bool countersFound = cc1 >= 1 && cc2 >= 1 && cc1 <= FS_COUNTER_MAX && cc2 <= FS_COUNTER_MAX &&
                             w1 >= FS_WINS_MIN && w2 >= FS_WINS_MIN;
  const int z1 = m_learner.zeroCount(1);
  const int z2 = m_learner.zeroCount(2);
  const bool zerosFound = z1 >= 1 && z2 >= 1 && z1 <= FS_COUNTER_MAX && z2 <= FS_COUNTER_MAX &&
                          w1 >= FS_WINS_MIN && w2 >= FS_WINS_MIN;
  const int h1 = m_learner.healthCount(1);
  const int h2 = m_learner.healthCount(2);
  const bool healthFound = h1 >= 1 && h2 >= 1 && h1 <= FS_COUNTER_MAX && h2 <= FS_COUNTER_MAX &&
                           w1 >= FS_WINS_MIN && w2 >= FS_WINS_MIN;

  /* Counters or health values that are still narrowing down are worth a few
   * more rounds: the learned values alone have been unreliable */
  const bool stillNarrowing = (cc1 > 0 && cc2 > 0) || (z1 > 0 && z2 > 0) || (h1 > 0 && h2 > 0);
  /* Counted with the results the old values left out, so this can't stall */
  const int r1 = m_learner.reported(FsLearner::P1Win);
  const int r2 = m_learner.reported(FsLearner::P2Win);
  const bool waitForThem = stillNarrowing && (r1 < FS_WINS_BIG || r2 < FS_WINS_BIG);

  /* Health from the guided steps counts first. In a stock game it comes back
   * after every lost stock, which rules it out, and the stock values take over.
   * The others wait while health is still narrowing down. */
  const bool healthAlive = h1 > 0 && h2 > 0;
  const bool zerosAlive = z1 > 0 && z2 > 0;
  const bool seenEnough = r1 >= FS_WINS_BIG && r2 >= FS_WINS_BIG;
  if (healthFound || (zerosFound && (!healthAlive || seenEnough)) ||
      (countersFound && ((!healthAlive && !zerosAlive) || seenEnough)) ||
      (!waitForThem && m_learner.complete(FS_WINS_MIN) && (narrowEnough || bigEnough)))
  {
    finishLearning(false, frame);
    return;
  }
  if (r1 >= FS_WINS_GIVEUP && r2 >= FS_WINS_GIVEUP)
  {
    finishLearning(true, frame);
    return;
  }
  learnStatus();
  return;
}

void FsGame::onFrame()
{
  int phase = m_phase.load();

  if (phase == Idle || !m_core)
    return;

  const quint32 frame = m_frame++;
  QRetroInputJoypad *pads = m_core->input()->joypads();

  if (m_wiiPortDevice)
    applyWiiPorts();

  /* A processor core each for the busy threads of Dolphin (two) and LRPS2
   * (three). They start during the first frames, so look about once a second. */
  const bool dolphinCore = m_rom.core == QLatin1String("dolphin");
  if ((dolphinCore || m_rom.core == QLatin1String("pcsx2")) && frame % 60 == 30)
  {
    const QString placed = fs_place_threads(dolphinCore);
    if (!placed.isEmpty())
      emit logMessage(placed);
  }

  /* Test mode, F4: change the emulated processor's speed in the middle of a
   * fight, so one fight compares speeds. The core reads the option at the
   * start of its next frame (retro_run, "dolphin_cpu_clock_rate" ->
   * Config::MAIN_OVERCLOCK) and Dolphin's timing picks it up from its next
   * event (CoreTimingManager::RefreshConfig). The speed reading starts over,
   * so no reading mixes two speeds. */
  if (const int clock = m_cpuClockRequested.exchange(0))
  {
    if (isDolphin() && clock != m_cpuClock)
    {
      m_cpuClock = clock;
      m_core->options()->setOptionValue("dolphin_cpu_clock_rate",
                                        QString::number(clock / 100.0, 'f', 2).toUtf8().constData());
      m_speedFrame = 0;
      emit logMessage(QString("dolphin: emulated processor speed set to %1% (test mode, F4)").arg(clock));
    }
  }

  /* LRPS2 and SwanStation make their RAM while the game boots (LRPS2 on its
   * own thread), after QRetro first asks where it is: ask again */
  if ((m_rom.core == QLatin1String("pcsx2") || m_rom.core == QLatin1String("swanstation")) &&
      (frame < 600 || frame % 60 == 0))
    m_core->refreshMemoryData();

  if (!m_fixed.patches.isEmpty())
    applyPatches(frame);
  if (m_fixed.traceSeconds > 0 && phase == Playing && frame % static_cast<quint32>(60 * m_fixed.traceSeconds) == 0)
    emit logMessage(QString("trace at frame %1%2").arg(frame).arg(fixedShow()));

  /* First frame: tell the player what to do, or start the replay */
  if (frame == 0)
  {
    if (phase == Recording)
    {
      if (m_keepCheckpoint)
        setStage(FsStageRecord,
          QString("%1's quick start didn't load this time, so the game starts from the beginning.  "
                  "Get through the menus to the CHARACTER SELECT screen of a 2-player Versus match, "
                  "then press F9 (or click the button).  The quick start is kept for next time.").arg(m_rom.name));
      else if (m_profile.hasMacro && m_profile.hasRules)
        setStage(FsStageRecord,
          QString("QUICK START - %1 needs its quick start saved again.  Get through the "
                  "menus to the CHARACTER SELECT screen of a 2-player Versus match, then "
                  "press F9 (or click the button).  It starts right there from now on.").arg(m_rom.name));
      else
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

      if (m_restoreState)
      {
        m_phase = Restoring;
        phase = Restoring;
        m_core->setFastForwarding(true);
      }
    }
  }

  /* Real emulation speed, every 10 seconds of normal-speed play, for mixup.log.
   * Full speed is about 60 frames per second for these games. */
  if (phase == Recording || phase == Learning || phase == Playing || phase == Done)
  {
    /* The threads report asked for below, some frames later */
    const QString load = fs_thread_load_take();
    if (!load.isEmpty())
      emit logMessage("speed: " + load);

    if (m_speedFrame == 0 || !m_speedTimer.isValid())
    {
      m_speedTimer.start();
      fs_thread_load_ask(true);
      m_core->takeHitches(); /* start from nothing: loading doesn't count */
      m_core->takePictureTimes();
      m_speedFrame = frame ? frame : 1;
    }
    else if (m_speedTimer.elapsed() >= 10000)
    {
      const double fps = (frame - m_speedFrame) * 1000.0 / m_speedTimer.elapsed();
      if (m_core->fastForwarding())
        emit logMessage(QString("speed: %1 frames per second, fast-forward at %2x normal speed")
          .arg(fps, 0, 'f', 1).arg(fps / 60.0, 0, 'f', 1));
      else
      {
        /* Where each frame's time went: the emulator's own work, and showing
         * the picture. At 60 fps a frame has 16.7 ms. */
        double runMs = 0, presentMs = 0;
        unsigned frames = 0;
        m_core->takeFrameTimes(&runMs, &presentMs, &frames);
        const int coreLogs = m_coreLogCount.exchange(0);
        /* How evenly new pictures came: 60 a second can still be uneven */
        const QRetro::PictureTimes pictures = m_core->takePictureTimes();
        const QString spread = !pictures.count ? QString()
          : QString("; new pictures every %1 ms on average, the middle 90% between %2 and %3 ms, longest %4 ms (%5 pictures)")
              .arg(pictures.averageMs, 0, 'f', 2).arg(pictures.p5Ms, 0, 'f', 1).arg(pictures.p95Ms, 0, 'f', 1)
              .arg(pictures.longestMs, 0, 'f', 1).arg(pictures.count);
        emit logMessage(QString("speed: %1 frames per second (per frame: emulator %2 ms, showing the picture %3 ms)%4%5%6")
                          .arg(fps, 0, 'f', 1).arg(runMs, 0, 'f', 1).arg(presentMs, 0, 'f', 1)
                          .arg(isDolphin() ? QString("; emulated processor %1%").arg(m_cpuClock) : QString())
                          .arg(coreLogs > 100 ? QString("; the emulator sent %1 log messages").arg(coreLogs) : QString())
                          .arg(spread));
        if (isDolphin() && m_core->coreErrors() > m_coreErrorsTold)
        {
          m_coreErrorsTold = m_core->coreErrors();
          emit logMessage(QString("dolphin error: %1 errors since the start (only the first %2 are shown)")
                            .arg(m_coreErrorsTold.load()).arg(unsigned(QRetro::CORE_ERRORS_SHOWN)));
        }
        /* Single late frames, which the average above hides. Collected in
         * memory and written here, once per 10 seconds. */
        const QRetro::Hitches late = m_core->takeHitches();
        if (late.count || late.shaders)
        {
          const QTime clock = QTime::currentTime();
          QStringList parts;
          for (unsigned i = 0; i < qMin<unsigned>(late.count, QRetro::HITCH_KEEP); i++)
          {
            const QRetro::Hitch &h = late.kept[i];
            parts << QString("%1 %2 ms (emulator %3, picture %4%5)")
                       .arg(clock.addMSecs(-static_cast<int>((late.nowNs - h.endNs) / 1000000)).toString("hh:mm:ss.zzz"))
                       .arg(h.gapMs, 0, 'f', 1).arg(h.runMs, 0, 'f', 1).arg(h.presentMs, 0, 'f', 1)
                       .arg(h.shaders ? QString(", %1 shaders built in %2 ms").arg(h.shaders).arg(h.shaderMs, 0, 'f', 1)
                                      : QString());
          }
          if (late.count > QRetro::HITCH_KEEP)
            parts << QString("and %1 shorter ones").arg(late.count - QRetro::HITCH_KEEP);
          emit logMessage(QString("hitches: %1 frames over %2 ms, %3 of them while building shaders; longest %4 ms; %5 shaders built in all, %6 more in the background%7")
                            .arg(late.count).arg(m_core->hitchMs()).arg(late.withShaders)
                            .arg(late.longestMs, 0, 'f', 1).arg(late.shaders).arg(late.background)
                            .arg(parts.isEmpty() ? QString() : ": " + parts.join("; ")));
        }
        /* Which thread is the bottleneck when a Dolphin game is slow: Dolphin's
         * "CPU thread" near 100% means the emulated processor is the limit,
         * Mix-Up's emulator loop near 100% (with the CPU thread lower) means
         * the graphics are. */
        if (m_rom.core == QLatin1String("dolphin") || m_rom.core == QLatin1String("pcsx2"))
          fs_thread_load_ask();
      }

      /* A Dolphin game that stays below full speed while it is played gets
       * dual core from its next launch, the same switch the setup bot makes
       * (FsBot, FS_BOT_SLOW_FPS) and the one Clash of Ninja uses. Three slow
       * readings in a row (30 seconds), so a short dip while Dolphin builds a
       * new stage's shaders doesn't count. */
      if (m_rom.core == QLatin1String("dolphin") && (phase == Playing || phase == Done) &&
          !m_core->fastForwarding() && !m_profile.dualCore && !m_fixed.singleCore)
      {
        m_slowReadings = fps < 57.0 ? m_slowReadings + 1 : 0;
        if (m_slowReadings >= 3)
        {
          {
            std::lock_guard<std::mutex> lock(m_profileLock);
            m_profile.dualCore = true;
            m_profile.save(m_rom.profilePath);
          }
          emit profileChanged();
          emit logMessage("speed: below full speed for 30 seconds, so dual core is on for this "
                          "game from its next launch");
        }
      }
      m_speedTimer.restart();
      m_speedFrame = frame;
    }
  }
  else
    m_speedFrame = 0;

  snapshotFrame(phase, frame);

  /* A correction from the player while the round result is showing */
  if (const int teachPlayer = m_teachRequested.exchange(0))
  {
    if ((phase == Playing || phase == Done) && !m_profile.manualScoring && m_profile.hasRules)
      teach(teachPlayer);
  }

  /* The core changes its screen size while booting; ask the window to refit */
  if ((frame == 30 || frame == 150) && (phase == Recording || phase == Learning))
    emit playable();

  /* The setup bot plays */
  if (botActive() && (phase == Learning || phase == Playing || phase == Done))
  {
    if (botFrame(pads, frame))
      return;
    phase = m_phase.load();
  }

  switch (phase)
  {
  case Recording:
  {
    recordInput(pads, frame);

    if (m_macroDoneRequested.exchange(false))
    {
      if (m_keepCheckpoint)
      {
        /* The checkpoint and its menu steps are still good: just play on */
        emit logMessage(QString("character select reached by hand at frame %1; the saved checkpoint is unchanged")
                          .arg(frame));
        setStage(FsStagePlay, QString());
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
      if (checkpointsEnabled())
        QMetaObject::invokeMethod(this, &FsGame::saveCheckpoint, Qt::QueuedConnection);
      /* Who wins is already known for this game (only its menu steps had to be
       * recorded again): the setup is finished, so say so and move on, instead
       * of leaving the "press F9" bar up as if nothing happened */
      if (m_profile.hasRules)
      {
        emit logMessage("setup finished: who-wins rules were already learned");
        setStage(FsStagePlay, QString());
        emit setupFinished();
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
      handOver(frame);
      if (checkpointsEnabled())
        QMetaObject::invokeMethod(this, &FsGame::saveCheckpoint, Qt::QueuedConnection);
      return;
    }
    break;
  }

  case Restoring:
  {
    if (frame == m_restoreAt)
    {
      if (m_restoreAtSet)
        m_core->pause(); /* a test: not one frame more until it has loaded */
      QMetaObject::invokeMethod(this, &FsGame::restoreState, Qt::QueuedConnection);
    }

    const int result = m_stateResult.load();

    if (result > 0)
    {
      /* A random stretch of idle frames, so the game's own randomness differs each time */
      m_warmupStart = frame;
      m_warmupEnd = frame + FS_WARMUP_MIN + QRandomGenerator::global()->bounded(FS_WARMUP_RANGE);
      emit logMessage(QString("checkpoint loaded at frame %1 (%2 ms), idling %3 frames")
        .arg(frame).arg(m_bootTimer.elapsed()).arg(m_warmupEnd - frame));
      m_phase = Warmup;
    }
    else if (result < 0)
    {
      if (++m_restoreTries < 3)
      {
        m_stateResult = 0;
        m_restoreAt = frame + 60;
      }
      else
      {
        m_phase = Idle;
        QMetaObject::invokeMethod(this, &FsGame::fallbackBoot, Qt::QueuedConnection);
      }
    }
    return;
  }

  case Warmup:
  {
    releaseInput(pads);
    if (frame % 30 == 0)
      emit replayProgress(50 + static_cast<int>(50.0 * (frame - m_warmupStart) /
                                                qMax<quint32>(1, m_warmupEnd - m_warmupStart)));
    if (frame >= m_warmupEnd)
      handOver(frame);
    return;
  }

  case Learning:
  {
    if (m_guideStep >= 0)
    {
      guideFrame(frame);
      return;
    }
    watchFlips(frame);
    watchHealth(frame);

    if (m_undoRequested.exchange(false) && m_hasBefore)
    {
      m_hpEmptied[0].clear();
      m_hpEmptied[1].clear();
      m_hpFull[0].clear();
      m_hpFull[1].clear();
      m_hpTwice[0].clear();
      m_hpTwice[1].clear();
      /* "I pressed the wrong one": go back to before the last answer */
      m_learner = m_learnerBefore;
      m_hasBefore = false;
      m_pending.clear();
  clearFlipWatch();
      m_noSampleUntil = frame + 120;
      emit logMessage("learn: last answer undone");
      learnStatus();
      return;
    }

    const int label = m_labelRequested.exchange(0);

    if (label)
    {
      applyLabel(label, frame, nullptr);
      return;
    }
    break;
  }

  case Playing:
  {
    if (m_profile.manualScoring)
      return; /* the player scores each round with F5 / F6 */

    if (fixedMode() && m_pruneRequested.exchange(false))
    {
      emit logMessage(QString("F10 pressed (switched too early): P1 %1, P2 %2 (fixed addresses)")
        .arg(fixedDescribe(1), fixedDescribe(2)));
      m_streak[0] = m_streak[1] = 0;
      m_playStart = frame;
      return;
    }

    if (m_pruneRequested.exchange(false))
    {
      /* "That switched too early": forget the values that were true just now */
      std::lock_guard<std::mutex> lock(m_profileLock);

      if (healthMode())
      {
        /* Health values that read empty at a false alarm aren't health */
        for (int r = 0; r < 2; r++)
        {
          QVector<FsHealth> kept;
          for (const FsHealth &h : m_profile.health[r])
          {
            const double v = readHealth(h);
            if (!(v == v && FsHealth::empty(v, h.type)))
              kept.append(h);
          }
          m_profile.health[r] = kept;
        }
        if (!healthMode())
        {
          m_profile.health[0].clear();
          m_profile.health[1].clear();
          emit logMessage("F10: the health values were wrong; using the learned values instead");
        }
        else
          emit logMessage(QString("F10: health values now %1 for P1, %2 for P2")
            .arg(m_profile.health[0].size()).arg(m_profile.health[1].size()));
        m_streak[0] = m_streak[1] = 0;
        m_playStart = frame;
        emit profileChanged();
        return;
      }
      if (zeroMode())
      {
        /* Values at 0 at a false alarm aren't health or stocks running out */
        for (int r = 0; r < 2; r++)
        {
          QVector<FsCandidate> kept;
          for (const FsCandidate &c : m_profile.zeros[r])
          {
            quint8 v = 0;
            if (!(m_core->memory().readValue<quint8>(&v, c.addr) && v == c.value))
              kept.append(c);
          }
          m_profile.zeros[r] = kept;
        }
        if (!zeroMode())
        {
          m_profile.zeros[0].clear();
          m_profile.zeros[1].clear();
          emit logMessage("F10: the health / stock values were wrong; using the learned values instead");
        }
        else
          emit logMessage(QString("F10: health / stock values now %1 for P1's win, %2 for P2's")
            .arg(m_profile.zeros[0].size()).arg(m_profile.zeros[1].size()));
        m_streak[0] = m_streak[1] = 0;
        m_playStart = frame;
        emit profileChanged();
        return;
      }
      if (counterMode())
      {
        /* Counters that went up at a false alarm aren't round-win counters */
        for (int r = 0; r < 2; r++)
        {
          QVector<quint32> kept;
          for (quint32 addr : m_profile.counters[r])
            if (!m_ctrHit.contains(addr))
              kept.append(addr);
          m_profile.counters[r] = kept;
        }
        if (!counterMode())
        {
          m_profile.counters[0].clear();
          m_profile.counters[1].clear();
          emit logMessage("F10: the round-win counters were wrong; using the learned values instead");
        }
        else
          emit logMessage(QString("F10: round-win counters now %1 for P1, %2 for P2")
            .arg(m_profile.counters[0].size()).arg(m_profile.counters[1].size()));
        m_ctrHit.clear();
        m_streak[0] = m_streak[1] = 0;
        m_playStart = frame;
        emit profileChanged();
        return;
      }

      bool wholeRule = false;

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
        else if (!m_profile.rules[r].isEmpty())
          wholeRule = true;
      }
      /* Every learned value of a rule was lit at the false alarm (Digimon Rumble
       * Arena 2 at a lost stock): nothing in it tells a win apart, so the game
       * learns who wins again the next time it comes up. */
      if (wholeRule)
      {
        m_profile.hasRules = false;
        m_profile.rules[0].clear();
        m_profile.rules[1].clear();
    m_profile.counters[0].clear();
    m_profile.counters[1].clear();
    m_profile.zeros[0].clear();
    m_profile.zeros[1].clear();
    m_profile.health[0].clear();
    m_profile.health[1].clear();
        m_profile.misses = 0;
        emit logMessage("F10: the whole learned rule was lit at that false alarm, so this game "
                        "will learn who wins again next time");
        emit profileChanged();
        return; /* nothing can fire now: score this match with F5 / F6 */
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
    /* The first 15 s (character select, loading, the start of the fight) can't
     * be a round end: nothing fires then. The readings still count, so a value
     * that is on now can only fire after it has gone off and on again, and the
     * detector arms itself during this time. A fast round that ends just after
     * it can still be caught. Nothing is forgotten here, because many games keep
     * the last result set until the next one (Digimon Rumble Arena 2 does). */
    const bool guard = frame - m_playStart < FS_FIGHT_GUARD;
    m_liveWait = guard ? static_cast<int>((FS_FIGHT_GUARD - (frame - m_playStart)) / 60 + 1) : 0;

    /* Fixed addresses (built-in game file): a player won when the other one
     * has lost (KO flag set, health gone...) and they haven't. The loser must
     * have been seen still in the fight first, so a flag left over from the
     * last round (or read in a menu) never counts. */
    if (fixedMode())
    {
      const int lost[2] = { fixedLost(1), fixedLost(2) };

      for (int r = 0; r < 2; r++)
      {
        if (lost[r] == 0)
          m_fixedAlive[r] = true;
        if (lost[r] != m_fixedLast[r])
        {
          m_fixedLast[r] = lost[r];
          if (m_fixedLogs < 40)
          {
            m_fixedLogs++;
            emit logMessage(QString("fixed: P%1 %2 at frame %3: %4%5")
              .arg(r + 1)
              .arg(lost[r] == 1 ? "lost" : lost[r] == 0 ? "still in" : "not readable (menu or loading)")
              .arg(frame).arg(fixedDescribe(r + 1), fixedShow()));
          }
        }
      }
      for (int r = 0; r < 2; r++)
      {
        m_liveLost[r] = lost[r];
        m_liveSeen[r] = m_fixedAlive[r];
      }

      bool active[2];
      for (int r = 0; r < 2; r++)
      {
        const int loser = 1 - r;
        active[r] = !guard && lost[loser] == 1 && m_fixedAlive[loser] && lost[r] == 0;
      }
      for (int r = 0; r < 2; r++)
        m_streak[r] = active[r] ? m_streak[r] + 1 : 0;
      /* A game file can ask for the result to hold longer ("hold_seconds") */
      const int hold = m_fixed.holdFrames > 0 ? m_fixed.holdFrames : FS_STREAK_FRAMES;
      /* A drawn round ("draw_restarts"): both counters went up. Nobody won, and
       * the next round counts from the new values. */
      if (m_fixed.drawRestarts)
      {
        m_fixedDraw = lost[0] == 1 && lost[1] == 1 ? m_fixedDraw + 1 : 0;
        if (m_fixedDraw >= hold)
        {
          emit logMessage(QString("fixed: drawn round at frame %1, nobody won%2").arg(frame).arg(fixedShow()));
          m_fixedBase.clear();
          m_fixedDraw = 0;
        }
      }
      if (m_streak[0] >= hold || m_streak[1] >= hold)
      {
        const int winner = m_streak[0] >= hold ? 1 : 2;

        emit logMessage(QString("detected: player %1 won (fixed addresses: P1 %2, P2 %3%4)")
          .arg(winner).arg(fixedDescribe(1), fixedDescribe(2), fixedShow()));
        if (m_fixed.snapshots)
        {
          /* Keep the memory at this result too (see FsFixed::snapshots) */
          m_snapRequested = winner;
          snapshotFrame(Playing, frame);
        }
        enterPhase(Done, frame);
        reportWinner(winner);
      }
      return;
    }

    /* Health / stocks: a player won when most of the other player's health
     * values have dropped to 0 this fight, and not most of their own */
    if (zeroMode())
    {
      int zeroHits[2] = { 0, 0 };

      for (int r = 0; r < 2; r++)
        for (const FsCandidate &c : m_profile.zeros[r])
        {
          quint8 v = 0;
          if (!m_core->memory().readValue<quint8>(&v, c.addr))
            continue;
          if (v != c.value)
            m_zeroSeen.insert(c.addr);
          else if (m_zeroSeen.contains(c.addr))
            zeroHits[r]++;
        }

      bool active[2];
      for (int r = 0; r < 2; r++)
        active[r] = !guard &&
                    zeroHits[r] >= qMax(1, (m_profile.zeros[r].size() + 1) / 2) &&
                    zeroHits[1 - r] < qMax(1, (m_profile.zeros[1 - r].size() + 1) / 2);
      m_lastHits[0] = zeroHits[0];
      m_lastHits[1] = zeroHits[1];
      m_eligible[0] = m_profile.zeros[0].size();
      m_eligible[1] = m_profile.zeros[1].size();

      for (int r = 0; r < 2; r++)
        m_streak[r] = active[r] ? m_streak[r] + 1 : 0;
      if (m_streak[0] >= FS_STREAK_FRAMES || m_streak[1] >= FS_STREAK_FRAMES)
      {
        const int winner = m_streak[0] >= FS_STREAK_FRAMES ? 1 : 2;

        emit logMessage(QString("detected: player %1 won (the other player's health / stocks ran out: "
                                "%2 of %3 for P1's win, %4 of %5 for P2's)")
          .arg(winner).arg(zeroHits[0]).arg(m_profile.zeros[0].size())
          .arg(zeroHits[1]).arg(m_profile.zeros[1].size()));
        enterPhase(Done, frame);
        reportWinner(winner);
      }
      return;
    }

    /* Health: a player won when most of the other player's health values have
     * run out this fight, and not most of their own */
    if (healthMode())
    {
      int out[2] = { 0, 0 }; /* [r] = how many of player r's health values are empty */

      for (int r = 0; r < 2; r++)
        for (const FsHealth &h : m_profile.health[r])
        {
          const double v = readHealth(h);
          if (v != v)
            continue;
          if (!FsHealth::empty(v, h.type))
            m_hpSeen.insert(h.addr);
          else if (m_hpSeen.contains(h.addr))
            out[r]++;
        }

      bool active[2];
      for (int r = 0; r < 2; r++)
      {
        const int loser = 1 - r;
        active[r] = !guard &&
                    out[loser] >= qMax(1, (m_profile.health[loser].size() + 1) / 2) &&
                    out[r] < qMax(1, (m_profile.health[r].size() + 1) / 2);
      }
      m_lastHits[0] = out[1];
      m_lastHits[1] = out[0];
      m_eligible[0] = m_profile.health[1].size();
      m_eligible[1] = m_profile.health[0].size();

      for (int r = 0; r < 2; r++)
        m_streak[r] = active[r] ? m_streak[r] + 1 : 0;
      if (m_streak[0] >= FS_STREAK_FRAMES || m_streak[1] >= FS_STREAK_FRAMES)
      {
        const int winner = m_streak[0] >= FS_STREAK_FRAMES ? 1 : 2;

        emit logMessage(QString("detected: player %1 won (health ran out: P1 %2 of %3 values empty, "
                                "P2 %4 of %5)")
          .arg(winner).arg(out[0]).arg(m_profile.health[0].size())
          .arg(out[1]).arg(m_profile.health[1].size()));
        enterPhase(Done, frame);
        reportWinner(winner);
      }
      return;
    }

    /* Round-win counters: a player won when most of their counters went up by
     * one and none of the other player's did */
    if (counterMode())
    {
      int ctrHits[2] = { 0, 0 };

      for (int r = 0; r < 2; r++)
        for (quint32 addr : m_profile.counters[r])
        {
          quint8 v = 0;
          if (!m_core->memory().readValue<quint8>(&v, addr))
            continue;
          const auto prev = m_ctrPrev.constFind(addr);
          if (prev != m_ctrPrev.constEnd() && *prev != v)
          {
            /* Up by one is a round won; anything else (a new match) starts over */
            if (!guard && v == *prev + 1)
              m_ctrHit.insert(addr);
            else
              m_ctrHit.remove(addr);
          }
          m_ctrPrev[addr] = v;
          if (m_ctrHit.contains(addr))
            ctrHits[r]++;
        }

      bool active[2];
      for (int r = 0; r < 2; r++)
        active[r] = ctrHits[r] >= qMax(1, (m_profile.counters[r].size() + 1) / 2) && ctrHits[1 - r] == 0;
      m_lastHits[0] = ctrHits[0];
      m_lastHits[1] = ctrHits[1];
      m_eligible[0] = m_profile.counters[0].size();
      m_eligible[1] = m_profile.counters[1].size();

      for (int r = 0; r < 2; r++)
        m_streak[r] = active[r] ? m_streak[r] + 1 : 0;
      if (m_streak[0] >= FS_STREAK_FRAMES || m_streak[1] >= FS_STREAK_FRAMES)
      {
        const int winner = m_streak[0] >= FS_STREAK_FRAMES ? 1 : 2;

        emit logMessage(QString("detected: player %1 won (round-win counters went up: P1 %2 of %3, P2 %4 of %5)")
          .arg(winner).arg(ctrHits[0]).arg(m_profile.counters[0].size())
          .arg(ctrHits[1]).arg(m_profile.counters[1].size()));
        enterPhase(Done, frame);
        reportWinner(winner);
      }
      return;
    }

    /* Count, per player, the learned values that are true now AND have read false
     * at some point in this fight. A real round end flips values from false to
     * true. Values that stay true from the start of the fight (they describe the
     * stage or the characters, not the result) can't fire a win. */
    int flipped[2] = { 0, 0 };

    for (int r = 0; r < 2; r++)
    {
      int eligible = 0;

      for (const FsCandidate &c : m_profile.rules[r])
      {
        const quint64 key = (static_cast<quint64>(c.addr) << 8) | c.value;
        quint8 v = 0;
        const bool isTrue = m_core->memory().readValue<quint8>(&v, c.addr) && v == c.value;

        if (!isTrue)
          m_seenFalse.insert(key);
        if (m_seenFalse.contains(key))
        {
          eligible++;
          if (isTrue)
            flipped[r]++;
        }
      }
      m_eligible[r] = eligible;
    }

    /* How many of each player's learned values are true right now. Most of a rule
     * is true at a real round end; almost none of it is at any other time. */
    int hits[2] = { 0, 0 };
    double share[2] = { 0.0, 0.0 };
    bool active[2] = { false, false };

    for (int r = 0; r < 2; r++)
    {
      /* Measured against the values that can still change this fight */
      const int n = m_eligible[r];
      /* 20% of a small rule (at least 2); 30% of a big one */
      const int needed = (n <= 1) ? 1 : (n <= FS_RULE_MAX) ? qMax(2, (n + 4) / 5) : (n * 3 + 9) / 10;

      hits[r] = flipped[r];
      m_lastHits[r] = flipped[r];
      share[r] = n > 0 ? double(hits[r]) / n : 0.0;
      active[r] = n > 0 && hits[r] >= needed;
    }

    /* Diagnostics for mixup.log: twice a second, whenever either rule is partly lit */
    if (frame % 30 == 0 && (share[0] >= 0.05 || share[1] >= 0.05))
      emit logMessage(QString("watch%9: P1 %1 of %2 flipped (%3%), P2 %4 of %5 flipped (%6%), rules %7 / %8 values")
        .arg(hits[0]).arg(m_eligible[0]).arg(int(share[0] * 100))
        .arg(hits[1]).arg(m_eligible[1]).arg(int(share[1] * 100))
        .arg(m_profile.rules[0].size()).arg(m_profile.rules[1].size())
        .arg(guard ? " (first 15 s, can't fire)" : ""));

    /* A real win lights up the winner's rule far more than the other player's.
     * When both read about the same, it is not a clear result: don't fire. */
    if (active[0] && active[1])
    {
      if (share[0] >= 2.0 * share[1])
        active[1] = false;
      else if (share[1] >= 2.0 * share[0])
        active[0] = false;
      else
        active[0] = active[1] = false;
    }

    /* Keep a few "still fighting" samples; if a result fires later, anything that was
     * true that long before it was a coincidence and is dropped. */
    if (!active[0] && !active[1] && frame % FS_PLAY_SAMPLE_EVERY == 0)
    {
      TrueSample sample;

      sample.frame = frame;
      /* Only values that have changed this fight: one that has stayed on since
       * the fight began may be the last result, still set */
      for (const FsCandidate &c : trueNow(0) + trueNow(1))
        if (m_seenFalse.contains((static_cast<quint64>(c.addr) << 8) | c.value))
          sample.trues.append(c);
      m_playSamples.append(sample);
      while (m_playSamples.size() > 40)
        m_playSamples.removeFirst();
    }

    /* Only start watching once the result has read "off" for a while, so a value left
     * over from loading cannot fire straight away. */
    if (guard)
    {
      /* Armed when the guard ends only if the result read "off" for the last
       * second of it: something lit at the start of the fight can't fire */
      m_lowFrames = (!active[0] && !active[1]) ? m_lowFrames + 1 : 0;
      m_armed = m_lowFrames >= FS_ARM_FRAMES;
      return;
    }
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

      emit logMessage(QString("detected: player %1 won (P1 rule %2 of %3 flipped true, %4 values; "
                              "P2 rule %5 of %6 flipped true, %7 values)")
        .arg(winner).arg(hits[0]).arg(m_eligible[0]).arg(m_profile.rules[0].size())
        .arg(hits[1]).arg(m_eligible[1]).arg(m_profile.rules[1].size()));
      enterPhase(Done, frame);
      reportWinner(winner);
    }
    return;
  }

  case Done:
    /* "Switched too early": go back to watching */
    if (m_pruneRequested.load())
      m_phase = Playing;
    /* Test mode: the game stays up after a result, so watch for the next
     * one. Everything seen so far is dropped: a result has to go away and
     * come back before it counts again */
    if (m_rearmRequested.exchange(false))
    {
      m_armed = false;
      m_lowFrames = 0;
      m_streak[0] = m_streak[1] = 0;
      m_playSamples.clear();
      m_seenFalse.clear();
      m_eligible[0] = m_eligible[1] = 0;
      m_lastHits[0] = m_lastHits[1] = 0;
      m_ctrPrev.clear();
      m_ctrHit.clear();
      m_zeroSeen.clear();
      m_hpSeen.clear();
      m_fixedAlive[0] = m_fixedAlive[1] = false;
      m_fixedBase.clear();
      m_fixedDraw = 0;
      m_fixedLogs = 0;
      m_phase = Playing;
    }
    return;

  default:
    return;
  }

  /* "Normal gameplay" samples while recording or learning. A game with fixed
   * addresses learns nothing, and each sample (all of its memory) held the
   * game up for about 40 ms, every 3 seconds of its setup. */
  if ((m_phase == Recording || m_phase == Learning) && !fixedMode() && frame >= 90 && frame >= m_noSampleUntil &&
      frame % FS_NEGATIVE_EVERY == 0)
    takeNegative(frame);
}
