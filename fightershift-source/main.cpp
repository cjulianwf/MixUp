#include "FsGameFilter.h"
#include "FsHostPicker.h"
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
#include <QMessageBox>
#include <QScreen>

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

  /* Box art for the Start Game page: the player's own pictures */
  QDir().mkpath(baseDir + "/boxart");
  {
    QFile info(baseDir + "/boxart/README.txt");
    if (!info.exists() && info.open(QIODevice::WriteOnly))
    {
      QByteArray text =
        "Box art for the Start Game page\n"
        "===============================\n\n"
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

  /* Saves dropped in the saves folder, brought in before any game loads */
  saveLog += fs_import_saves(baseDir, fs_scan_roms(baseDir + "/roms", baseDir + "/profiles"));
  {
    QFile logFile(baseDir + "/mixup.log");
    if (!saveLog.isEmpty() && logFile.open(QIODevice::Append | QIODevice::Text))
      for (const QString &line : saveLog)
        logFile.write((QDateTime::currentDateTime().toString("hh:mm:ss.zzz  ") + line + "\n").toUtf8());
  }

  /* derailleur's layout: a window of pages (Log, Start Game, Game Filter), and
   * the game in its own window once a host is chosen */
  FsWindow window(baseDir);
  FsToolWindow tools;
  auto *log = new QPlainTextEdit();
  QStringList names;

  for (FsGame *g : window.games())
    names << g->rom().name;

  auto *picker = new FsHostPicker(baseDir, window.games());
  auto *filter = new FsGameFilter(names);

  log->setReadOnly(true);
  log->setMaximumBlockCount(5000);
  tools.addTool(QObject::tr("Log"), log);
  tools.addTool(QObject::tr("Start Game"), picker);
  tools.addTool(QObject::tr("Game Filter"), filter);
  tools.selectTool(picker);
  tools.setCloseBlocker(&window);

  QObject::connect(&window, &FsWindow::logLine, log, &QPlainTextEdit::appendPlainText);
  for (const QString &line : saveLog)
    log->appendPlainText(line);
  QObject::connect(filter, &FsGameFilter::filterChanged, &window, &FsWindow::setDisabledGames);
  QObject::connect(picker, &FsHostPicker::hostChosen, &window, [&](FsGame *host) {
    window.setDisabledGames(filter->disabled());
    picker->setEnabled(false);
    /* The game opens on the same screen as the Start Game window */
    if (!window.isVisible())
      fs_center_on(&window, tools.screen());
    window.showMaximized();
    window.raise();
    window.activateWindow();
    window.startWithHost(host);
  });
  QObject::connect(&window, &FsWindow::sessionEnded, picker, [&]() {
    picker->setEnabled(true);
    /* The picker stays open while playing, so it never gets a new show event:
     * clear SETUP NEEDED from games that finished setup */
    picker->refreshBadges();
  });

  filter->restoreLastList();
  window.setDisabledGames(filter->disabled());
  /* Start on the main screen; Windows otherwise may pick another one */
  fs_center_on(&tools, QGuiApplication::primaryScreen());
  tools.show();
  return app.exec();
}
