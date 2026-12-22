#ifndef FS_TOOL_WINDOW_H
#define FS_TOOL_WINDOW_H

#include <QWidget>

class QListWidget;
class QListWidgetItem;
class QStackedWidget;

/**
 * Mix-Up's main window: pages chosen from a sidebar, the same layout as
 * derailleur's DrToolWindow (Log, Start Game, Game Filter). The game itself
 * plays in its own window.
 */
class FsToolWindow : public QWidget
{
  Q_OBJECT

public:
  explicit FsToolWindow(QWidget *parent = nullptr);

  void addTool(const QString &name, QWidget *page);
  void selectTool(QWidget *page);
  void setToolEnabled(QWidget *page, bool enabled);
  QWidget *currentTool() const;
  /// Moves to the next (+1) or previous (-1) page in the sidebar
  void cycleTool(int step);

  /// While `window` is visible, attempts to close this window are ignored
  void setCloseBlocker(QWidget *window) { m_closeBlocker = window; }

protected:
  void closeEvent(QCloseEvent *e) override;

private:
  QListWidgetItem *toolRow(QWidget *page) const;

  QListWidget *m_sidebar = nullptr;
  QStackedWidget *m_stack = nullptr;
  QWidget *m_closeBlocker = nullptr;
};

#endif
