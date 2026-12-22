#include "FsNewMatch.h"

#include "FsTheme.h"

#include <QPainter>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QWheelEvent>

enum
{
  IdResume = 1,
  IdDiscard,
  IdSwap,
  IdCpu,
  IdTakeTurns,
  IdBlind,
  IdGo,
  IdTarget,
  IdPool
};

static const qreal RowH = 40;

FsNewMatch::FsNewMatch(const QString &baseDir, std::function<int()> gamesAvailable, QWidget *parent)
  : FsPage(parent)
  , m_baseDir(baseDir)
  , m_gamesAvailable(std::move(gamesAvailable))
{
  m_target = fs_setting_default_target();
  m_pool = fs_setting_default_pool();
  m_blind = fs_setting_blind_picks();
  m_hints = new FsHintBar(this);
  m_hints->setHints({ { FsPad::A, "Select" }, { FsPad::Y, "Swap players" }, { FsPad::Start, "Pick games" } });
  connect(FsPad::instance(), &FsPad::padsChanged, this, [this]() { update(); m_hints->update(); });
  setDefaultFocus(IdGo);
  refresh();
}

void FsNewMatch::setChoices(int target, int pool, bool blind)
{
  m_target = target;
  m_pool = pool;
  m_blind = blind;
  relayout();
}

void FsNewMatch::refresh()
{
  m_hasResume = FsMatch::load(m_baseDir, &m_saved, false);
  relayout();
}

void FsNewMatch::resizeEvent(QResizeEvent *e)
{
  closeList();
  m_hints->setGeometry(0, height() - 56, width(), 56);
  FsPage::resizeEvent(e);
}

void FsNewMatch::showEvent(QShowEvent *e)
{
  m_hasResume = FsMatch::load(m_baseDir, &m_saved, false);
  FsPage::showEvent(e);
}

int FsNewMatch::maxPool() const
{
  const int n = m_gamesAvailable ? m_gamesAvailable() : 0;
  return qMin(20, n - n % 2);
}

qreal FsNewMatch::buildItems(QVector<Item> &items, qreal w, qreal h)
{
  const qreal m = w < 900 ? 28 : 44;
  qreal y = 122;
  m_leftX = m;

  if (m_hasResume)
  {
    m_banner = QRectF(m, y, w - 2 * m, 74);
    items.append({ IdResume, QRectF(m_banner.right() - 312, y + 14, 170, 46) });
    items.append({ IdDiscard, QRectF(m_banner.right() - 132, y + 14, 116, 46) });
    y += 96;
  }
  else
    m_banner = QRectF();
  m_top = y;

  const qreal lw = qBound(250.0, (w - 2 * m) * 0.34, 380.0);
  m_rightX = m + lw + 36;
  const qreal rw = w - m - m_rightX;

  /* Players */
  m_p1 = QRectF(m, y + 26, lw, 84);
  m_p2 = QRectF(m, y + 26 + 96, lw, 84);
  items.append({ IdSwap, QRectF(m, y + 26 + 194, lw, 48) });
  items.append({ IdCpu, QRectF(m, y + 26 + 256, lw, 70), false });

  /* First to, and pool size: a dropdown each, side by side */
  const int mp = maxPool();
  const qreal dw = (rw - 12) / 2;
  m_targetBox = QRectF(m_rightX, y, dw, 26 + 56);
  m_poolBox = QRectF(m_rightX + dw + 12, y, dw, 26 + 56);
  items.append({ IdTarget, QRectF(m_targetBox.left(), y + 26, dw, 56) });
  items.append({ IdPool, QRectF(m_poolBox.left(), y + 26, dw, 56), mp >= 2 });
  qreal ry = m_targetBox.bottom() + 26 + 18;

  /* Pick mode */
  m_modeBox = QRectF(m_rightX, ry, rw, 26 + 84);
  const qreal ow = (rw - 12) / 2;
  items.append({ IdTakeTurns, QRectF(m_rightX, ry + 26, ow, 84) });
  items.append({ IdBlind, QRectF(m_rightX + ow + 12, ry + 26, ow, 84) });
  ry = m_modeBox.bottom() + 22;

  const qreal leftBottom = y + 26 + 256 + 70;
  const qreal goY = qMax(qMax(ry, leftBottom + 22), h - 40 - 64);
  items.append({ IdGo, QRectF(w - m - 320, goY, 320, 64), mp >= 2 });

  return goY + 64 + 30;
}

