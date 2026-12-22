#include "FsPage.h"

#include "FsTheme.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QtMath>

int fs_nav_move(const QVector<FsPage::Item> &items, int cur, int dir)
{
  if (items.isEmpty())
    return -1;
  if (cur < 0 || cur >= items.size())
    return 0;
  const QRectF from = items[cur].rect;
  const QPointF c = from.center();
  int best = -1;
  qreal bestScore = 1e18;

  for (int i = 0; i < items.size(); i++)
  {
    if (i == cur || !items[i].enabled)
      continue;
    const QRectF r = items[i].rect;
    qreal along, across;
    /* Distance along the direction (must be ahead), and how far off the line */
    switch (dir)
    {
    case FsPad::Up:
      along = from.top() - r.bottom();
      across = qMax(0.0, qMax(r.left() - from.right(), from.left() - r.right()));
      if (r.center().y() >= c.y() - 1)
        continue;
      break;
    case FsPad::Down:
      along = r.top() - from.bottom();
      across = qMax(0.0, qMax(r.left() - from.right(), from.left() - r.right()));
      if (r.center().y() <= c.y() + 1)
        continue;
      break;
    case FsPad::Left:
      along = from.left() - r.right();
      across = qMax(0.0, qMax(r.top() - from.bottom(), from.top() - r.bottom()));
      if (r.center().x() >= c.x() - 1)
        continue;
      break;
    default:
      along = r.left() - from.right();
      across = qMax(0.0, qMax(r.top() - from.bottom(), from.top() - r.bottom()));
      if (r.center().x() <= c.x() + 1)
        continue;
      break;
    }
    /* Items in line win over closer ones off to the side */
    const qreal score = qMax(0.0, along) + across * 3.0 +
                        ((dir == FsPad::Up || dir == FsPad::Down) ? qAbs(r.center().x() - c.x()) * 0.15
                                                                  : qAbs(r.center().y() - c.y()) * 0.15);
    if (score < bestScore)
    {
      bestScore = score;
      best = i;
    }
  }
  return best < 0 ? cur : best;
}

FsPage::FsPage(QWidget *parent)
  : QWidget(parent)
{
  setMouseTracking(true);
  setFocusPolicy(Qt::StrongFocus);
  setAttribute(Qt::WA_OpaquePaintEvent);
  connect(FsThemeNotifier::instance(), &FsThemeNotifier::changed, this, &FsPage::relayout);
}

void FsPage::relayout()
{
  const int keep = m_focus >= 0 ? focusId() : m_defaultFocus;
  m_items.clear();
  m_contentHeight = buildItems(m_items, width(), height() - bottomReserve());
  m_focus = -1;
  for (int i = 0; i < m_items.size(); i++)
    if (m_items[i].id == keep && m_items[i].enabled)
      m_focus = i;
  if (m_focus < 0)
    for (int i = 0; i < m_items.size() && m_focus < 0; i++)
      if (m_items[i].enabled)
        m_focus = i;
  m_scroll = qBound(0.0, m_scroll, qMax(0.0, m_contentHeight - (height() - bottomReserve())));
  update();
}

int FsPage::focusId() const
{
  return m_focus >= 0 && m_focus < m_items.size() ? m_items[m_focus].id : -1;
}

void FsPage::setFocusId(int id)
{
  for (int i = 0; i < m_items.size(); i++)
    if (m_items[i].id == id)
    {
      m_focus = i;
      ensureVisible();
      update();
      return;
    }
}

const FsPage::Item *FsPage::item(int id) const
{
  for (const Item &it : m_items)
    if (it.id == id)
      return &it;
  return nullptr;
}

void FsPage::ensureVisible()
{
  if (m_focus < 0)
    return;
  const qreal view = height() - bottomReserve();
  const QRectF r = m_items[m_focus].rect;
  if (r.top() - 24 < m_scroll)
    m_scroll = qMax(0.0, r.top() - 24);
  else if (r.bottom() + 24 > m_scroll + view)
    m_scroll = qMin(qMax(0.0, m_contentHeight - view), r.bottom() + 24 - view);
}

bool FsPage::padPressed(int player, int button)
{
  if (button == FsPad::Up || button == FsPad::Down || button == FsPad::Left || button == FsPad::Right)
  {
    if (otherButton(player, button))
      return true;
    const int next = fs_nav_move(m_items, m_focus, button);
    if (next != m_focus)
    {
      m_focus = next;
      ensureVisible();
      update();
    }
    return true;
  }
  if (button == FsPad::A)
  {
    if (m_focus >= 0 && m_items[m_focus].enabled)
      activate(m_items[m_focus].id, player);
    return true;
  }
  return otherButton(player, button);
}

void FsPage::drawFocus(QPainter &p, const QRectF &r, const QColor &c) const
{
  const FsTheme &t = fs_theme();
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setBrush(Qt::NoBrush);
  if (t.glow)
  {
    QColor g = c;
    g.setAlpha(60);
    p.setPen(QPen(g, 7));
    p.drawRect(r.adjusted(-3, -3, 3, 3));
  }
  p.setPen(QPen(c, 2.5));
  const QRectF rr = r.adjusted(-3, -3, 3, 3);
  if (t.radius)
    p.drawRoundedRect(rr, t.radius * 0.7 + 3, t.radius * 0.7 + 3);
  else
    p.drawRect(rr);
  p.restore();
}

