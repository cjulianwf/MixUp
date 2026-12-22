#include "FsSettingsPage.h"

#include "FsTheme.h"

#include <QPainter>
#include <QPainterPath>

enum
{
  IdMidnight = 1,
  IdArcade,
  IdSwap,
  IdShowEvery,
  IdShowNever,
  IdStartBoth,
  IdStart5,
  IdGlyphEach,
  IdGlyphXbox,
  IdGlyphPs,
  IdTurns,
  IdBlind,
  IdReadyOn,
  IdReadyOff,
  IdTarget = 100, // + index
  IdPool = 200    // + size
};

FsSettingsPage::FsSettingsPage(QWidget *parent)
  : FsPage(parent)
{
  connect(FsPad::instance(), &FsPad::padsChanged, this, [this]() { relayout(); });
}

bool FsSettingsPage::padPressed(int player, int button)
{
  /* The button test: the last button each controller pressed */
  if (player >= 0 && player < 4)
  {
    m_lastButton[player] = button;
    update();
  }
  return FsPage::padPressed(player, button);
}

qreal FsSettingsPage::buildItems(QVector<Item> &items, qreal w, qreal)
{
  const qreal m = w < 900 ? 28 : 44;
  m_rows.clear();
  m_optX = m + qBound(220.0, w * 0.28, 320.0);
  const qreal ow = w - m - m_optX;
  qreal y = 118;

  /* Look */
  m_themeBox = QRectF(m, y, w - 2 * m, 26 + 170);
  const qreal cw = qMin(320.0, (w - 2 * m - 20) / 2);
  items.append({ IdMidnight, QRectF(m, y + 26, cw, 170) });
  items.append({ IdArcade, QRectF(m + cw + 20, y + 26, cw, 170) });
  y = m_themeBox.bottom() + 30;

  /* Controllers */
  const int pads = qMax(1, FsPad::instance()->count());
  m_padBox = QRectF(m, y, w - 2 * m, 26 + pads * 52 + 8 + 48);
  items.append({ IdSwap, QRectF(m, m_padBox.bottom() - 48, 220, 48), FsPad::instance()->count() >= 2 });
  y = m_padBox.bottom() + 30;

  auto row = [&](const QString &title, const QString &help, qreal h) {
    h = qMax(h, 58.0);
    m_rows.append(Row{ title, help, y, h });
    const qreal top = y;
    y += h + 22;
    return top;
  };
  auto options = [&](qreal top, std::initializer_list<int> ids, qreal width) {
    qreal x = m_optX;
    for (int id : ids)
    {
      items.append({ id, QRectF(x, top, width, 48) });
      x += width + 10;
    }
  };

  const qreal segW = qMin(220.0, (ow - 20) / 3);
  options(row("Show controls", "The button guide on the ready-up screen before each game.", 48), { IdShowEvery, IdShowNever }, segW);
  options(row("Start each game when", "The game waits at the ready-up screen until then.", 48), { IdStartBoth, IdStart5 }, segW);
  options(row("Button pictures", "Which controller the button hints are drawn for.", 48), { IdGlyphEach, IdGlyphXbox, IdGlyphPs }, segW);

  /* Match defaults */
  {
    const int cols = ow > 700 ? 10 : 5;
    const qreal tw = (ow - (cols - 1) * 8) / cols;
    const qreal rows = 20 / cols;
    const qreal top = row("Default win target", "Where \"First to\" starts on a new match.", rows * 44 + (rows - 1) * 8);
    for (int i = 0; i < 20; i++)
      items.append({ IdTarget + i, QRectF(m_optX + (i % cols) * (tw + 8), top + (i / cols) * 52, tw, 44) });
  }
  {
    const qreal tw = (ow - 9 * 8) / 10;
    const qreal top = row("Default pool size", "Games in the pool; each player picks half.", 44);
    for (int i = 0; i < 10; i++)
      items.append({ IdPool + (i + 1) * 2, QRectF(m_optX + i * (tw + 8), top, tw, 44) });
  }
  options(row("Default pick mode", "Take turns, or blind picks (both at once, hidden until the reveal).", 48), { IdTurns, IdBlind }, segW);
  options(row("Ready to play only", "Starts game picks with games that still need setup hidden.", 48), { IdReadyOn, IdReadyOff }, segW);
  return y + 20;
}

