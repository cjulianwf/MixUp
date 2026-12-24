#include <QLineEdit>
#include <QListWidget>
#include <QLabel>
#include <QVBoxLayout>
#include <QShortcut>
#include <QKeyEvent>
#include <functional>
#include "FsDraft.h"
#include "FsGameFilter.h"
#include "FsLibrary.h"
#include "FsMatch.h"
#include "FsNewMatch.h"
#include "FsPad.h"
#include "FsSettingsPage.h"
#include "FsTheme.h"
#include "FsUi.h"
#include "FsLibrary.h"
#include "FsSaveImport.h"
#include "FsToolWindow.h"
#include "FsWindow.h"

#include <QPlainTextEdit>

#include <QApplication>
#include <QIcon>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QScreen>
#include <QStackedWidget>
#include <QTimer>

#include <algorithm>
#include <iterator>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

/* Milliseconds since Windows started this program: before main() that is
 * Windows loading the exe and its DLLs (and antivirus checking them) */
static qint64 fs_ms_since_launch()
{
#ifdef Q_OS_WIN
  FILETIME created, unused, now;
  if (GetProcessTimes(GetCurrentProcess(), &created, &unused, &unused, &unused))
  {
    GetSystemTimeAsFileTime(&now);
    const auto ticks = [](const FILETIME &t) {
      return static_cast<qint64>((static_cast<quint64>(t.dwHighDateTime) << 32) | t.dwLowDateTime);
    };
    return (ticks(now) - ticks(created)) / 10000;
  }
#endif
  return 0;
}

/* The one folder for BIOS files: each file is copied to the place its
 * emulator reads, told apart by name and size. The original stays in bios and
 * a file already in place is never replaced. */
static QStringList fs_import_bios(const QString &baseDir)
{
  static const char *arcade[] = {"naomi.zip", "naomi2.zip", "awbios.zip", "hod2bios.zip",
                                 "f355bios.zip", "f355dlx.zip", "airlbios.zip", "segasp.zip"};
  QStringList log;
  const QDir dir(baseDir + "/bios");
  QDir().mkpath(dir.path());

  QFile info(dir.filePath("README.txt"));
  if (!info.exists() && info.open(QIODevice::WriteOnly))
  {
    QByteArray text =
      "BIOS files\n"
      "==========\n\n"
      "Drop your BIOS files in this folder and start Mix-Up. It copies each one\n"
      "to the right place by itself. BIOS files are not included: dump them\n"
      "from your own consoles.\n\n"
      "Needed\n"
      "  PlayStation     a 512 KB .bin file, for example scph5501.bin\n"
      "  PlayStation 2   a 4 MB .bin file, any name\n\n"
      "Optional (games run without them)\n"
      "  Dreamcast       dc_boot.bin\n"
      "  GameCube        IPL.bin (the US one)\n\n"
      "Nintendo 64 and Wii need no BIOS.\n";
#ifdef Q_OS_WIN
    text.replace("\n", "\r\n");
#endif
    info.write(text);
  }

  for (const QFileInfo &f : dir.entryInfoList(QDir::Files))
  {
    const QString name = f.fileName().toLower();
    const qint64 size = f.size();
    QString target;

    if (name == "readme.txt" || name.startsWith("put-"))
      continue;
    if (name == "dc_boot.bin")
      target = "system/dc/dc_boot.bin";
    else if (name == "ipl.bin")
      target = "system/dolphin-emu/Sys/GC/USA/IPL.bin";
    else if (std::any_of(std::begin(arcade), std::end(arcade),
                         [&](const char *a) { return name == QLatin1String(a); }))
      target = "system/dc/" + name;
    else if (size == 512 * 1024 && name.endsWith(".bin") &&
             !name.contains("rom1") && !name.contains("rom2") && !name.contains("erom"))
      target = "system/" + f.fileName();
    else if (size >= 4 * 1024 * 1024 && size <= 8 * 1024 * 1024 &&
             (name.endsWith(".bin") || name.endsWith(".rom0")))
      target = "system/pcsx2/bios/" + f.fileName();

    if (target.isEmpty())
    {
      log << "bios: " + f.fileName() + " is not a BIOS file Mix-Up knows; left where it is";
      continue;
    }
    const QString dest = baseDir + "/" + target;
    if (QFile::exists(dest))
      continue;
    QDir().mkpath(QFileInfo(dest).path());
    if (QFile::copy(f.filePath(), dest))
      log << "bios: " + f.fileName() + " copied to " + target;
    else
      log << "bios: could not copy " + f.fileName() + " to " + target;
  }
  return log;
}