void FsPage::drawButton(QPainter &p, const QRectF &r, const QString &text, int id, bool accent, int glyph) const
{
  const FsTheme &t = fs_theme();
  const Item *it = item(id);
  const bool enabled = !it || it->enabled;
  const bool focused = isFocused(id);
  QColor fill = accent ? t.p1 : t.panel2;
  if (!enabled)
    fill = t.panel;
  fs_draw_panel(p, r, fill, accent ? fill : t.line);
  const QColor fg = !enabled ? t.muted : accent ? t.onAccent : t.text;
  qreal gx = 0;
  const qreal gh = qMin(26.0, r.height() * 0.55);
  QFont f = accent ? t.display(qMin(26.0, r.height() * 0.46)) : t.body(15, QFont::DemiBold);
  if (!accent)
    f.setPixelSize(qRound(qMin(15.0, r.height() * 0.36)));
  const QString label = accent ? t.displayText(text) : text;
  const qreal tw = QFontMetricsF(f).horizontalAdvance(label);
  const FsPad::Kind kind = FsPad::instance()->glyphKind(0);
  if (glyph >= 0)
    gx = fs_glyph_width(glyph, kind, gh) + 10;
  const qreal x0 = r.center().x() - (tw + gx) / 2;
  if (glyph >= 0)
    fs_draw_glyph(p, QRectF(x0, r.center().y() - gh / 2, gh, gh), glyph, kind);
  p.setFont(f);
  p.setPen(fg);
  p.drawText(QRectF(x0 + gx, r.top(), tw + 4, r.height()), Qt::AlignVCenter | Qt::AlignLeft, label);
  if (focused && enabled)
    drawFocus(p, r, accent ? t.text : t.p1);
}

void FsPage::drawChip(QPainter &p, const QRectF &r, const QString &text, int id, bool selected,
                      const QColor &selColor) const
{
  const FsTheme &t = fs_theme();
  const Item *it = item(id);
  const bool enabled = !it || it->enabled;
  const QColor sc = selColor.isValid() ? selColor : t.p1;
  fs_draw_panel(p, r, selected ? sc : t.panel2, selected ? sc : t.line);
  p.setFont(t.body(qMin(17.0, r.height() * 0.4), QFont::Bold));
  p.setPen(!enabled ? t.muted.darker(140) : selected ? t.onAccent : t.text);
  p.drawText(r, Qt::AlignCenter, text);
  if (isFocused(id) && enabled)
    drawFocus(p, r, selected ? t.text : sc);
}

void FsPage::drawLabel(QPainter &p, const QPointF &tl, const QString &text) const
{
  const FsTheme &t = fs_theme();
  QFont f = t.body(12, QFont::Bold);
  f.setLetterSpacing(QFont::AbsoluteSpacing, 1.6);
  p.setFont(f);
  p.setPen(t.muted);
  p.drawText(tl + QPointF(0, 12), text.toUpper());
}

void FsPage::paintEvent(QPaintEvent *)
{
  const FsTheme &t = fs_theme();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::TextAntialiasing);
  p.fillRect(rect(), t.bg);
  if (t.glow)
  {
    /* Arcade: faint scanlines across the screen */
    p.setPen(QColor(255, 255, 255, 7));
    for (int y = 0; y < height(); y += 4)
      p.drawLine(0, y, width(), y);
  }
  p.save();
  p.setClipRect(QRectF(0, 0, width(), height() - bottomReserve()));
  p.translate(0, -m_scroll);
  paintPage(p);
  p.restore();
}

void FsPage::resizeEvent(QResizeEvent *e)
{
  QWidget::resizeEvent(e);
  relayout();
}

void FsPage::showEvent(QShowEvent *e)
{
  QWidget::showEvent(e);
  relayout();
}

int FsPage::hitTest(const QPointF &pos) const
{
  if (pos.y() > height() - bottomReserve())
    return -1;
  const QPointF at = pos + QPointF(0, m_scroll);
  for (int i = 0; i < m_items.size(); i++)
    if (m_items[i].rect.contains(at))
      return i;
  return -1;
}

void FsPage::mouseMoveEvent(QMouseEvent *e)
{
  const int i = hitTest(e->position());
  setCursor(i >= 0 && m_items[i].enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
  if (i >= 0 && m_items[i].enabled && i != m_focus)
  {
    m_focus = i;
    update();
  }
}

void FsPage::mousePressEvent(QMouseEvent *e)
{
  const int i = hitTest(e->position());
  if (e->button() == Qt::LeftButton && i >= 0 && m_items[i].enabled)
  {
    m_focus = i;
    update();
    activate(m_items[i].id, 0);
  }
  else if (e->button() == Qt::RightButton)
    otherButton(0, FsPad::B);
}

void FsPage::wheelEvent(QWheelEvent *e)
{
  const qreal view = height() - bottomReserve();
  m_scroll = qBound(0.0, m_scroll - e->angleDelta().y() * 0.6, qMax(0.0, m_contentHeight - view));
  update();
}

void FsPage::keyPressEvent(QKeyEvent *e)
{
  int b = -1;
  switch (e->key())
  {
  case Qt::Key_Up: b = FsPad::Up; break;
  case Qt::Key_Down: b = FsPad::Down; break;
  case Qt::Key_Left: b = FsPad::Left; break;
  case Qt::Key_Right: b = FsPad::Right; break;
  case Qt::Key_Return:
  case Qt::Key_Enter:
  case Qt::Key_Space: b = FsPad::A; break;
  case Qt::Key_Escape:
  case Qt::Key_Backspace: b = FsPad::B; break;
  default: break;
  }
  if (b >= 0)
    padPressed(0, b);
  else
    QWidget::keyPressEvent(e);
}
