#include "FsWindow.h"

#include <QDateTime>

#include "FsLibrary.h"
#include "FsLoading.h"

#include <QRetro.h>

#include <algorithm>

#if QRETRO_HAVE_SDL3
#include <SDL3/SDL.h>
#endif

#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QRandomGenerator>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#define FS_PAD_PORTS 4
#define FS_WINNER_DELAY_MS 4000 /* let the win animation play */
#define FS_SETUP_DONE_DELAY_MS 2500

FsWindow::FsWindow(const QString &baseDir, QWidget *parent)
  : QMainWindow(parent)
  , m_baseDir(baseDir)
{
  setWindowTitle("Mix-Up");
  /* derailleur-style: games are started from the Start Game page */

  resize(1100, 780);

  const QVector<FsRom> roms = fs_scan_roms(baseDir + "/roms", baseDir + "/profiles");
  QStringList problems;

  for (const FsRom &rom : roms)
  {
    const QString core = fs_core_file(baseDir + "/cores", rom.core);

    if (!QFile::exists(core))
    {
      problems << QString("%1: missing emulator core (%2)").arg(rom.name, core);
      continue;
    }

    auto *game = new FsGame(rom, core, this);

    connect(game, &FsGame::playable, this, &FsWindow::onPlayable);
    connect(game, &FsGame::stageChanged, this, &FsWindow::onStageChanged);
    connect(game, &FsGame::setupFinished, this, &FsWindow::onSetupFinished);
    connect(game, &FsGame::winnerDetected, this, &FsWindow::onWinnerDetected);
    /* replayProgress isn't shown: the loading card keeps its first words */
    connect(game, &FsGame::logMessage, this, [this](const QString &m) {
      fprintf(stderr, "[mixup] %s\n", qPrintable(m));

      /* Also kept in mixup.log next to the program, with times, and shown on the
       * Log page */
      const QString line = QDateTime::currentDateTime().toString("hh:mm:ss.zzz  ") + m;
      QFile log("mixup.log");
      if (log.open(QIODevice::Append | QIODevice::Text))
        log.write((line + "\n").toUtf8());
      emit logLine(line);
    });
    m_games << game;
  }

  /* The controller order, decided once at start: by the slot Windows gave
   * each controller when it was plugged in, so the first one plugged in is P1 */
  if (!m_games.isEmpty())
  {
    QVector<QRetroGamepadInfo> pads = m_games.first()->core()->input()->connectedGamepads();
#if QRETRO_HAVE_SDL3
    std::stable_sort(pads.begin(), pads.end(), [](const QRetroGamepadInfo &a, const QRetroGamepadInfo &b) {
      int pa = SDL_GetGamepadPlayerIndexForID(static_cast<SDL_JoystickID>(a.deviceId));
      int pb = SDL_GetGamepadPlayerIndexForID(static_cast<SDL_JoystickID>(b.deviceId));
      if (pa < 0)
        pa = 1000;
      if (pb < 0)
        pb = 1000;
      return pa < pb;
    });
#endif
    for (const QRetroGamepadInfo &pad : pads)
      m_padOrder.append(pad.deviceId);
  }

  auto *central = new QWidget(this);
  auto *layout = new QVBoxLayout(central);
  auto *top = new QHBoxLayout();

  layout->setContentsMargins(6, 6, 6, 6);

  m_roundLabel = new QLabel();
  m_roundLabel->setStyleSheet("font-size: 20px; font-weight: bold;");
  m_gameLabel = new QLabel();
  m_gameLabel->setStyleSheet("font-size: 16px;");
  m_scoreLabel = new QLabel();
  m_scoreLabel->setStyleSheet("font-size: 18px; font-weight: bold;");
  top->addWidget(m_roundLabel);
  top->addSpacing(20);
  top->addWidget(m_gameLabel, 1);
  top->addWidget(m_scoreLabel);

  m_stack = new QStackedWidget();
  m_status = new FsLoading();
  m_stack->addWidget(m_status);
  for (FsGame *g : m_games)
    m_stack->addWidget(g->createWidget(m_stack));

  m_banner = new QLabel();
  m_banner->setWordWrap(true);
  m_banner->setStyleSheet(
    "background: #fff3c4; color: #222; border: 1px solid #d4b200; padding: 8px; font-size: 14px;");
  m_banner->hide();

  m_setupBar = new QWidget();
  auto *setupLayout = new QHBoxLayout(m_setupBar);
  setupLayout->setContentsMargins(0, 0, 0, 0);
  m_macroButton = new QPushButton("I'm at character select (F9)");
  m_p1Button = new QPushButton("Player 1 won (F5)");
  m_p2Button = new QPushButton("Player 2 won (F6)");
  m_undoButton = new QPushButton("Undo last answer (F7)");
  for (QPushButton *b : { m_macroButton, m_p1Button, m_p2Button, m_undoButton })
  {
    b->setFocusPolicy(Qt::NoFocus); /* keep keyboard focus on the game */
    setupLayout->addWidget(b);
  }
  m_setupBar->hide();

  m_startButton = new QPushButton("Start");
  m_startButton->setStyleSheet("font-size: 18px; padding: 8px;");
  m_startButton->setFocusPolicy(Qt::NoFocus);

  layout->addLayout(top);
  layout->addWidget(m_stack, 1);
  layout->addWidget(m_banner);
  layout->addWidget(m_setupBar);
  layout->addWidget(m_startButton);
  setCentralWidget(central);

  connect(m_startButton, &QPushButton::clicked, this, &FsWindow::startMatch);
  connect(m_macroButton, &QPushButton::clicked, this, [this]() {
    if (m_current && m_current->stage() == FsStageRecord)
      m_current->requestMacroDone();
    else if (m_current && (m_current->stage() == FsStageLearn || m_current->stage() == FsStageAuto))
      m_current->requestGuideStep(); /* guided setup: done with this step; the bot: the fight started */
  });
  connect(m_p1Button, &QPushButton::clicked, this, [this]() { manualWinner(1); });
  connect(m_p2Button, &QPushButton::clicked, this, [this]() { manualWinner(2); });
  connect(m_undoButton, &QPushButton::clicked, this, [this]() {
    if (m_current && m_current->stage() == FsStageLearn)
      m_current->requestUndo();
  });

  auto addKey = [this](const QKeySequence &key, auto slot) {
    auto *action = new QAction(this);

    action->setShortcut(key);
    action->setShortcutContext(Qt::ApplicationShortcut);
    connect(action, &QAction::triggered, this, slot);
    addAction(action);
  };
  /* derailleur (DrNetplay) catches keyboard events app-wide "regardless of
   * which core window has focus": a shortcut alone can miss a key pressed
   * while the game's own window has it */
  m_hotkeys[Qt::Key_F9] = [this]() {
    if (m_current && m_current->stage() == FsStageRecord)
      m_current->requestMacroDone();
    else if (m_current && (m_current->stage() == FsStageLearn || m_current->stage() == FsStageAuto))
      m_current->requestGuideStep(); /* guided setup: done with this step; the bot: the fight started */
  };
  m_hotkeys[Qt::Key_F5] = [this]() { manualWinner(1); };
  m_hotkeys[Qt::Key_F6] = [this]() { manualWinner(2); };
  m_hotkeys[Qt::Key_F7] = [this]() {
    if (m_current && m_current->stage() == FsStageLearn)
      m_current->requestUndo();
  };
  m_hotkeys[Qt::Key_F10] = [this]() { tooEarly(); };
  m_hotkeys[Qt::Key_F11] = [this]() { toggleFullscreen(); };
  qApp->installEventFilter(this);
  addKey(Qt::Key_Return, [this]() {
    if (m_startButton->isVisible() && m_startButton->isEnabled())
      startMatch();
  });

  QString text;
  if (m_games.isEmpty())
  {
    text = "No games found.\n\nCopy your GameCube, N64 or GBA fighting games into the "
           "\"roms\" folder next to this program, then start it again.";
    if (!problems.isEmpty())
      text += "\n\n" + problems.join("\n");
    m_startButton->setEnabled(false);
  }
  else
  {
    QStringList names;
    int setups = 0;

    for (FsGame *g : m_games)
    {
      names << g->rom().name;
      setups += g->needsSetup() ? 1 : 0;
    }
    text = QString("%1 game(s) found:\n%2\n\n").arg(m_games.size()).arg(names.join("\n"));
    if (setups)
      text += QString("%1 of them need a quick one-time setup first. The program will "
                      "guide you through it.\n\n").arg(setups);
    text += "Press Start (or Enter).";
    if (!problems.isEmpty())
      text += "\n\nSkipped:\n" + problems.join("\n");
  }
  m_status->setText(text);
  updateLabels();
}

