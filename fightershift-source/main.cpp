#include "FsGameFilter.h"
#include "FsHostPicker.h"
#include "FsToolWindow.h"
#include "FsWindow.h"

#include <QPlainTextEdit>

#include <QApplication>
#include <QIcon>
#include <QDir>
#include <QFile>
#include <QMessageBox>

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
  QObject::connect(filter, &FsGameFilter::filterChanged, &window, &FsWindow::setDisabledGames);
  QObject::connect(picker, &FsHostPicker::hostChosen, &window, [&](FsGame *host) {
    window.setDisabledGames(filter->disabled());
    picker->setEnabled(false);
    window.showMaximized();
    window.raise();
    window.activateWindow();
    window.startWithHost(host);
  });
  QObject::connect(&window, &FsWindow::sessionEnded, picker, [&]() { picker->setEnabled(true); });

  filter->restoreLastList();
  window.setDisabledGames(filter->disabled());
  tools.show();
  return app.exec();
}
