#include "FsMatchScreens.h"

#include "FsGame.h"
#include "FsTheme.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QScreen>
#include <QtMath>

#define FS_READY_AUTO_MS 5000
#define FS_SCOREBAR_MS 4500
#define FS_SCOREBAR_FADE_MS 450

/* ================================================================ ready */

FsReady::FsReady(QWidget *parent, bool overlay)
  : QWidget(parent, overlay ? Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                                Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput |
                                Qt::NoDropShadowWindowHint
                            : Qt::WindowFlags())
  , m_overlay(overlay)
{
  if (overlay)
  {
    /* The game draws in a native window, so only another window can go
     * over it (as the score bar does) */
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFocusPolicy(Qt::NoFocus);
  }
  else
  {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
  }
  for (int i = 0; i < 2; i++)
  {
    m_art[i] = new FsControllerArt(this);
    m_art[i]->setAttribute(Qt::WA_TransparentForMouseEvents);
  }
  m_hints = new FsHintBar(this);
  m_tick.setInterval(50);
  connect(&m_tick, &QTimer::timeout, this, [this]() {
    if (m_auto && m_clock.elapsed() >= FS_READY_AUTO_MS)
      finish();
    else
      update();
  });
  connect(FsThemeNotifier::instance(), &FsThemeNotifier::changed, this, qOverload<>(&QWidget::update));
}

FsPad::Kind FsReady::kindFor(int port) const
{
  return FsPad::instance()->glyphKind(m_pads[port] >= 0 ? m_pads[port] : port);
}

void FsReady::setGame(FsGame *game, int number, const FsMatch &match, const int pads[2])
{
  const FsTheme &t = fs_theme();
  m_game = game;
  m_number = number;
  m_match = match;
  m_pads[0] = pads[0];
  m_pads[1] = pads[1];
  m_ready[0] = m_ready[1] = false;
  m_done = false;
  m_controls = fs_controls_for(game);
  m_auto = fs_setting_ready_start() == FsReadyAfter5s;

  QList<int> lit;
  for (const FsControlRow &r : m_controls.rows)
    for (int b : r.buttons)
      if (!lit.contains(b))
        lit << b;
  /* Holding Select asks for the controls, whatever the ready-up setting */
  const bool show = m_overlay || fs_setting_show_controls();
  for (int i = 0; i < 2; i++)
  {
    m_art[i]->setKind(kindFor(i));
    m_art[i]->setAccent(i == 0 ? t.p1 : t.p2);
    m_art[i]->setLit(lit);
    m_art[i]->setVisible(show);
  }
  m_hints->setPlayer(0);
  m_hints->setHints({ { FsPad::A, "Ready" }, { FsPad::Start, "Start now" } });
  m_hints->setRightText("F5 / F6: score by hand   ·   F11: full screen");
  m_clock.start();
  if (m_overlay)
  {
    m_auto = false;
    m_hints->hide();
  }
  else
    m_tick.start();
  layoutArt();
  update();
}

void FsReady::showOver(QWidget *over, FsGame *game, int number, const FsMatch &match, const int pads[2])
{
  setGeometry(QRect(over->mapToGlobal(QPoint(0, 0)), over->size()));
  setGame(game, number, match, pads);
  show();
  raise();
}

void FsReady::hideEvent(QHideEvent *e)
{
  m_tick.stop();
  QWidget::hideEvent(e);
}

void FsReady::finish()
{
  if (m_done)
    return;
  m_done = true;
  m_tick.stop();
  emit go();
}

bool FsReady::padPressed(int port, int button)
{
  if (m_done)
    return true;
  if (button == FsPad::Start)
  {
    finish();
    return true;
  }
  if (button == FsPad::A && port >= 0 && port < 2)
  {
    m_ready[port] = true;
    /* With one controller (or none), one press is enough */
    if ((m_ready[0] && m_ready[1]) || FsPad::instance()->count() < 2)
      finish();
    update();
    return true;
  }
  return false;
}

void FsReady::keyPressEvent(QKeyEvent *e)
{
  if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space)
    finish();
  else
    QWidget::keyPressEvent(e);
}