/* Puts a top-level window in the middle of a screen */
static void fs_center_on(QWidget *w, QScreen *screen)
{
  if (!screen)
    return;
  const QRect area = screen->availableGeometry();
  const QSize size = w->size().boundedTo(area.size());

  w->move(area.center() - QPoint(size.width() / 2, size.height() / 2));
}

/* The hidden test mode's game list: type to search, Enter or A to open the
 * game's ready-up screen, Esc or B to leave */
class FsTestPicker : public QWidget, public FsPadTarget
{
public:
  FsTestPicker(const QList<FsGame *> &games, std::function<void(FsGame *)> play, std::function<void()> leave)
    : m_games(games), m_play(std::move(play)), m_leave(std::move(leave))
  {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(40, 32, 40, 24);
    layout->setSpacing(12);
    auto *title = new QLabel("TEST MODE: pick one game to see its ready-up screen and play it. "
                             "Nothing is scored or saved.");
    title->setWordWrap(true);
    m_search = new QLineEdit();
    m_search->setPlaceholderText("Search games");
    m_search->setClearButtonEnabled(true);
    m_list = new QListWidget();
    for (int i = 0; i < m_games.size(); i++)
    {
      auto *item = new QListWidgetItem(QString("%1   (%2)").arg(m_games[i]->rom().name, fs_game_system(m_games[i])));
      item->setData(Qt::UserRole, i);
      m_list->addItem(item);
    }
    m_list->sortItems();
    m_list->setCurrentRow(0);
    auto *help = new QLabel("Enter or A: open    LB / RB: jump 10    Esc or B: back");
    m_note = new QLabel();
    m_note->setWordWrap(true);
    m_note->setStyleSheet("font-weight: bold;");
    m_note->hide();
    layout->addWidget(title);
    layout->addWidget(m_note);
    layout->addWidget(m_search);
    layout->addWidget(m_list, 1);
    layout->addWidget(help);
    setFocusProxy(m_search);
    m_search->installEventFilter(this);

    QObject::connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
      int first = -1;
      for (int i = 0; i < m_list->count(); i++)
      {
        const bool show = m_list->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive);
        m_list->item(i)->setHidden(!show);
        if (show && first < 0)
          first = i;
      }
      m_list->setCurrentRow(first);
    });
    QObject::connect(m_list, &QListWidget::itemDoubleClicked, this, [this]() { open(); });
  }

  /// How the last test went, above the list
  void setNote(const QString &note)
  {
    m_note->setText(note);
    m_note->setVisible(!note.isEmpty());
  }

  bool padPressed(int, int button) override
  {
    if (button == FsPad::Up)
      step(-1);
    else if (button == FsPad::Down)
      step(1);
    else if (button == FsPad::LB || button == FsPad::Left)
      step(-10);
    else if (button == FsPad::RB || button == FsPad::Right)
      step(10);
    else if (button == FsPad::A || button == FsPad::Start)
      open();
    else if (button == FsPad::B)
      m_leave();
    else
      return false;
    return true;
  }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override
  {
    if (watched == m_search && event->type() == QEvent::KeyPress)
    {
      const int key = static_cast<QKeyEvent *>(event)->key();
      if (key == Qt::Key_Up || key == Qt::Key_Down)
        step(key == Qt::Key_Up ? -1 : 1);
      else if (key == Qt::Key_PageUp || key == Qt::Key_PageDown)
        step(key == Qt::Key_PageUp ? -10 : 10);
      else if (key == Qt::Key_Return || key == Qt::Key_Enter)
        open();
      else if (key == Qt::Key_Escape)
        m_leave();
      else
        return false;
      return true;
    }
    return QWidget::eventFilter(watched, event);
  }

