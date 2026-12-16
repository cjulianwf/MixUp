#include "FsWindow.h"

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

  FsWindow window(baseDir);

  window.showMaximized();
  return app.exec();
}