void FsReady::mousePressEvent(QMouseEvent *)
{
  finish();
}

void FsReady::resizeEvent(QResizeEvent *)
{
  layoutArt();
}

void FsReady::layoutArt()
{
  const qreal w = width(), h = height();
  const qreal m = w < 1000 ? 24 : 44;
  const qreal top = 168;
  const qreal ph = h - top - 56 - 92;
  const qreal pw = (w - 3 * m) / 2;
  m_panel[0] = QRectF(m, top, pw, ph);
  m_panel[1] = QRectF(2 * m + pw, top, pw, ph);
  m_hints->setGeometry(0, int(h - 56), int(w), 56);

  /* The controller takes the top of the panel, the button list the rest */
  const int rows = m_controls.gameSpecific ? m_controls.rows.size() : (m_controls.rows.size() + 1) / 2;
  const qreal listH = 30 + rows * 34;
  for (int i = 0; i < 2; i++)
  {
    const QRectF r = m_panel[i];
    qreal artW = qMin(r.width() - 48, 400.0);
    qreal artH = artW * 230 / 380;
    const qreal room = r.height() - 70 - listH - 16;
    if (artH > room)
    {
      artH = qMax(110.0, room);
      artW = artH * 380 / 230;
    }
    m_art[i]->setGeometry(QRect(int(r.center().x() - artW / 2), int(r.top() + 66), int(artW), int(artH)));
  }
}