void FsWindow::setStatus(const QString &text)
{
  m_status->setText(text);
}

void FsWindow::updateLabels()
{
  if (m_inSetup)
    m_roundLabel->setText("One-time setup");
  else
    m_roundLabel->setText(m_round ? QString("Round %1").arg(m_round) : QString());
  m_gameLabel->setText(m_current ? m_current->rom().name : QString());
  m_scoreLabel->setText(m_round || m_score[0] || m_score[1]
    ? QString("P1  %1  -  %2  P2").arg(m_score[0]).arg(m_score[1])
    : QString());
}

FsGame *FsWindow::pickNext()
{
  QList<FsGame *> choices;

  /* The game filter: only games left ticked go in the pool */
  for (FsGame *g : m_games)
    if (!m_disabled.contains(g->rom().name))
      choices << g;
  if (choices.isEmpty())
    choices << (m_current ? m_current : m_games.first());

  /* Never the same game twice in a row, if there is a choice */
  if (choices.size() > 1)
    choices.removeAll(m_current);
  return choices.at(QRandomGenerator::global()->bounded(choices.size()));
}

void FsWindow::startWithHost(FsGame *host)
{
  m_host = host;

  startMatch();
}

void FsWindow::startMatch()
{
  m_round = 0;
  m_score[0] = m_score[1] = 0;
  m_current = nullptr;
  m_setupQueue.clear();
  /* Only the chosen game is set up before the match starts. Any other game
   * that still needs its one-time setup gets it when it comes up. */
  if (m_host && m_host->needsSetup())
    m_setupQueue << m_host;
  m_setupTotal = m_setupQueue.size();
  m_startButton->hide();
  advance();
}