void FsNewMatch::drawPlayer(QPainter &p, const QRectF &r, int player) const
{
  const FsTheme &t = fs_theme();
  const QColor c = player == 0 ? t.p1 : t.p2;
  FsPad *pad = FsPad::instance();
  const bool joined = player < pad->count();

  fs_draw_panel(p, r, t.panel, t.line);
  /* Colour strip on the outer edge */
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  p.setBrush(c);
  p.drawRect(QRectF(r.left(), r.top() + (t.radius ? 10 : 0), 5, r.height() - (t.radius ? 20 : 0)));
  p.restore();

  fs_draw_display(p, QRectF(r.left() + 22, r.top(), 70, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                  player == 0 ? "P1" : "P2", 40, c);
  p.setFont(t.body(15, QFont::DemiBold));
  p.setPen(t.text);
  QString line1, line2;
  if (joined)
  {
    line1 = pad->name(player);
    line2 = QString("Joined · %1").arg(pad->kind(player) == FsPad::PlayStation ? "PlayStation buttons"
                                        : pad->kind(player) == FsPad::Nintendo  ? "Nintendo buttons"
                                                                                : "Xbox buttons");
  }
  else if (player == 0)
  {
    line1 = "Keyboard and mouse";
    line2 = "Plug in a controller to join";
  }
  else
  {
    line1 = "Waiting for a controller";
    line2 = "Plug one in to join";
  }
  const QRectF tr(r.left() + 96, r.top() + 16, r.width() - 110, 26);
  p.drawText(tr, Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(p.font()).elidedText(line1, Qt::ElideRight, int(tr.width())));
  p.setFont(t.body(13));
  p.setPen(joined ? t.good : t.muted);
  p.drawText(QRectF(r.left() + 96, r.top() + 44, r.width() - 110, 22), Qt::AlignLeft | Qt::AlignVCenter, line2);
}

void FsNewMatch::paintPage(QPainter &p)
{
  const FsTheme &t = fs_theme();
  const qreal w = width();
  const qreal m = m_leftX;

  fs_draw_display(p, QRectF(m, 26, w - 2 * m, 60), Qt::AlignLeft | Qt::AlignVCenter, "New match", 52, t.text);
  p.setFont(t.body(15));
  p.setPen(t.muted);
  p.drawText(QRectF(m, 84, w - 2 * m, 24), Qt::AlignLeft | Qt::AlignVCenter,
             "Set it up, then each player picks their half of the games.");

  /* Resume */
  if (!m_banner.isNull())
  {
    fs_draw_panel(p, m_banner, t.panel2, t.gold, 1.5);
    p.setFont(t.body(16, QFont::Bold));
    p.setPen(t.text);
    p.drawText(QRectF(m_banner.left() + 22, m_banner.top() + 12, m_banner.width() - 360, 26),
               Qt::AlignLeft | Qt::AlignVCenter, "Pick up where you left off");
    p.setFont(t.body(14));
    p.setPen(t.muted);
    p.drawText(QRectF(m_banner.left() + 22, m_banner.top() + 38, m_banner.width() - 360, 24),
               Qt::AlignLeft | Qt::AlignVCenter,
               QString("P1 %1 - %2 P2  ·  First to %3  ·  %4 game%5 played")
                 .arg(m_saved.score[0]).arg(m_saved.score[1]).arg(m_saved.target).arg(m_saved.gamesPlayed)
                 .arg(m_saved.gamesPlayed == 1 ? "" : "s"));
    drawButton(p, item(IdResume)->rect, "Resume match", IdResume, false);
    drawButton(p, item(IdDiscard)->rect, "Discard", IdDiscard, false);
  }

  /* Players */
  drawLabel(p, QPointF(m, m_top), "Players");
  drawPlayer(p, m_p1, 0);
  drawPlayer(p, m_p2, 1);
  drawButton(p, item(IdSwap)->rect, "Swap P1 and P2", IdSwap, false, FsPad::Y);
  {
    const QRectF r = item(IdCpu)->rect;
    fs_draw_panel(p, r, t.bg, t.line);
    p.setFont(t.body(15, QFont::DemiBold));
    p.setPen(t.muted);
    p.drawText(r.adjusted(18, 12, -120, -34), Qt::AlignLeft | Qt::AlignVCenter, "1 Player vs CPU");
    p.setFont(t.body(12.5));
    p.drawText(r.adjusted(18, 36, -120, -10), Qt::AlignLeft | Qt::AlignVCenter, "Play alone against the computer");
    const QRectF tag(r.right() - 116, r.center().y() - 13, 100, 26);
    fs_draw_panel(p, tag, t.panel2, t.line);
    p.setFont(t.body(11.5, QFont::Bold));
    p.setPen(t.text);
    p.drawText(tag, Qt::AlignCenter, "COMING SOON");
  }

  /* First to, pool size */
  const int mp = maxPool();
  drawLabel(p, m_targetBox.topLeft(), "First to");
  drawDropdown(p, IdTarget, QString("%1 wins").arg(m_target));
  drawLabel(p, m_poolBox.topLeft(), "Games in the pool");
  drawDropdown(p, IdPool, mp >= 2 ? QString("%1 games").arg(qMin(m_pool, mp)) : QString("Not enough games"));
  p.setFont(t.body(13));
  p.setPen(t.muted);
  const int avail = m_gamesAvailable ? m_gamesAvailable() : 0;
  p.drawText(QRectF(m_rightX, m_targetBox.bottom() + 6, m_targetBox.width() * 2 + 12, 22),
             Qt::AlignLeft | Qt::AlignVCenter,
             mp < 2 ? QString("Add at least 2 games to the roms folder (or tick them in Game Filter) to play.")
                    : QString("%1 picks each  ·  %2 games to choose from").arg(qMin(m_pool, mp) / 2).arg(avail));

  /* Pick mode */
  drawLabel(p, m_modeBox.topLeft(), "How you pick");
  auto mode = [&](int id, const QString &title, const QString &sub, bool sel) {
    const QRectF r = item(id)->rect;
    fs_draw_panel(p, r, sel ? t.panel2 : t.panel, sel ? t.p1 : t.line, sel ? 2 : 1);
    p.setFont(t.body(16, QFont::Bold));
    p.setPen(t.text);
    p.drawText(r.adjusted(18, 14, -40, -44), Qt::AlignLeft | Qt::AlignVCenter, title);
    p.setFont(t.body(13));
    p.setPen(t.muted);
    p.drawText(r.adjusted(18, 40, -14, -8), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, sub);
    /* Radio dot */
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(sel ? t.p1 : t.muted, 2));
    p.setBrush(Qt::NoBrush);
    const QPointF c(r.right() - 24, r.top() + 27);
    p.drawEllipse(c, 9, 9);
    if (sel)
    {
      p.setPen(Qt::NoPen);
      p.setBrush(t.p1);
      p.drawEllipse(c, 5, 5);
    }
    p.restore();
    if (isFocused(id))
      drawFocus(p, r, t.p1);
  };
  mode(IdTakeTurns, "Take turns", "P1 picks, then P2. A game that's taken is off the board.", !m_blind);
  mode(IdBlind, "Blind picks", "Both pick at the same time. Nobody sees the picks until the reveal.", m_blind);

  drawButton(p, item(IdGo)->rect, "Pick games", IdGo, true, FsPad::Start);

  /* The open list, over everything else */
  if (m_open)
  {
    const QRectF lr = listRect();
    fs_draw_panel(p, lr, t.panel2, t.p1, 2);
    const int chosen = m_open == IdTarget ? m_target : qMin(m_pool, mp);
    for (int i = 0; i < visibleRows(); i++)
    {
      const int row = m_first + i;
      const int value = rowValue(row);
      const QRectF r(lr.left() + 6, lr.top() + 6 + i * RowH, lr.width() - 12, RowH);
      if (row == m_row)
        fs_draw_panel(p, r, t.p1, t.p1);
      p.setFont(t.body(16, value == chosen ? QFont::Bold : QFont::Normal));
      p.setPen(row == m_row ? t.onAccent : t.text);
      p.drawText(r.adjusted(14, 0, -40, 0), Qt::AlignLeft | Qt::AlignVCenter,
                 QString(m_open == IdTarget ? "%1 wins" : "%1 games").arg(value));
      if (value == chosen)
        p.drawText(r.adjusted(0, 0, -14, 0), Qt::AlignRight | Qt::AlignVCenter, QString::fromUtf8("✓"));
    }
    /* More above or below */
    p.setFont(t.body(11));
    p.setPen(t.muted);
    if (m_first > 0)
      p.drawText(QRectF(lr.left(), lr.top() - 2, lr.width(), 10), Qt::AlignCenter, QString::fromUtf8("▲"));
    if (m_first + visibleRows() < rowCount())
      p.drawText(QRectF(lr.left(), lr.bottom() - 8, lr.width(), 10), Qt::AlignCenter, QString::fromUtf8("▼"));
  }
}