void FsReady::paintPanel(QPainter &p, const QRectF &r, int port)
{
  const FsTheme &t = fs_theme();
  const QColor c = port == 0 ? t.p1 : t.p2;
  const FsPad::Kind kind = kindFor(port);
  const bool ready = m_ready[port];

  fs_draw_panel(p, r, t.panel, ready ? t.good : t.line, ready ? 2 : 1);
  /* Colour along the top */
  p.save();
  QPainterPath clip;
  clip.addRoundedRect(r, t.radius, t.radius);
  p.setClipPath(clip);
  QLinearGradient g(r.topLeft(), r.topLeft() + QPointF(0, 120));
  QColor c1 = c;
  c1.setAlpha(t.glow ? 60 : 40);
  QColor c2 = c;
  c2.setAlpha(0);
  g.setColorAt(0, c1);
  g.setColorAt(1, c2);
  p.fillRect(QRectF(r.left(), r.top(), r.width(), 120), g);
  p.fillRect(QRectF(r.left(), r.top(), r.width(), 4), c);
  p.restore();

  fs_draw_display(p, QRectF(r.left() + 22, r.top() + 12, 80, 44), Qt::AlignLeft | Qt::AlignVCenter,
                  QString("P%1").arg(port + 1), 38, c);
  const int pad = m_pads[port];
  p.setFont(t.body(14));
  p.setPen(t.muted);
  const QString padName = pad >= 0 && pad < FsPad::instance()->count() ? FsPad::instance()->name(pad)
                          : port == 0                                   ? QString("Keyboard")
                                                                        : QString("No controller");
  p.drawText(QRectF(r.left() + 92, r.top() + 12, r.width() - 260, 44), Qt::AlignLeft | Qt::AlignVCenter,
             QFontMetrics(p.font()).elidedText(padName, Qt::ElideRight, int(r.width() - 260)));

  /* Ready state */
  const QRectF badge(r.right() - 150, r.top() + 16, 132, 36);
  if (m_overlay)
  {
    /* no ready badge over a running game */
  }
  else if (ready)
  {
    fs_draw_panel(p, badge, t.good, t.good);
    p.setFont(t.body(15, QFont::ExtraBold));
    p.setPen(t.bg);
    p.drawText(badge, Qt::AlignCenter, "READY");
  }
  else
  {
    fs_draw_panel(p, badge, t.panel2, t.line);
    fs_draw_glyph(p, QRectF(badge.left() + 12, badge.top() + 6, 24, 24), FsPad::A, kind);
    p.setFont(t.body(14, QFont::DemiBold));
    p.setPen(t.text);
    p.drawText(badge.adjusted(44, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, "when ready");
  }

  if (!m_overlay && !fs_setting_show_controls())
  {
    p.setFont(t.body(18, QFont::DemiBold));
    p.setPen(t.muted);
    p.drawText(r.adjusted(20, 70, -20, -20), Qt::AlignCenter,
               ready ? QString("Ready!") : QString("Press %1 when you're ready").arg(fs_button_name(FsPad::A, kind)));
    return;
  }

  /* What each button does */
  const QRect art = m_art[port]->geometry();
  qreal y = art.bottom() + 14;
  p.setFont(t.body(12, QFont::Bold));
  p.setPen(t.muted);
  QString heading = m_controls.gameSpecific ? "Controls" : m_controls.title + " on your controller";
  p.drawText(QRectF(r.left() + 24, y, r.width() - 48, 20), Qt::AlignLeft | Qt::AlignVCenter, heading.toUpper());
  y += 28;
  const int n = m_controls.rows.size();
  if (m_controls.gameSpecific)
  {
    /* The game's own moves, like slide 4: button, what it does, a hint */
    const qreal left = r.left() + 24, right = r.right() - 20;
    const qreal actionX = left + 100;
    const qreal tipX = actionX + qMin(150.0, (right - actionX) * 0.36);
    const qreal rowH = qMin(34.0, (r.bottom() - 10 - y) / qMax(1, n));
    const qreal gh = qMin(24.0, rowH - 4);
    for (int i = 0; i < n; i++)
    {
      const FsControlRow &row = m_controls.rows[i];
      const qreal ry = y + i * rowH;
      qreal gx = left;
      for (int b : row.buttons)
      {
        const qreal gw = fs_glyph_width(b, kind, gh);
        fs_draw_glyph(p, QRectF(gx, ry + (rowH - gh) / 2, gw, gh), b, kind);
        gx += gw + 4;
      }
      const qreal ax = qMax(actionX, gx + 8);
      p.setFont(t.body(14, QFont::Bold));
      p.setPen(t.text);
      p.drawText(QRectF(ax, ry, tipX - ax - 6, rowH), Qt::AlignVCenter | Qt::AlignLeft,
                 QFontMetrics(p.font()).elidedText(row.action, Qt::ElideRight, int(tipX - ax - 6)));
      p.setFont(t.body(12.5));
      p.setPen(t.muted);
      p.drawText(QRectF(tipX, ry, right - tipX, rowH), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap,
                 fs_control_tip(m_controls, row, kind));
    }
    return;
  }
  const int perCol = (n + 1) / 2;
  const qreal colW = (r.width() - 48 - 16) / 2;
  const qreal rowH = qMin(34.0, (r.bottom() - 12 - y) / qMax(1, perCol));
  const qreal gh = qMin(24.0, rowH - 6);
  for (int i = 0; i < n; i++)
  {
    const FsControlRow &row = m_controls.rows[i];
    const qreal x = r.left() + 24 + (i / perCol) * (colW + 16);
    const qreal ry = y + (i % perCol) * rowH;
    qreal gx = x;
    for (int k = 0; k < row.buttons.size(); k++)
    {
      const int b = row.buttons[k];
      const qreal gw = fs_glyph_width(b, kind, gh);
      fs_draw_glyph(p, QRectF(gx, ry + (rowH - gh) / 2, gw, gh), b, kind);
      gx += gw + 4;
      if (k + 1 < row.buttons.size())
      {
        p.setFont(t.body(12));
        p.setPen(t.muted);
        p.drawText(QRectF(gx, ry, 10, rowH), Qt::AlignCenter, "/");
        gx += 12;
      }
    }
    gx = qMax(gx + 8, x + 74);
    p.setFont(t.body(14, QFont::DemiBold));
    p.setPen(t.text);
    const QString label = row.action;
    p.drawText(QRectF(gx, ry, x + colW - gx, rowH), Qt::AlignVCenter | Qt::AlignLeft,
               QFontMetrics(p.font()).elidedText(label, Qt::ElideRight, int(x + colW - gx)));
  }
}

void FsReady::paintEvent(QPaintEvent *)
{
  const FsTheme &t = fs_theme();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  QColor back = t.bg;
  if (m_overlay)
    back.setAlpha(140); /* the game stays visible behind */
  p.fillRect(rect(), back);
  if (t.glow && !m_overlay)
  {
    p.setPen(QColor(255, 255, 255, 7));
    for (int y = 0; y < height(); y += 4)
      p.drawLine(0, y, width(), y);
  }
  if (!m_game)
    return;
  const qreal w = width();

  if (m_overlay)
  {
    fs_draw_display(p, QRectF(20, 44, w - 40, 70), Qt::AlignCenter, m_game->rom().name, 48, t.text);
    p.save();
    p.setOpacity(0.86);
    paintPanel(p, m_panel[0], 0);
    paintPanel(p, m_panel[1], 1);
    p.restore();
    p.setFont(t.body(15, QFont::DemiBold));
    p.setPen(t.text);
    p.drawText(QRectF(0, m_panel[0].bottom() + 18, w, 24), Qt::AlignCenter,
               QString("Let go of %1 to go back to the game").arg(fs_button_name(FsPad::Back, kindFor(0))));
    return;
  }

  /* Game N · system */
  QFont captionFont = t.body(13, QFont::Bold);
  captionFont.setLetterSpacing(QFont::AbsoluteSpacing, 2);
  p.setFont(captionFont);
  p.setPen(t.muted);
  p.drawText(QRectF(0, 22, w, 22), Qt::AlignCenter,
             QString("GAME %1  ·  %2").arg(m_number).arg(fs_game_system(m_game).toUpper()));
  fs_draw_display(p, QRectF(20, 44, w - 40, 70), Qt::AlignCenter, m_game->rom().name, 60, t.text);

  /* Score line: P1 2 - 1 P2 · first to 5 */
  {
    const QFont big = t.display(30);
    const QFont body = t.body(15, QFont::DemiBold);
    const QString s1 = QString("P1  %1").arg(m_match.score[0]);
    const QString dash = "  –  ";
    const QString s2 = QString("%1  P2").arg(m_match.score[1]);
    const QString tail = m_match.target > 0 ? QString("     First to %1").arg(m_match.target)
                                             : QString("     Test mode");
    const QFontMetricsF fb(big), fs(body);
    const qreal total = fb.horizontalAdvance(s1) + fb.horizontalAdvance(dash) + fb.horizontalAdvance(s2) +
                        fs.horizontalAdvance(tail);
    qreal x = (w - total) / 2;
    const QRectF line(0, 116, w, 40);
    auto seg = [&](const QString &s, const QFont &f, const QColor &c) {
      p.setFont(f);
      p.setPen(c);
      const qreal sw = QFontMetricsF(f).horizontalAdvance(s);
      p.drawText(QRectF(x, line.top(), sw + 2, line.height()), Qt::AlignVCenter | Qt::AlignLeft, s);
      x += sw;
    };
    seg(t.displayText(s1), big, t.p1);
    seg(dash, big, t.muted);
    seg(t.displayText(s2), big, t.p2);
    seg(tail, body, t.muted);
  }

  paintPanel(p, m_panel[0], 0);
  paintPanel(p, m_panel[1], 1);

  /* How it starts */
  const qreal sy = m_panel[0].bottom() + 18;
  if (m_auto)
  {
    const qreal left = qMax(0.0, (FS_READY_AUTO_MS - m_clock.elapsed()) / 1000.0);
    const QRectF bar(w / 2 - 200, sy + 40, 400, 6);
    fs_draw_display(p, QRectF(0, sy, w, 34), Qt::AlignCenter, QString("Starting in %1").arg(int(qCeil(left))), 26,
                    t.text);
    p.fillRect(bar, t.line);
    p.fillRect(QRectF(bar.left(), bar.top(), bar.width() * (1.0 - left * 1000.0 / FS_READY_AUTO_MS), bar.height()),
               t.p1);
  }
  else
  {
    const bool one = FsPad::instance()->count() < 2;
    const QString a = fs_button_name(FsPad::A, kindFor(0));
    fs_draw_display(p, QRectF(0, sy, w, 34), Qt::AlignCenter,
                    one ? QString("Press %1 to start").arg(a) : QString("Both players press %1 to start").arg(a), 26,
                    t.text);
    p.setFont(t.body(13));
    p.setPen(t.muted);
    p.drawText(QRectF(0, sy + 36, w, 20), Qt::AlignCenter, "The game is paused until then");
  }
}

/* ====================================================== round detection */

FsDetectBar::FsDetectBar(QWidget *parent)
  : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus |
                      Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint)
{
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_ShowWithoutActivating);
  setFocusPolicy(Qt::NoFocus);
  resize(660, 66);
}