void FsWindow::advance()
{
  FsGame *previous = m_current;
  FsGame *next = nullptr;
  QString error;

  m_token++;
  m_banner->hide();
  m_setupBar->hide();
  /* Keep the controller order the last game ended with (controllers may have
   * been unplugged and plugged back in during it) */
  if (previous)
  {
    QRetroInput *input = previous->core()->input();
    for (int p = 0; p < FS_PAD_PORTS; p++)
    {
      if (p >= m_padOrder.size())
        m_padOrder.append(QRETRO_NO_DEVICE);
      m_padOrder[p] = input->assignedDeviceId(static_cast<unsigned>(p));
    }
  }
  if (previous)
    previous->shutdown();

  m_inSetup = !m_setupQueue.isEmpty();
  if (m_inSetup)
    next = m_setupQueue.takeFirst();
  else
  {
    /* Round 1 is the host the player chose; after that, the filtered pool */
    next = (m_round == 0 && m_host) ? m_host : pickNext();
    /* A game that comes up before its one-time setup is done gets it now (that
     * doesn't count as a round) */
    if (next->needsSetup())
      m_inSetup = true;
    else
      m_round++;
  }

  m_current = next;
  updateLabels();
  if (m_inSetup)
    setStatus(QString("Setting up %1\nOne-time setup").arg(next->rom().name));
  else
    setStatus(QString("Round %1: %2\nP1  %3  -  %4  P2")
      .arg(m_round).arg(next->rom().name).arg(m_score[0]).arg(m_score[1]));
  m_stack->setCurrentWidget(m_status);

  applyPadOrder(next);

  /* QRetro paces frames by the display's vsync by default (as in derailleur).
   * That only works on a 60 Hz screen: on a 100 or 240 Hz one each frame waits
   * for a refresh that doesn't line up with 60 fps, so a frame that needs a bit
   * more than one refresh costs two, and heavy games drop to about 50 fps with
   * crackling sound. Anywhere else, frames are paced by the clock. */
  {
    const double hz = screen() ? screen()->refreshRate() : 60.0;
    const bool vsync = qAbs(hz - 60.0) < 1.5;

    next->core()->setTimingMode(vsync ? QRetro::VSync : QRetro::Waitloop);
    const QString line = QDateTime::currentDateTime().toString("hh:mm:ss.zzz  ") +
      QString("display %1 Hz: frames paced by %2").arg(hz, 0, 'f', 0).arg(vsync ? "vsync" : "the clock");
    QFile log("mixup.log");
    if (log.open(QIODevice::Append | QIODevice::Text))
      log.write((line + "\n").toUtf8());
    emit logLine(line);
  }
  if (!next->boot(&error))
  {
    QMessageBox::warning(this, "Could not start game", error);
    m_startButton->setText("Try again");
    m_startButton->show();
    m_current = nullptr;
  }
}

