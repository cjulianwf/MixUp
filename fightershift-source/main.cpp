#include "FsWindow.h"

#include <QApplication>
#include <QIcon>
#include <QDir>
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

  FsWindow window(baseDir);

  window.showMaximized();
  return app.exec();
}