void FsDetectBar::showOver(QWidget *over, const QString &state, const QString &detail, const QColor &color)
{
  const QPoint bottom = over->mapToGlobal(QPoint(over->width() / 2, over->height()));
  const QPoint at(bottom.x() - width() / 2, bottom.y() - height() - 14);
  if (pos() != at)
    move(at);
  if (state != m_state || detail != m_detail || color != m_color)
  {
    m_state = state;
    m_detail = detail;
    m_color = color;
    update();
  }
  if (!isVisible())
  {
    show();
    raise();
  }
}

void FsDetectBar::paintEvent(QPaintEvent *)
{
  const FsTheme &t = fs_theme();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
  QColor bg = t.bg;
  bg.setAlpha(215);
  fs_draw_panel(p, r, bg, m_color, 2);
  const QRectF text = r.adjusted(16, 6, -16, -6);
  p.setFont(t.body(17, QFont::ExtraBold));
  p.setPen(m_color);
  p.drawText(QRectF(text.left(), text.top(), text.width(), 28), Qt::AlignCenter, m_state);
  p.setFont(t.body(13));
  p.setPen(t.text);
  p.drawText(QRectF(text.left(), text.top() + 28, text.width(), 22), Qt::AlignCenter, m_detail);
}

/* ============================================================ score bar */