private:
  void step(int by)
  {
    QList<int> shown;
    for (int i = 0; i < m_list->count(); i++)
      if (!m_list->item(i)->isHidden())
        shown << i;
    if (shown.isEmpty())
      return;
    const int at = qBound(0, int(shown.indexOf(m_list->currentRow())) + by, int(shown.size()) - 1);
    m_list->setCurrentRow(shown[at]);
  }

  void open()
  {
    QListWidgetItem *item = m_list->currentItem();
    if (item && !item->isHidden())
      m_play(m_games.at(item->data(Qt::UserRole).toInt()));
  }

  QList<FsGame *> m_games;
  std::function<void(FsGame *)> m_play;
  std::function<void()> m_leave;
  QLineEdit *m_search = nullptr;
  QLabel *m_note = nullptr;
  QListWidget *m_list = nullptr;
};

int main(int argc, char *argv[])
{
  /* How long each part of starting took, for mixup.log */
  const qint64 loadMs = fs_ms_since_launch();
  QElapsedTimer startTimer;
  startTimer.start();

  /* Use X11/XWayland on Linux for OpenGL context juggling, as derailleur does */
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    qputenv("QT_QPA_PLATFORM", "xcb");
#endif

  QApplication app(argc, argv);
  app.setWindowIcon(QIcon(":/mixup/mixup_icon.png"));
  const QString baseDir = QCoreApplication::applicationDirPath();

  /* QRetro keeps its system/save folders under the working directory */
  QDir::setCurrent(baseDir);

  /* The look (Midnight or Arcade) and its fonts, from mixup.ini */
  fs_theme_init();
  /* Controllers for Mix-Up's own screens, started before the games' own
   * controller code so its settings apply from the start */
  FsPad::instance();
  QDir().mkpath(baseDir + "/roms");
  QDir().mkpath(baseDir + "/profiles");

  /* The list of games for the roms folder; refreshed when a new build changes it */
  {
    QFile src(":/mixup/roms_readme.txt");
    QFile dst(baseDir + "/roms/README.txt");

    if (src.open(QIODevice::ReadOnly))
    {
      QByteArray text = src.readAll();
#ifdef Q_OS_WIN
      text.replace("\r\n", "\n").replace("\n", "\r\n"); /* Notepad-friendly */
#endif
      QByteArray current;
      if (dst.open(QIODevice::ReadOnly))
      {
        current = dst.readAll();
        dst.close();
      }
      if (current != text && dst.open(QIODevice::WriteOnly | QIODevice::Truncate))
        dst.write(text);
      /* README.txt replaces the build's old one-line placeholder */
      QFile::remove(baseDir + "/roms/PUT-YOUR-GAMES-HERE.txt");
    }
  }

  /* Box art for the game picks screen: the player's own pictures */
  QDir().mkpath(baseDir + "/boxart");
  {
    QFile info(baseDir + "/boxart/README.txt");
    if (!info.exists() && info.open(QIODevice::WriteOnly))
    {
      QByteArray text =
        "Box art for the game picks screen\n"
        "=================================\n\n"
        "Put a picture of each game's box (front cover) in this folder.\n"
        "Name it like the game, for example:\n\n"
        "  Soulcalibur II.png\n"
        "  Naruto - Clash of Ninja.jpg\n\n"
        "Using the game file's name also works, e.g. \"Soulcalibur II (USA).png\".\n"
        "Capitals, spaces, punctuation and tags like (USA) don't matter.\n"
        "Formats: .png .jpg .jpeg .bmp .webp\n\n"
        "Restart Mix-Up to see new pictures. A game with no picture shows a\n"
        "card with its name instead.\n";
#ifdef Q_OS_WIN
      text.replace("\n", "\r\n");
#endif
      info.write(text);
    }
  }

  const qint64 setupMs = startTimer.elapsed();

  /* Console folders in roms and saves; loose files are moved into them */
  QStringList saveLog = fs_organize_folders(baseDir);

  /* BIOS files dropped in the bios folder, put in place before any game loads */
  saveLog += fs_import_bios(baseDir);

  /* Saves dropped in the saves folder, brought in before any game loads */
  saveLog += fs_import_saves(baseDir, fs_scan_roms(baseDir + "/roms", baseDir + "/profiles"));
  {
    QFile logFile(baseDir + "/mixup.log");
    if (!saveLog.isEmpty() && logFile.open(QIODevice::Append | QIODevice::Text))
      for (const QString &line : saveLog)
        logFile.write((QDateTime::currentDateTime().toString("hh:mm:ss.zzz  ") + line + "\n").toUtf8());
  }

  const qint64 savesMs = startTimer.elapsed();

  /* derailleur's layout: a window of pages (New match, Game Filter,
   * Settings, Log), and the game in its own window once a match starts */
  FsWindow window(baseDir);
  const qint64 gamesMs = startTimer.elapsed();
  FsToolWindow tools;
  auto *log = new QPlainTextEdit();
  QStringList names;

  for (FsGame *g : window.games())
    names << g->rom().name;

  fs_box_art_scan(baseDir);
  auto *filter = new FsGameFilter(names);
  auto *matchStack = new QStackedWidget();
  auto *newMatch = new FsNewMatch(baseDir, [&window, filter]() {
    const QSet<QString> off = filter->disabled();
    int n = 0;
    for (FsGame *g : window.games())
      n += off.contains(g->rom().name) ? 0 : 1;
    return n;
  });
  auto *draft = new FsDraft(window.games());
  auto *settings = new FsSettingsPage();
  matchStack->addWidget(newMatch);
  matchStack->addWidget(draft);

  log->setReadOnly(true);
  log->setMaximumBlockCount(5000);
  tools.addTool(QObject::tr("New match"), matchStack);
  tools.addTool(QObject::tr("Game Filter"), filter);
  tools.addTool(QObject::tr("Settings"), settings);
  tools.addTool(QObject::tr("Log"), log);
  tools.selectTool(matchStack);
  tools.setCloseBlocker(&window);

  QObject::connect(&window, &FsWindow::logLine, log, &QPlainTextEdit::appendPlainText);
  for (const QString &line : saveLog)
    log->appendPlainText(line);
  QObject::connect(filter, &FsGameFilter::filterChanged, &window, &FsWindow::setDisabledGames);
  QObject::connect(filter, &FsGameFilter::filterChanged, newMatch, [newMatch]() { newMatch->refresh(); });
  QObject::connect(settings, &FsSettingsPage::defaultsChanged, newMatch, [newMatch]() {
    newMatch->setChoices(fs_setting_default_target(), fs_setting_default_pool(), fs_setting_blind_picks());
  });

  /* Starts (or resumes) a match in the game window */
  auto play = [&](const FsMatch &m) {
    window.setDisabledGames(filter->disabled());
    if (!window.isVisible())
      fs_center_on(&window, tools.screen());
    window.showMaximized();
    window.raise();
    window.activateWindow();
    window.playMatch(m);
  };

  QObject::connect(newMatch, &FsNewMatch::pickGames, draft, [&, matchStack, draft, filter](int target, int pool, bool blind) {
    draft->begin(target, pool, blind, filter->disabled());
    matchStack->setCurrentWidget(draft);
    draft->setFocus();
  });
  QObject::connect(newMatch, &FsNewMatch::resumeMatch, newMatch, [&, newMatch]() {
    FsMatch m;
    if (FsMatch::load(baseDir, &m))
      play(m);
    else
      newMatch->refresh();
  });
  QObject::connect(draft, &FsDraft::back, matchStack, [matchStack, newMatch]() {
    matchStack->setCurrentWidget(newMatch);
    newMatch->setFocus();
  });
  QObject::connect(draft, &FsDraft::picksDone, draft, [&, draft](const QStringList &p1, const QStringList &p2) {
    FsMatch m;
    m.target = draft->target();
    m.pool = p1.size() + p2.size();
    m.blind = draft->blind();
    m.picks[0] = p1;
    m.picks[1] = p2;
    play(m);
  });

  /* Hidden test mode: Ctrl+Shift+T, or click both sticks together */
  auto *picker = new FsTestPicker(window.games(),
    [&](FsGame *g) {
      if (!window.isVisible())
        fs_center_on(&window, tools.screen());
      window.showMaximized();
      window.raise();
      window.activateWindow();
      window.testGame(g);
    },
    [matchStack, newMatch]() {
      matchStack->setCurrentWidget(newMatch);
      newMatch->setFocus();
    });
  matchStack->addWidget(picker);
  auto openTest = [&tools, matchStack, picker]() {
    tools.selectTool(matchStack);
    matchStack->setCurrentWidget(picker);
    picker->setFocus();
  };
  auto *testKey = new QShortcut(QKeySequence("Ctrl+Shift+T"), &tools);
  QObject::connect(testKey, &QShortcut::activated, &tools, [&window, openTest]() {
    if (!window.isVisible())
      openTest();
  });

  /* Match over */
  QObject::connect(&window, &FsWindow::rematchRequested, &window, [&]() {
    FsMatch m = window.match();
    m.score[0] = m.score[1] = 0;
    m.gamesPlayed = 0;
    m.history.clear();
    window.playMatch(m);
  });
  auto backToTools = [&](QWidget *page) {
    window.close();
    matchStack->setCurrentWidget(page);
    tools.selectTool(matchStack);
    tools.showNormal();
    tools.raise();
    tools.activateWindow();
    page->setFocus();
  };
  QObject::connect(&window, &FsWindow::newPicksRequested, draft, [&, draft]() {
    backToTools(draft);
    draft->restart();
  });
  QObject::connect(&window, &FsWindow::changeTargetRequested, newMatch, [&, newMatch]() {
    const FsMatch m = window.match();
    backToTools(newMatch);
    newMatch->setChoices(m.target, m.pool, m.blind);
  });
  QObject::connect(&window, &FsWindow::menuRequested, newMatch, [&, newMatch]() { backToTools(newMatch); });

  QObject::connect(&window, &FsWindow::sessionEnded, newMatch, [&window, matchStack, newMatch, picker]() {
    if (window.testing())
    {
      picker->setNote(window.testNote());
      matchStack->setCurrentWidget(picker);
      picker->setFocus();
      return;
    }
    matchStack->setCurrentWidget(newMatch);
    newMatch->refresh();
  });

  /* Controllers on Mix-Up's own screens: read only while no game is running */
  FsPad *pads = FsPad::instance();
  QObject::connect(&window, &FsWindow::menusActive, pads, &FsPad::setActive);
  QObject::connect(pads, &FsPad::pressed, &tools, [&, matchStack, settings, openTest](int player, int button) {
    if (window.wantsPad())
    {
      window.padPressed(player, button);
      return;
    }
    if (window.isVisible() || !tools.isVisible())
      return;
    FsPad *pad = FsPad::instance();
    if ((button == FsPad::L3 && pad->isHeld(player, FsPad::R3)) ||
        (button == FsPad::R3 && pad->isHeld(player, FsPad::L3)))
    {
      openTest();
      return;
    }
    bool used = false;
    QWidget *page = tools.currentTool();
    if (page == matchStack)
    {
      if (auto *t = dynamic_cast<FsPadTarget *>(matchStack->currentWidget()))
        used = t->padPressed(player, button);
    }
    else if (page == settings)
      used = settings->padPressed(player, button);
    /* View / Create / - : the next page in the sidebar */
    if (!used && button == FsPad::Back)
      tools.cycleTool(1);
  });
  pads->setActive(true);

  filter->restoreLastList();
  window.setDisabledGames(filter->disabled());
  /* Start on the main screen; Windows otherwise may pick another one */
  fs_center_on(&tools, QGuiApplication::primaryScreen());
  tools.show();

  /* Once the window has been drawn */
  QTimer::singleShot(0, &tools, [&]() {
    const qint64 shownMs = startTimer.elapsed();
    const QString line = QDateTime::currentDateTime().toString("hh:mm:ss.zzz  ") +
      QString("startup: window open %1 ms after launch (loading the program %2, setting up %3, "
              "folders and saves %4, %5 games %6, pages %7)")
        .arg(loadMs + shownMs).arg(loadMs).arg(setupMs).arg(savesMs - setupMs)
        .arg(window.games().size()).arg(gamesMs - savesMs).arg(shownMs - gamesMs);
    QFile logFile(baseDir + "/mixup.log");
    if (logFile.open(QIODevice::Append | QIODevice::Text))
      logFile.write((line + "\n").toUtf8());
    log->appendPlainText(line);
  });
  return app.exec();
}