void FsNewMatch::drawDropdown(QPainter &p, int id, const QString &value) const
{
  const FsTheme &t = fs_theme();
  const Item *it = item(id);
  const QRectF r = it->rect;
  const bool open = m_open == id;
  fs_draw_panel(p, r, t.panel2, open ? t.p1 : t.line, open ? 2 : 1);
  p.setFont(t.body(19, QFont::Bold));
  p.setPen(it->enabled ? t.text : t.muted);
  p.drawText(r.adjusted(18, 0, -44, 0), Qt::AlignLeft | Qt::AlignVCenter, value);
  /* Chevron */
  p.save();
  p.setPen(QPen(it->enabled ? t.p1 : t.muted, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  const QPointF c(r.right() - 26, r.center().y());
  const qreal dy = open ? -3.5 : 3.5;
  p.drawPolyline(QPolygonF({ c + QPointF(-7, -dy), c + QPointF(0, dy), c + QPointF(7, -dy) }));
  p.restore();
  if (isFocused(id) && !open && it->enabled)
    drawFocus(p, r, t.p1);
}

int FsNewMatch::rowCount() const
{
  return m_open == IdTarget ? 20 : maxPool() / 2;
}

int FsNewMatch::rowValue(int row) const
{
  return (row + 1) * (m_open == IdTarget ? 5 : 2);
}

int FsNewMatch::visibleRows() const
{
  const Item *it = item(m_open);
  if (!it)
    return 0;
  const qreal room = height() - bottomReserve() + scrollY() - (it->rect.bottom() + 6) - 24;
  return qBound(1, int(room / RowH), qMin(8, rowCount()));
}

QRectF FsNewMatch::listRect() const
{
  const Item *it = item(m_open);
  if (!it)
    return QRectF();
  return QRectF(it->rect.left(), it->rect.bottom() + 6, it->rect.width(), visibleRows() * RowH + 12);
}

int FsNewMatch::rowAt(const QPointF &pos) const
{
  const QPointF at = pos + QPointF(0, scrollY());
  const QRectF lr = listRect();
  if (!lr.contains(at))
    return -1;
  const int i = int((at.y() - lr.top() - 6) / RowH);
  return i >= 0 && i < visibleRows() ? m_first + i : -1;
}

void FsNewMatch::openList(int id)
{
  m_open = id;
  if (rowCount() < 1)
  {
    m_open = 0;
    return;
  }
  const int value = id == IdTarget ? m_target : m_pool;
  m_first = 0;
  showRow(value / (id == IdTarget ? 5 : 2) - 1);
  m_hints->setHints({ { FsPad::A, "Choose" }, { FsPad::B, "Close" } });
  update();
}

void FsNewMatch::closeList()
{
  if (!m_open)
    return;
  m_open = 0;
  m_hints->setHints({ { FsPad::A, "Select" }, { FsPad::Y, "Swap players" }, { FsPad::Start, "Pick games" } });
  update();
}

void FsNewMatch::showRow(int row)
{
  m_row = qBound(0, row, rowCount() - 1);
  const int n = visibleRows();
  if (m_row < m_first)
    m_first = m_row;
  else if (m_row >= m_first + n)
    m_first = m_row - n + 1;
  m_first = qBound(0, m_first, qMax(0, rowCount() - n));
  update();
}

void FsNewMatch::chooseRow(int row)
{
  if (m_open == IdTarget)
    m_target = rowValue(row);
  else
    m_pool = rowValue(row);
  closeList();
}

bool FsNewMatch::padPressed(int player, int button)
{
  if (!m_open)
    return FsPage::padPressed(player, button);
  /* While the list is open every press belongs to it */
  if (button == FsPad::Up)
    showRow(m_row - 1);
  else if (button == FsPad::Down)
    showRow(m_row + 1);
  else if (button == FsPad::LB || button == FsPad::Left)
    showRow(m_row - visibleRows());
  else if (button == FsPad::RB || button == FsPad::Right)
    showRow(m_row + visibleRows());
  else if (button == FsPad::A)
    chooseRow(m_row);
  else if (button == FsPad::B)
    closeList();
  return true;
}

void FsNewMatch::mouseMoveEvent(QMouseEvent *e)
{
  if (!m_open)
  {
    FsPage::mouseMoveEvent(e);
    return;
  }
  const int row = rowAt(e->position());
  setCursor(row >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
  if (row >= 0 && row != m_row)
  {
    m_row = row;
    update();
  }
}

void FsNewMatch::mousePressEvent(QMouseEvent *e)
{
  if (!m_open)
  {
    FsPage::mousePressEvent(e);
    return;
  }
  const int row = rowAt(e->position());
  if (e->button() == Qt::LeftButton && row >= 0)
    chooseRow(row);
  else if (!listRect().contains(e->position() + QPointF(0, scrollY())))
    closeList(); /* a click outside only closes it */
}

void FsNewMatch::wheelEvent(QWheelEvent *e)
{
  if (!m_open)
  {
    FsPage::wheelEvent(e);
    return;
  }
  const int step = e->angleDelta().y() > 0 ? -1 : e->angleDelta().y() < 0 ? 1 : 0;
  m_first = qBound(0, m_first + step, qMax(0, rowCount() - visibleRows()));
  m_row = qBound(m_first, m_row, m_first + visibleRows() - 1);
  update();
}

void FsNewMatch::hideEvent(QHideEvent *e)
{
  closeList();
  FsPage::hideEvent(e);
}

void FsNewMatch::activate(int id, int player)
{
  Q_UNUSED(player);
  if (id == IdTarget || id == IdPool)
    openList(id);
  else if (id == IdTakeTurns)
    m_blind = false;
  else if (id == IdBlind)
    m_blind = true;
  else if (id == IdSwap)
    FsPad::instance()->swapPlayers();
  else if (id == IdResume)
  {
    emit resumeMatch();
    return;
  }
  else if (id == IdDiscard)
  {
    FsMatch::clearSaved(m_baseDir);
    m_hasResume = false;
    relayout();
    return;
  }
  else if (id == IdGo)
  {
    const int pool = qMin(m_pool, maxPool());
    if (pool >= 2)
      emit pickGames(m_target, pool, m_blind);
    return;
  }
  update();
}

bool FsNewMatch::otherButton(int player, int button)
{
  if (button == FsPad::Y)
  {
    activate(IdSwap, player);
    return true;
  }
  if (button == FsPad::Start)
  {
    activate(IdGo, player);
    return true;
  }
  return false;
}