FsScoreBar::FsScoreBar(QWidget *parent)
  : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus |
                      Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint)
{
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_ShowWithoutActivating);
  setFocusPolicy(Qt::NoFocus);
  resize(780, 100);
  m_hide.setSingleShot(true);
  m_fade = new QPropertyAnimation(this, "windowOpacity", this);
  m_fade->setDuration(FS_SCOREBAR_FADE_MS);
  m_fade->setStartValue(1.0);
  m_fade->setEndValue(0.0);
  connect(m_fade, &QPropertyAnimation::finished, this, &QWidget::hide);
  connect(&m_hide, &QTimer::timeout, m_fade, [this]() { m_fade->start(); });
}

void FsScoreBar::flash(QWidget *over, const FsMatch &match, const QString &gameName, int number)
{
  m_match = match;
  m_game = gameName;
  m_number = number;
  m_fade->stop();
  setWindowOpacity(1.0);
  if (over)
  {
    const QPoint topCenter = over->mapToGlobal(QPoint(over->width() / 2, 0));
    move(topCenter.x() - width() / 2, topCenter.y() + 18);
  }
  show();
  raise();
  update();
  m_hide.start(FS_SCOREBAR_MS);
}

void FsScoreBar::dismiss()
{
  m_hide.stop();
  m_fade->stop();
  hide();
}

