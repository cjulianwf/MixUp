#ifndef FS_HOST_PICKER_H
#define FS_HOST_PICKER_H

#include <QList>
#include <QScrollArea>
#include <functional>

class FsGame;
class QGridLayout;
class QVBoxLayout;

/**
 * "Start Game" page, after derailleur's DrHostPicker: a button per game, click
 * one to start the session with it as round 1. Games are grouped by system.
 * Under each system, the games whose files are missing are folded into one
 * "N more ... games you don't have" line; opened, they show greyed out with a
 * "?", and clicking one says which files are missing.
 *
 * A button shows the game's box art when the boxart folder has a picture for
 * it, otherwise a card with the game's name on its system's colour. A game
 * whose one-time setup isn't finished gets a "SETUP NEEDED" band across it.
 */
class FsHostPicker : public QScrollArea
{
  Q_OBJECT

public:
  FsHostPicker(const QString &baseDir, const QList<FsGame *> &games, QWidget *parent = nullptr);

signals:
  void hostChosen(FsGame *game);

protected:
  void showEvent(QShowEvent *event) override;

public:
  /// Redraws every game's badges (SETUP NEEDED, missing files)
  void refreshBadges();

private:
  struct Entry
  {
    QString name;
    QString romPath;
    QString core;
    FsGame *game = nullptr;
  };
  struct Section
  {
    QString system;
    QList<Entry> owned;
    QList<Entry> missing;
  };

  void addSection(QVBoxLayout *layout, const Section &section);
  void addButton(QGridLayout *grid, int index, const QString &system, const Entry &entry);
  QIcon boxArt(const QString &name, const QString &romPath) const;

  QString m_baseDir;
  QWidget *m_page = nullptr;
  QList<std::function<void()>> m_refreshers; /* redraw each button's state */
  QHash<QString, QString> m_boxArt; /* match key -> picture path */
};

#endif
