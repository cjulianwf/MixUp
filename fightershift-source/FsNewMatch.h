#ifndef FS_NEW_MATCH_H
#define FS_NEW_MATCH_H

#include "FsMatch.h"
#include "FsPage.h"

#include <functional>

class FsHintBar;

/**
 * New match: who's playing, first to how many, how many games in the pool
 * (even, so each player picks half), and how the picks are made (take
 * turns, or blind). Also offers to pick up a match that was cut short.
 */
class FsNewMatch : public FsPage
{
  Q_OBJECT

public:
  FsNewMatch(const QString &baseDir, std::function<int()> gamesAvailable, QWidget *parent = nullptr);

  int target() const { return m_target; }
  int pool() const { return m_pool; }
  bool blind() const { return m_blind; }
  void setChoices(int target, int pool, bool blind);
  bool padPressed(int player, int button) override;
  /// Re-reads whether there is a match to resume
  void refresh();

signals:
  void pickGames(int target, int pool, bool blind);
  void resumeMatch();

protected:
  qreal buildItems(QVector<Item> &items, qreal width, qreal height) override;
  void paintPage(QPainter &p) override;
  void activate(int id, int player) override;
  bool otherButton(int player, int button) override;
  qreal bottomReserve() const override { return 56; }
  void resizeEvent(QResizeEvent *e) override;
  void showEvent(QShowEvent *e) override;
  void hideEvent(QHideEvent *e) override;
  void mouseMoveEvent(QMouseEvent *e) override;
  void mousePressEvent(QMouseEvent *e) override;
  void wheelEvent(QWheelEvent *e) override;

private:
  int maxPool() const;
  void drawPlayer(QPainter &p, const QRectF &r, int player) const;
  void drawDropdown(QPainter &p, int id, const QString &value) const;

  /* The open dropdown list, if any */
  void openList(int id);
  void closeList();
  void chooseRow(int row);
  void showRow(int row); // highlight it and scroll it into view
  int rowCount() const;
  int rowValue(int row) const;
  int visibleRows() const;
  QRectF listRect() const; // page coordinates
  int rowAt(const QPointF &pos) const; // widget coordinates, -1 outside

  QString m_baseDir;
  std::function<int()> m_gamesAvailable;
  FsHintBar *m_hints = nullptr;
  int m_target = 5;
  int m_pool = 6;
  bool m_blind = false;
  bool m_hasResume = false;
  FsMatch m_saved;

  /* Layout, from buildItems */
  QRectF m_banner, m_p1, m_p2, m_targetBox, m_poolBox, m_modeBox;

  int m_open = 0;  // id of the open dropdown, 0 when closed
  int m_row = 0;   // highlighted row
  int m_first = 0; // first row shown
  qreal m_leftX = 40, m_rightX = 400, m_top = 120;
};

#endif