void FsScoreBar::paintEvent(QPaintEvent *)
{
  const FsTheme &t = fs_theme();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
  QColor bg = t.bg;
  bg.setAlpha(232);
  fs_draw_panel(p, r, bg, t.line, 1.5);

  const qreal side = 250;
  for (int pl = 0; pl < 2; pl++)
  {
    const QColor c = pl == 0 ? t.p1 : t.p2;
    const QRectF block = pl == 0 ? QRectF(r.left() + 18, r.top(), side, r.height())
                                 : QRectF(r.right() - 18 - side, r.top(), side, r.height());
    const Qt::Alignment al = pl == 0 ? Qt::AlignLeft : Qt::AlignRight;
    /* Colour edge */
    p.fillRect(pl == 0 ? QRectF(r.left(), r.top() + 14, 4, r.height() - 28)
                       : QRectF(r.right() - 4, r.top() + 14, 4, r.height() - 28),
               c);
    fs_draw_display(p, QRectF(block.left(), block.top() + 10, block.width(), 26), al | Qt::AlignVCenter,
                    QString("P%1").arg(pl + 1), 22, c);
    /* Match wins, by the name */
    const int mw = FsMatch::matchWins(pl + 1);
    if (mw > 0)
    {
      const QFont f = t.body(13, QFont::Bold);
      const QString s = QString::number(mw);
      const qreal sw = QFontMetricsF(f).horizontalAdvance(s);
      const qreal x = pl == 0 ? block.left() + 44 : block.right() - 44 - 18 - 4 - sw;
      fs_draw_trophy(p, QRectF(x, block.top() + 14, 18, 18), t.gold);
      p.setFont(f);
      p.setPen(t.gold);
      p.drawText(QRectF(x + 22, block.top() + 12, sw + 4, 22), Qt::AlignVCenter | Qt::AlignLeft, s);
    }
    fs_draw_display(p, QRectF(block.left(), block.top() + 30, block.width(), 52), al | Qt::AlignVCenter,
                    QString::number(m_match.score[pl]), 50, t.text);
    /* Progress to the target: pips, or a bar for long matches */
    const qreal py = block.bottom() - 18;
    const QFontMetricsF fm(t.display(50));
    const qreal numW = fm.horizontalAdvance(QString::number(m_match.score[pl])) + 16;
    const qreal avail = block.width() - numW;
    const qreal x0 = pl == 0 ? block.left() + numW : block.left();
    if (m_match.target <= 10)
    {
      const qreal d = qMin(14.0, (avail - 6) / m_match.target - 5);
      for (int i = 0; i < m_match.target; i++)
      {
        const int idx = pl == 0 ? i : m_match.target - 1 - i;
        const QRectF pip(x0 + i * (d + 5), py - 34, d, d);
        p.setPen(QPen(c, 1.5));
        p.setBrush(idx < m_match.score[pl] ? c : Qt::NoBrush);
        if (t.radius)
          p.drawEllipse(pip);
        else
          p.drawRect(pip);
      }
    }
    else
    {
      const QRectF bar(x0, py - 30, avail - 8, 8);
      p.setPen(Qt::NoPen);
      p.setBrush(t.line);
      p.drawRoundedRect(bar, t.radius ? 4 : 0, t.radius ? 4 : 0);
      const qreal f = qBound(0.0, qreal(m_match.score[pl]) / m_match.target, 1.0);
      const QRectF fill = pl == 0 ? QRectF(bar.left(), bar.top(), bar.width() * f, bar.height())
                                  : QRectF(bar.right() - bar.width() * f, bar.top(), bar.width() * f, bar.height());
      p.setBrush(c);
      p.drawRoundedRect(fill, t.radius ? 4 : 0, t.radius ? 4 : 0);
    }
  }

  /* Middle: first to X, the game */
  const QRectF mid(r.left() + side + 30, r.top(), r.width() - 2 * side - 60, r.height());
  fs_draw_display(p, QRectF(mid.left(), mid.top() + 12, mid.width(), 30), Qt::AlignCenter,
                  QString("First to %1").arg(m_match.target), 26, t.text);
  p.setFont(t.body(14, QFont::DemiBold));
  p.setPen(t.text);
  p.drawText(QRectF(mid.left(), mid.top() + 44, mid.width(), 22), Qt::AlignCenter,
             QFontMetrics(p.font()).elidedText(m_game, Qt::ElideRight, int(mid.width())));
  p.setFont(t.body(12, QFont::Bold));
  p.setPen(t.muted);
  p.drawText(QRectF(mid.left(), mid.top() + 66, mid.width(), 20), Qt::AlignCenter, QString("GAME %1").arg(m_number));
}

