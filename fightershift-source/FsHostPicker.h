#ifndef FS_HOST_PICKER_H
#define FS_HOST_PICKER_H

#include <QList>
#include <QScrollArea>
#include <functional>

class FsGame;
class QGridLayout;
class QToolButton;

/**
 * "Start Game" page, after derailleur's DrHostPicker: a button per game in the
 * roms list, plus any other game found in the roms folder. Click one to start
 * the session with it as round 1. Games whose files are missing are greyed out
 * with a "?", and clicking one says which files are missing.
 */
class FsHostPicker : public QScrollArea
{
  Q_OBJECT

public:
  FsHostPicker(const QString &baseDir, const QList<FsGame *> &games, QWidget *parent = nullptr);

signals:
  void hostChosen(FsGame *game);

private:
  void addButton(const QString &name, const QString &system, const QString &romPath,
    const QString &core, FsGame *game);

  QString m_baseDir;
  QWidget *m_page = nullptr;
  QGridLayout *m_grid = nullptr;
  int m_count = 0;
};

#endif