void FsWindow::onPlayable()
{
  auto *game = qobject_cast<FsGame *>(sender());

  if (!game || game != m_current)
    return;

  m_stack->setCurrentWidget(game->widget());
  game->widget()->setFocus();
  QTimer::singleShot(0, this, &FsWindow::fitCore);
}

void FsWindow::onStageChanged(int stage, const QString &text)
{
  auto *game = qobject_cast<FsGame *>(sender());

  if (!game || game != m_current)
    return;

  m_banner->setText(text);
  m_banner->setVisible(stage != FsStagePlay && !text.isEmpty());
  const bool botWaiting = stage == FsStageAuto && game->botWaiting();
  m_setupBar->setVisible(stage == FsStageRecord || stage == FsStageLearn || botWaiting);
  m_macroButton->setVisible(stage == FsStageRecord || botWaiting);
  m_macroButton->setText(botWaiting ? "The fight has started (F9)" : "I'm at character select (F9)");
  m_p1Button->setVisible(stage == FsStageLearn);
  m_p2Button->setVisible(stage == FsStageLearn);
  m_undoButton->setVisible(stage == FsStageLearn);
  updateLabels();
  QTimer::singleShot(0, this, &FsWindow::fitCore);
}

void FsWindow::onSetupFinished()
{
  auto *game = qobject_cast<FsGame *>(sender());
  const int token = m_token;

  if (!game || game != m_current)
    return;

  m_banner->setText(QString("%1 is set up. Moving on...").arg(game->rom().name));
  m_banner->show();
  m_setupBar->hide();
  QTimer::singleShot(FS_SETUP_DONE_DELAY_MS, this, [this, token]() {
    if (token == m_token)
      advance();
  });
}

void FsWindow::onWinnerDetected(int player)
{
  auto *game = qobject_cast<FsGame *>(sender());
  const int token = m_token;

  if (!game || game != m_current)
    return;

  /* Let the win animation play, then score it and go to the next game */
  QTimer::singleShot(FS_WINNER_DELAY_MS, this, [this, player, token]() {
    if (token != m_token)
      return;
    m_score[player - 1]++;
    advance();
  });
}

void FsWindow::manualWinner(int player)
{
  if (!m_current)
    return;

  /* Games with no built-in game file keep memory snapshots of each result */
  if (m_manualToken != m_token)
    m_current->requestSnapshot(player);

  if (m_current->stage() == FsStageLearn)
    m_current->requestLabel(player);
  else if ((m_current->stage() == FsStagePlay || m_current->stage() == FsStageManual) && !m_inSetup)
  {
    /* Score it by hand. If the program has learned rules for this game, the
     * press also corrects them (a missed round, or the wrong player credited),
     * so give the game a moment to read its memory before switching. */
    if (m_manualToken == m_token)
      return; /* already scored, switching in a moment */

    const int token = ++m_token;

    m_manualToken = token;
    m_score[player - 1]++;
    if (m_current->stage() == FsStagePlay)
    {
      m_current->requestTeach(player);
      updateLabels();
      QTimer::singleShot(300, this, [this, token]() {
        if (token == m_token)
          advance();
      });
    }
    else
    {
      /* A moment for the snapshot to be taken before the game closes */
      updateLabels();
      QTimer::singleShot(300, this, [this, token]() {
        if (token == m_token)
          advance();
      });
    }
  }
}

