#ifndef FS_GAME_FILTER_H
#define FS_GAME_FILTER_H

#include <QSet>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QTreeWidget;
class QTreeWidgetItem;

/**
 * "Game Filter" page, after derailleur's DrMinigameFilter: every game found in
 * the roms folder with a checkbox. Unticked games are left out of the pool.
 * Selections can be saved as named lists (one JSON file each in game_lists/),
 * picked from the List dropdown, and deleted. The list chosen last is selected
 * again at the next start.
 */
class FsGameFilter : public QWidget
{
  Q_OBJECT

public:
  explicit FsGameFilter(const QStringList &games, QWidget *parent = nullptr);

  QSet<QString> disabled() const;

  /// Select the list chosen last session, as derailleur's restoreLastList
  void restoreLastList();

signals:
  void filterChanged(const QSet<QString> &disabled);

private:
  QStringList listNames() const;
  bool readList(const QString &name, QSet<QString> &disabled) const;
  bool writeList(const QString &name) const;
  void reloadLists(const QString &name);
  void applyDisabled(const QSet<QString> &disabled);
  void onListSelected(int index);
  void onItemChanged(QTreeWidgetItem *item, int column);
  void saveList();
  void deleteList();

  QComboBox *m_lists = nullptr;
  QTreeWidget *m_tree = nullptr;
  bool m_applying = false;
  QSet<QString> m_hidden; // unticked games in a list that aren't in roms here
};

#endif