/* =============================================================== winner */

enum
{
  IdRematch = 1,
  IdNewPicks,
  IdChangeTarget,
  IdMenu
};

FsWinner::FsWinner(QWidget *parent)
  : FsPage(parent)
{
  m_hints = new FsHintBar(this);
  m_hints->setHints({ { FsPad::A, "Select" }, { FsPad::X, "New picks" }, { FsPad::Y, "Change target" },
                      { FsPad::B, "Menu" } });
}

void FsWinner::setMatch(const FsMatch &match)
{
  m_match = match;
  relayout();
  setFocusId(IdRematch);
}

void FsWinner::resizeEvent(QResizeEvent *e)
{
  m_hints->setGeometry(0, height() - 56, width(), 56);
  FsPage::resizeEvent(e);
}

qreal FsWinner::buildItems(QVector<Item> &items, qreal w, qreal h)
{
  const qreal bw = qMin(230.0, (w - 80 - 3 * 14) / 4);
  const qreal total = 4 * bw + 3 * 14;
  const qreal by = qMax(560.0, h - 30 - 60);
  qreal x = (w - total) / 2;
  for (int id : { IdRematch, IdNewPicks, IdChangeTarget, IdMenu })
  {
    items.append({ id, QRectF(x, by, bw, 60) });
    x += bw + 14;
  }
  m_recap = QRectF(qMax(40.0, w / 2 - 460), 372, qMin(920.0, w - 80), by - 372 - 24);
  return by + 60 + 30;
}