static void fs_theme_preview(QPainter &p, const QRectF &r, const FsTheme &t)
{
  /* A small picture of the look: its background, panels, P1/P2 and fonts */
  p.save();
  QPainterPath clip;
  clip.addRoundedRect(r, t.radius ? 8 : 0, t.radius ? 8 : 0);
  p.setClipPath(clip);
  p.fillRect(r, t.bg);
  if (t.glow)
  {
    p.setPen(QColor(255, 255, 255, 10));
    for (qreal y = r.top(); y < r.bottom(); y += 3)
      p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
  }
  QFont f(t.displayFamily);
  f.setPixelSize(qRound(26 * t.displayScale * 1.25));
  f.setItalic(t.displayItalic);
  f.setWeight(t.displayFamily.startsWith("Barlow") ? QFont::ExtraBold : QFont::Normal);
  p.setFont(f);
  p.setPen(t.p1);
  p.drawText(QRectF(r.left() + 12, r.top() + 8, r.width() / 2, 34), Qt::AlignLeft | Qt::AlignVCenter, "P1 3");
  p.setPen(t.p2);
  p.drawText(QRectF(r.center().x(), r.top() + 8, r.width() / 2 - 12, 34), Qt::AlignRight | Qt::AlignVCenter, "2 P2");
  const qreal cw = (r.width() - 24 - 3 * 6) / 4;
  for (int i = 0; i < 4; i++)
  {
    const QRectF c(r.left() + 12 + i * (cw + 6), r.top() + 48, cw, r.height() - 60);
    p.setPen(QPen(i == 1 ? t.p1 : t.line, i == 1 ? 2 : 1));
    p.setBrush(t.panel2);
    if (t.radius)
      p.drawRoundedRect(c, 5, 5);
    else
      p.drawRect(c);
  }
  p.restore();
}

