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
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QScreen>
#include <QStackedWidget>

#include <algorithm>
#include <iterator>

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

int main(int argc, char *argv[])
{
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

  /* derailleur's layout: a window of pages (New match, Game Filter,
   * Settings, Log), and the game in its own window once a match starts */
  FsWindow window(baseDir);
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
  QObject::connect(&window, &FsWindow::sessionEnded, newMatch, [matchStack, newMatch]() {
    matchStack->setCurrentWidget(newMatch);
    newMatch->refresh();
  });

  /* Controllers on Mix-Up's own screens: read only while no game is running */
  FsPad *pads = FsPad::instance();
  QObject::connect(&window, &FsWindow::menusActive, pads, &FsPad::setActive);
  QObject::connect(pads, &FsPad::pressed, &tools, [&, matchStack, settings](int player, int button) {
    if (window.wantsPad())
    {
      window.padPressed(player, button);
      return;
    }
    if (window.isVisible() || !tools.isVisible())
      return;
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
  return app.exec();
}
