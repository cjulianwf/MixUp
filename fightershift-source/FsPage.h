#ifndef FS_PAGE_H
#define FS_PAGE_H

#include "FsUi.h"

#include <QVector>
#include <QWidget>

/**
 * A Mix-Up screen drawn in the current look, that a controller, the
 * keyboard (arrows, Enter, Esc) or the mouse can drive. Subclasses lay out
 * their buttons as items; moving with the D-pad or stick goes to the
 * nearest item in that direction.
 */
class FsPage : public QWidget, public FsPadTarget
{
  Q_OBJECT

public:
  explicit FsPage(QWidget *parent = nullptr);

  bool padPressed(int player, int button) override;

  struct Item
  {
    int id = 0;
    QRectF rect; // in page coordinates (before scrolling)
    bool enabled = true;
  };

protected:
  /// Lays out the items; returns how tall the page's content is
  virtual qreal buildItems(QVector<Item> &items, qreal width, qreal height) = 0;
  virtual void paintPage(QPainter &p) = 0;
  virtual void activate(int id, int player) = 0;
  /// Buttons other than moving and A; true if used
  virtual bool otherButton(int player, int button) { Q_UNUSED(player); Q_UNUSED(button); return false; }
  /// Space kept at the bottom that doesn't scroll (a hint bar)
  virtual qreal bottomReserve() const { return 0; }

  /// Lays the page out again (after something changed) and repaints
  void relayout();
  /// The item focused when the page first shows
  void setDefaultFocus(int id) { m_defaultFocus = id; }
  int focusId() const;
  void setFocusId(int id);
  const Item *item(int id) const;
  bool isFocused(int id) const { return focusId() == id; }
  qreal scrollY() const { return m_scroll; }
  /// A focus ring around `r` in the player's colour
  void drawFocus(QPainter &p, const QRectF &r, const QColor &c) const;
  /// A standard button (focused / accent)
  void drawButton(QPainter &p, const QRectF &r, const QString &text, int id, bool accent = false,
                  int glyph = -1) const;
  /// A choice chip (selected / focused)
  void drawChip(QPainter &p, const QRectF &r, const QString &text, int id, bool selected,
                const QColor &selColor = QColor()) const;
  /// A small heading
  void drawLabel(QPainter &p, const QPointF &topLeft, const QString &text) const;

  void paintEvent(QPaintEvent *) override;
  void resizeEvent(QResizeEvent *) override;
  void mouseMoveEvent(QMouseEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void wheelEvent(QWheelEvent *) override;
  void keyPressEvent(QKeyEvent *) override;
  void showEvent(QShowEvent *) override;

private:
  void ensureVisible();
  int hitTest(const QPointF &pos) const;

  QVector<Item> m_items;
  int m_focus = -1; // index in m_items
  int m_defaultFocus = -1;
  qreal m_scroll = 0;
  qreal m_contentHeight = 0;
  bool m_mouseFocus = false; // focus came from the mouse: no ring until a pad/key is used
};

/// The item to move to from `cur` in direction FsPad::Up/Down/Left/Right
int fs_nav_move(const QVector<FsPage::Item> &items, int cur, int dir);

#endif