void FsWindow::tooEarly()
{
  if (!m_current || m_inSetup)
    return;

  /* Cancel the pending switch and teach the program that was too early */
  m_token++;
  m_current->requestPrune();
}

void FsWindow::toggleFullscreen()
{
  isFullScreen() ? showNormal() : showFullScreen();
  QTimer::singleShot(100, this, &FsWindow::fitCore);
}

void FsWindow::fitCore()
{
  if (m_current && m_current->widget() && m_current->core())
    m_current->core()->resize(m_current->widget()->width(), m_current->widget()->height());
}

void FsWindow::resizeEvent(QResizeEvent *event)
{
  QMainWindow::resizeEvent(event);
  QTimer::singleShot(0, this, &FsWindow::fitCore);
}

void FsWindow::closeEvent(QCloseEvent *event)
{
  /* Closing the game window ends the session; the Start Game page is still open */
  m_token++;
  for (FsGame *g : m_games)
    g->shutdown();
  m_current = nullptr;
  m_host = nullptr;
  m_inSetup = false;
  m_setupQueue.clear();
  m_banner->hide();
  m_setupBar->hide();
  m_stack->setCurrentWidget(m_status);
  QMainWindow::closeEvent(event);
  emit sessionEnded();
}

/* Every game gets the same controller on the same port, like derailleur where
 * all games read the one set of controllers */
void FsWindow::applyPadOrder(FsGame *game)
{
  QRetroInput *input = game->core()->input();
  QStringList names;

  for (int p = 0; p < FS_PAD_PORTS; p++)
    input->assignGamepad(static_cast<unsigned>(p), QRETRO_NO_DEVICE);
  for (int p = 0; p < FS_PAD_PORTS && p < m_padOrder.size(); p++)
    if (m_padOrder[p] != QRETRO_NO_DEVICE)
      input->assignGamepad(static_cast<unsigned>(p), m_padOrder[p]);

  for (int p = 0; p < 2; p++)
  {
    const unsigned id = input->assignedDeviceId(static_cast<unsigned>(p));
    QString name = id == QRETRO_NO_DEVICE ? QString("(none)") : input->backend()->deviceName(static_cast<unsigned>(p));
#if QRETRO_HAVE_SDL3
    if (id != QRETRO_NO_DEVICE)
      name += QString(" #%1, slot %2").arg(id).arg(SDL_GetGamepadPlayerIndexForID(static_cast<SDL_JoystickID>(id)) + 1);
#endif
    names << QString("P%1 = %2").arg(p + 1).arg(name);
  }
  const QString line = QDateTime::currentDateTime().toString("hh:mm:ss.zzz  ") +
    "controllers: " + names.join(", ");
  QFile log("mixup.log");
  if (log.open(QIODevice::Append | QIODevice::Text))
    log.write((line + "\n").toUtf8());
  emit logLine(line);
}

bool FsWindow::eventFilter(QObject *watched, QEvent *event)
{
  if (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)
  {
    const auto *ke = static_cast<QKeyEvent *>(event);
    const auto hotkey = m_hotkeys.constFind(ke->key());

    if (hotkey != m_hotkeys.constEnd() && ke->modifiers() == Qt::NoModifier)
    {
      /* Act once per press: on the key press itself, not on repeats or on
       * the shortcut check Qt sends before it */
      if (event->type() == QEvent::KeyPress && !ke->isAutoRepeat())
        (*hotkey)();
      event->accept();
      return true;
    }
  }
  return QMainWindow::eventFilter(watched, event);
}