void FsSettingsPage::paintPage(QPainter &p)
{
  const FsTheme &t = fs_theme();
  const qreal w = width();
  const qreal m = w < 900 ? 28 : 44;
  fs_draw_display(p, QRectF(m, 26, w - 2 * m, 60), Qt::AlignLeft | Qt::AlignVCenter, "Settings", 52, t.text);
  p.setFont(t.body(15));
  p.setPen(t.muted);
  p.drawText(QRectF(m, 84, w - 2 * m, 24), Qt::AlignLeft | Qt::AlignVCenter,
             "Changes are saved right away.");

  /* Look */
  drawLabel(p, m_themeBox.topLeft(), "Look");
  for (int id : { IdMidnight, IdArcade })
  {
    const FsTheme look = fs_theme_by_id(id == IdMidnight ? "midnight" : "arcade");
    const bool sel = t.id == look.id;
    const QRectF r = item(id)->rect;
    fs_draw_panel(p, r, t.panel, sel ? t.p1 : t.line, sel ? 2 : 1);
    fs_theme_preview(p, r.adjusted(10, 10, -10, -46), look);
    p.setFont(t.body(15, QFont::Bold));
    p.setPen(t.text);
    p.drawText(QRectF(r.left() + 14, r.bottom() - 40, r.width() - 28, 32), Qt::AlignLeft | Qt::AlignVCenter,
               look.name);
    p.setFont(t.body(12.5));
    p.setPen(sel ? t.good : t.muted);
    p.drawText(QRectF(r.left() + 14, r.bottom() - 40, r.width() - 28, 32), Qt::AlignRight | Qt::AlignVCenter,
               sel ? "In use" : (id == IdMidnight ? "Clean and dark" : "Retro neon"));
    if (isFocused(id))
      drawFocus(p, r, t.p1);
  }

  /* Controllers */
  drawLabel(p, m_padBox.topLeft(), "Controllers");
  {
    FsPad *pad = FsPad::instance();
    qreal y = m_padBox.top() + 26;
    if (pad->count() == 0)
    {
      const QRectF r(m, y, w - 2 * m, 44);
      fs_draw_panel(p, r, t.panel, t.line);
      p.setFont(t.body(14));
      p.setPen(t.muted);
      p.drawText(r.adjusted(16, 0, -16, 0), Qt::AlignVCenter | Qt::AlignLeft,
                 "No controller found. Plug one in (USB or Bluetooth) and it shows up here.");
    }
    for (int i = 0; i < pad->count(); i++)
    {
      const QRectF r(m, y, w - 2 * m, 44);
      const QColor c = i == 0 ? t.p1 : i == 1 ? t.p2 : t.muted;
      fs_draw_panel(p, r, t.panel, t.line);
      fs_draw_display(p, QRectF(r.left() + 16, r.top(), 60, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                      QString("P%1").arg(i + 1), 24, c);
      p.setFont(t.body(14, QFont::DemiBold));
      p.setPen(t.text);
      p.drawText(QRectF(r.left() + 76, r.top(), r.width() * 0.5, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
                 pad->name(i));
      /* Button test */
      const int b = i < 4 ? m_lastButton[i] : -1;
      p.setFont(t.body(12.5));
      p.setPen(t.muted);
      const QRectF test(r.right() - 260, r.top(), 244, r.height());
      if (b < 0)
        p.drawText(test, Qt::AlignVCenter | Qt::AlignRight, "Press a button to test it");
      else
      {
        const FsPad::Kind kind = pad->glyphKind(i);
        const qreal gw = fs_glyph_width(b, kind, 26);
        p.setFont(t.body(13, QFont::DemiBold));
        p.setPen(t.text);
        const QString name = fs_button_name(b, kind);
        const qreal tw = QFontMetricsF(p.font()).horizontalAdvance(name);
        p.drawText(QRectF(test.right() - tw, test.top(), tw + 2, test.height()), Qt::AlignVCenter, name);
        fs_draw_glyph(p, QRectF(test.right() - tw - 10 - gw, test.center().y() - 13, gw, 26), b, kind);
      }
      y += 52;
    }
    drawButton(p, item(IdSwap)->rect, "Swap P1 and P2", IdSwap, false, FsPad::Y);
  }

  /* Rows */
  for (const Row &r : m_rows)
  {
    p.setFont(t.body(15, QFont::Bold));
    p.setPen(t.text);
    p.drawText(QRectF(m, r.y, m_optX - m - 20, 24), Qt::AlignLeft | Qt::AlignVCenter, r.title);
    p.setFont(t.body(12.5));
    p.setPen(t.muted);
    p.drawText(QRectF(m, r.y + 24, m_optX - m - 24, 40), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, r.help);
  }
  const bool show = fs_setting_show_controls();
  drawChip(p, item(IdShowEvery)->rect, "Every time", IdShowEvery, show);
  drawChip(p, item(IdShowNever)->rect, "Never", IdShowNever, !show);
  const int start = fs_setting_ready_start();
  drawChip(p, item(IdStartBoth)->rect, "Both press A", IdStartBoth, start == FsReadyBothPress);
  drawChip(p, item(IdStart5)->rect, "After 5 seconds", IdStart5, start == FsReadyAfter5s);
  const int glyphs = fs_setting_glyphs();
  drawChip(p, item(IdGlyphEach)->rect, "Each player's pad", IdGlyphEach, glyphs == FsGlyphEachPad);
  drawChip(p, item(IdGlyphXbox)->rect, "Xbox", IdGlyphXbox, glyphs == FsGlyphXbox);
  drawChip(p, item(IdGlyphPs)->rect, "PlayStation", IdGlyphPs, glyphs == FsGlyphPlayStation);
  const int target = fs_setting_default_target();
  for (int i = 0; i < 20; i++)
    drawChip(p, item(IdTarget + i)->rect, QString::number((i + 1) * 5), IdTarget + i, target == (i + 1) * 5);
  const int pool = fs_setting_default_pool();
  for (int n = 2; n <= 20; n += 2)
    drawChip(p, item(IdPool + n)->rect, QString::number(n), IdPool + n, pool == n);
  const bool blind = fs_setting_blind_picks();
  drawChip(p, item(IdTurns)->rect, "Take turns", IdTurns, !blind);
  drawChip(p, item(IdBlind)->rect, "Blind picks", IdBlind, blind);
  const bool ready = fs_setting_hide_setup_needed();
  drawChip(p, item(IdReadyOn)->rect, "On", IdReadyOn, ready);
  drawChip(p, item(IdReadyOff)->rect, "Off", IdReadyOff, !ready);
}

void FsSettingsPage::activate(int id, int)
{
  bool defaults = false;
  switch (id)
  {
  case IdMidnight: fs_theme_set("midnight"); return;
  case IdArcade: fs_theme_set("arcade"); return;
  case IdSwap: FsPad::instance()->swapPlayers(); break;
  case IdShowEvery: fs_set_setting("show_controls", true); break;
  case IdShowNever: fs_set_setting("show_controls", false); break;
  case IdStartBoth: fs_set_setting("ready_start", int(FsReadyBothPress)); break;
  case IdStart5: fs_set_setting("ready_start", int(FsReadyAfter5s)); break;
  case IdGlyphEach: fs_set_setting("glyphs", int(FsGlyphEachPad)); break;
  case IdGlyphXbox: fs_set_setting("glyphs", int(FsGlyphXbox)); break;
  case IdGlyphPs: fs_set_setting("glyphs", int(FsGlyphPlayStation)); break;
  case IdTurns: fs_set_setting("blind_picks", false); defaults = true; break;
  case IdBlind: fs_set_setting("blind_picks", true); defaults = true; break;
  case IdReadyOn: fs_set_setting("hide_setup_needed", true); defaults = true; break;
  case IdReadyOff: fs_set_setting("hide_setup_needed", false); defaults = true; break;
  default:
    if (id >= IdPool && id <= IdPool + 20)
      fs_set_setting("default_pool", id - IdPool);
    else if (id >= IdTarget && id < IdTarget + 20)
      fs_set_setting("default_target", (id - IdTarget + 1) * 5);
    defaults = true;
    break;
  }
  if (defaults)
    emit defaultsChanged();
  /* Button pictures show everywhere: repaint every screen */
  emit FsThemeNotifier::instance()->changed();
  update();
}

bool FsSettingsPage::otherButton(int player, int button)
{
  if (button == FsPad::Y)
  {
    activate(IdSwap, player);
    return true;
  }
  return false;
}