void FsWinner::paintPage(QPainter &p)
{
  const FsTheme &t = fs_theme();
  const int win = m_match.winner();
  const QColor c = win == 2 ? t.p2 : t.p1;
  const qreal w = width();

  /* The winner's colour glowing from the top */
  {
    QRadialGradient g(QPointF(w / 2, 40), w * 0.55);
    QColor a = c;
    a.setAlpha(t.glow ? 80 : 60);
    g.setColorAt(0, a);
    a.setAlpha(0);
    g.setColorAt(1, a);
    p.fillRect(QRectF(0, 0, w, height() + scrollY()), g);
  }
  QFont captionFont = t.body(13, QFont::Bold);
  captionFont.setLetterSpacing(QFont::AbsoluteSpacing, 3);
  p.setFont(captionFont);
  p.setPen(t.muted);
  p.drawText(QRectF(0, 30, w, 22), Qt::AlignCenter, "MATCH OVER");
  fs_draw_display(p, QRectF(0, 52, w, 110), Qt::AlignCenter, QString("P%1 wins").arg(win ? win : 1), 108, c);
  fs_draw_display(p, QRectF(0, 160, w, 64), Qt::AlignCenter,
                  QString("%1  –  %2").arg(m_match.score[0]).arg(m_match.score[1]), 56, t.text);
  p.setFont(t.body(15));
  p.setPen(t.muted);
  p.drawText(QRectF(0, 224, w, 22), Qt::AlignCenter,
             QString("First to %1  ·  %2 games played").arg(m_match.target).arg(m_match.gamesPlayed));

  /* Match wins */
  {
    const QRectF box(w / 2 - 280, 262, 560, 86);
    fs_draw_panel(p, box, t.panel, t.gold, 1.5);
    fs_draw_trophy(p, QRectF(box.left() + 22, box.top() + 22, 42, 42), t.gold);
    QFont lf = t.body(12, QFont::Bold);
    lf.setLetterSpacing(QFont::AbsoluteSpacing, 1.6);
    p.setFont(lf);
    p.setPen(t.gold);
    p.drawText(QRectF(box.left() + 80, box.top() + 14, 220, 20), Qt::AlignLeft | Qt::AlignVCenter, "MATCH WINS");
    for (int pl = 0; pl < 2; pl++)
    {
      const QColor pc = pl == 0 ? t.p1 : t.p2;
      const qreal x = box.left() + 80 + pl * 200;
      fs_draw_display(p, QRectF(x, box.top() + 36, 60, 40), Qt::AlignLeft | Qt::AlignVCenter, QString("P%1").arg(pl + 1),
                      26, pc);
      fs_draw_display(p, QRectF(x + 50, box.top() + 36, 60, 40), Qt::AlignLeft | Qt::AlignVCenter,
                      QString::number(FsMatch::matchWins(pl + 1)), 32, t.text);
      if (win == pl + 1)
      {
        p.setFont(t.body(13, QFont::ExtraBold));
        p.setPen(t.good);
        p.drawText(QRectF(x + 100, box.top() + 36, 50, 40), Qt::AlignLeft | Qt::AlignVCenter, "+1");
      }
    }
  }

  /* Every game of the match */
  {
    {
      const int nn = m_match.history.size();
      const int pc = qMax(1, int((m_recap.height() - 26) / 30));
      const int cc = qMin(3, qMax(1, (nn + pc - 1) / pc));
      const qreal cw = qMin(460.0, (m_recap.width() - (cc - 1) * 24) / cc);
      drawLabel(p, QPointF(m_recap.left() + (m_recap.width() - (cc * cw + (cc - 1) * 24)) / 2, m_recap.top()), "The match");
    }
    const qreal rowH = 30;
    const QRectF area = m_recap.adjusted(0, 26, 0, 0);
    const int n = m_match.history.size();
    const int perCol = qMax(1, int(area.height() / rowH));
    const int cols = qMin(3, qMax(1, (n + perCol - 1) / perCol));
    const qreal colW = qMin(460.0, (area.width() - (cols - 1) * 24) / cols);
    const qreal used = cols * colW + (cols - 1) * 24;
    const qreal left0 = area.left() + (area.width() - used) / 2;
    /* Too many to show: the last ones */
    const int first = qMax(0, n - perCol * cols);
    for (int i = first; i < n; i++)
    {
      const int k = i - first;
      const qreal x = left0 + (k / perCol) * (colW + 24);
      const qreal y = area.top() + (k % perCol) * rowH;
      const FsMatch::Result &res = m_match.history[i];
      const QColor pc = res.winner == 2 ? t.p2 : t.p1;
      p.setFont(t.body(12.5, QFont::Bold));
      p.setPen(t.muted);
      p.drawText(QRectF(x, y, 34, rowH), Qt::AlignVCenter | Qt::AlignLeft, QString::number(i + 1));
      p.setFont(t.body(14, QFont::DemiBold));
      p.setPen(t.text);
      p.drawText(QRectF(x + 34, y, colW - 34 - 50, rowH), Qt::AlignVCenter | Qt::AlignLeft,
                 QFontMetrics(p.font()).elidedText(res.game, Qt::ElideRight, int(colW - 90)));
      const QRectF tag(x + colW - 42, y + 5, 42, rowH - 10);
      fs_draw_panel(p, tag, pc, pc);
      p.setFont(t.body(12, QFont::ExtraBold));
      p.setPen(t.onAccent);
      p.drawText(tag, Qt::AlignCenter, QString("P%1").arg(res.winner));
    }
  }

  drawButton(p, item(IdRematch)->rect, "Rematch", IdRematch, true, FsPad::A);
  drawButton(p, item(IdNewPicks)->rect, "New picks", IdNewPicks, false, FsPad::X);
  drawButton(p, item(IdChangeTarget)->rect, "Change target", IdChangeTarget, false, FsPad::Y);
  drawButton(p, item(IdMenu)->rect, "Back to menu", IdMenu, false, FsPad::B);
}

void FsWinner::activate(int id, int)
{
  switch (id)
  {
  case IdRematch: emit rematch(); break;
  case IdNewPicks: emit newPicks(); break;
  case IdChangeTarget: emit changeTarget(); break;
  default: emit backToMenu(); break;
  }
}

bool FsWinner::otherButton(int, int button)
{
  if (button == FsPad::X)
    emit newPicks();
  else if (button == FsPad::Y)
    emit changeTarget();
  else if (button == FsPad::B)
    emit backToMenu();
  else
    return false;
  return true;
}
