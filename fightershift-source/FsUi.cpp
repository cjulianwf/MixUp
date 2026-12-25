#include "FsUi.h"

#include "FsCatalog.h"
#include "FsGame.h"
#include "FsLibrary.h"
#include "FsTheme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QtMath>

/* =============================================================== glyphs */

QString fs_button_name(int button, FsPad::Kind kind)
{
  const bool ps = kind == FsPad::PlayStation;
  const bool nin = kind == FsPad::Nintendo;
  switch (button)
  {
  /* Nintendo pads have B at the bottom and A on the right, X on top, Y left */
  case FsPad::A: return ps ? "Cross" : nin ? "B" : "A";
  case FsPad::B: return ps ? "Circle" : nin ? "A" : "B";
  case FsPad::X: return ps ? "Square" : nin ? "Y" : "X";
  case FsPad::Y: return ps ? "Triangle" : nin ? "X" : "Y";
  case FsPad::LB: return ps ? "L1" : nin ? "L" : "LB";
  case FsPad::RB: return ps ? "R1" : nin ? "R" : "RB";
  case FsPad::LT: return ps ? "L2" : nin ? "ZL" : "LT";
  case FsPad::RT: return ps ? "R2" : nin ? "ZR" : "RT";
  case FsPad::Start: return ps ? "Options" : nin ? "+" : "Menu";
  case FsPad::Back: return ps ? "Create" : nin ? "-" : "View";
  case FsPad::L3: return ps ? "L3" : "LS click";
  case FsPad::R3: return ps ? "R3" : "RS click";
  case FsPad::Up: return "Up";
  case FsPad::Down: return "Down";
  case FsPad::Left: return "Left";
  case FsPad::Right: return "Right";
  case FsPad::LStick: return "Left stick";
  case FsPad::RStick: return "Right stick";
  case FsPad::DPad: return "D-pad";
  default: return QString();
  }
}

static bool fs_is_face(int b) { return b == FsPad::A || b == FsPad::B || b == FsPad::X || b == FsPad::Y; }
static bool fs_is_pill(int b)
{
  return b == FsPad::LB || b == FsPad::RB || b == FsPad::LT || b == FsPad::RT || b == FsPad::Start ||
         b == FsPad::Back || b == FsPad::L3 || b == FsPad::R3;
}

qreal fs_glyph_width(int button, FsPad::Kind kind, qreal h)
{
  if (fs_is_pill(button))
  {
    QFont f = fs_theme().body(h * 0.5, QFont::Bold);
    const QString t = fs_button_name(button, kind);
    return qMax(h * 1.45, QFontMetricsF(f).horizontalAdvance(t) + h * 0.7);
  }
  return h;
}

/* The face button's colour: Xbox's green/red/blue/yellow letters, PlayStation's
 * blue/red/pink/green shapes, Nintendo's plain grey */
static QColor fs_face_color(int b, FsPad::Kind kind)
{
  if (kind == FsPad::PlayStation)
  {
    switch (b)
    {
    case FsPad::A: return QColor("#8FB3FF");
    case FsPad::B: return QColor("#FF6B6B");
    case FsPad::X: return QColor("#F29BD6");
    default: return QColor("#4FD8B0");
    }
  }
  if (kind == FsPad::Nintendo)
    return QColor("#E6E8EC");
  switch (b)
  {
  case FsPad::A: return QColor("#6FD34B");
  case FsPad::B: return QColor("#FF5A4E");
  case FsPad::X: return QColor("#4CA6FF");
  default: return QColor("#FFD23F");
  }
}

static void fs_draw_ps_shape(QPainter &p, const QRectF &r, int b, const QColor &c)
{
  const QPointF ctr = r.center();
  const qreal s = r.width() * 0.25;
  QPen pen(c, qMax(1.4, r.width() * 0.085), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
  p.setPen(pen);
  p.setBrush(Qt::NoBrush);
  switch (b)
  {
  case FsPad::A:
    p.drawLine(ctr + QPointF(-s, -s), ctr + QPointF(s, s));
    p.drawLine(ctr + QPointF(-s, s), ctr + QPointF(s, -s));
    break;
  case FsPad::B:
    p.drawEllipse(ctr, s * 1.05, s * 1.05);
    break;
  case FsPad::X:
    p.drawRect(QRectF(ctr - QPointF(s * 0.95, s * 0.95), QSizeF(s * 1.9, s * 1.9)));
    break;
  default:
  {
    QPolygonF tri;
    tri << ctr + QPointF(0, -s * 1.1) << ctr + QPointF(s * 1.1, s * 0.8) << ctr + QPointF(-s * 1.1, s * 0.8);
    p.drawPolygon(tri);
    break;
  }
  }
}

void fs_draw_glyph(QPainter &p, const QRectF &rIn, int button, FsPad::Kind kind)
{
  const FsTheme &t = fs_theme();
  const qreal h = rIn.height();
  p.save();
  p.setRenderHint(QPainter::Antialiasing);

  if (fs_is_face(button))
  {
    const QRectF r(rIn.left(), rIn.top(), h, h);
    const QColor c = fs_face_color(button, kind);
    /* A dark button with a coloured rim, like the real thing */
    QRadialGradient g(r.center() - QPointF(h * 0.15, h * 0.2), h * 0.7);
    g.setColorAt(0, QColor("#3A3F4B"));
    g.setColorAt(1, QColor("#16181E"));
    p.setBrush(g);
    p.setPen(QPen(c.darker(115), qMax(1.0, h * 0.06)));
    p.drawEllipse(r.adjusted(h * 0.04, h * 0.04, -h * 0.04, -h * 0.04));
    if (kind == FsPad::PlayStation)
      fs_draw_ps_shape(p, r, button, c);
    else
    {
      QFont f = t.body(h * 0.56, QFont::ExtraBold);
      if (t.id == "arcade")
        f = t.body(h * 0.58, QFont::Bold);
      p.setFont(f);
      p.setPen(c);
      p.drawText(r.adjusted(0, -h * 0.02, 0, 0), Qt::AlignCenter, fs_button_name(button, kind));
    }
  }
  else if (fs_is_pill(button))
  {
    const qreal w = fs_glyph_width(button, kind, h);
    const QRectF r(rIn.left(), rIn.top() + h * 0.1, w, h * 0.8);
    p.setBrush(QColor("#2A2E38"));
    p.setPen(QPen(QColor("#4A5060"), 1));
    const qreal rad = (button == FsPad::LT || button == FsPad::RT) ? h * 0.18 : h * 0.4;
    p.drawRoundedRect(r, rad, rad);
    p.setFont(t.body(h * 0.44, QFont::Bold));
    p.setPen(QColor("#F2F3F5"));
    p.drawText(r, Qt::AlignCenter, fs_button_name(button, kind));
  }
  else if (button == FsPad::LStick || button == FsPad::RStick)
  {
    const QRectF r(rIn.left(), rIn.top(), h, h);
    p.setBrush(QColor("#1E2129"));
    p.setPen(QPen(QColor("#4A5060"), qMax(1.0, h * 0.06)));
    p.drawEllipse(r.adjusted(h * 0.04, h * 0.04, -h * 0.04, -h * 0.04));
    p.setBrush(QColor("#2F3440"));
    p.drawEllipse(r.center(), h * 0.26, h * 0.26);
    p.setFont(t.body(h * 0.36, QFont::Bold));
    p.setPen(QColor("#F2F3F5"));
    p.drawText(r, Qt::AlignCenter, button == FsPad::LStick ? "L" : "R");
  }
  else /* D-pad and its directions */
  {
    const QRectF r(rIn.left(), rIn.top(), h, h);
    const qreal a = h * 0.32;
    QPainterPath cross;
    cross.addRoundedRect(QRectF(r.center().x() - a / 2, r.top() + h * 0.06, a, h * 0.88), 2, 2);
    cross.addRoundedRect(QRectF(r.left() + h * 0.06, r.center().y() - a / 2, h * 0.88, a), 2, 2);
    cross = cross.simplified();
    p.setBrush(QColor("#2A2E38"));
    p.setPen(QPen(QColor("#5A6070"), 1));
    p.drawPath(cross);
    QRectF lit;
    if (button == FsPad::Up)
      lit = QRectF(r.center().x() - a / 2, r.top() + h * 0.06, a, h * 0.32);
    else if (button == FsPad::Down)
      lit = QRectF(r.center().x() - a / 2, r.bottom() - h * 0.38, a, h * 0.32);
    else if (button == FsPad::Left)
      lit = QRectF(r.left() + h * 0.06, r.center().y() - a / 2, h * 0.32, a);
    else if (button == FsPad::Right)
      lit = QRectF(r.right() - h * 0.38, r.center().y() - a / 2, h * 0.32, a);
    if (!lit.isNull())
    {
      p.setPen(Qt::NoPen);
      p.setBrush(QColor("#F2F3F5"));
      p.drawRoundedRect(lit, 2, 2);
    }
  }
  p.restore();
}

/* =============================================================== panels */

void fs_draw_panel(QPainter &p, const QRectF &r, const QColor &fill, const QColor &border, qreal bw)
{
  const FsTheme &t = fs_theme();
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setBrush(fill);
  if (border.alpha() > 0 && bw > 0)
    p.setPen(QPen(border, bw));
  else
    p.setPen(Qt::NoPen);
  const QRectF rr = r.adjusted(bw / 2, bw / 2, -bw / 2, -bw / 2);
  if (t.radius > 0)
    p.drawRoundedRect(rr, t.radius, t.radius);
  else
    p.drawRect(rr);
  p.restore();
}

void fs_draw_display(QPainter &p, const QRectF &r, int flags, const QString &text, qreal px, const QColor &color)
{
  const FsTheme &t = fs_theme();
  p.save();
  p.setFont(t.display(px));
  if (t.glow)
  {
    /* Arcade: a soft neon halo behind the text */
    QColor halo = color;
    halo.setAlpha(70);
    p.setPen(halo);
    for (const QPointF &o : { QPointF(-1.5, 0), QPointF(1.5, 0), QPointF(0, -1.5), QPointF(0, 1.5) })
      p.drawText(r.translated(o), flags, t.displayText(text));
  }
  p.setPen(color);
  p.drawText(r, flags, t.displayText(text));
  p.restore();
}

void fs_draw_wordmark(QPainter &p, const QPointF &baselineLeft, qreal px)
{
  const FsTheme &t = fs_theme();
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  const QFont f = t.display(px);
  p.setFont(f);
  const QFontMetricsF fm(f);
  const QString a = "MIX", b = "-UP";
  p.setPen(t.p1);
  p.drawText(baselineLeft, a);
  p.setPen(t.p2);
  p.drawText(baselineLeft + QPointF(fm.horizontalAdvance(a), 0), b);
  p.restore();
}

void fs_draw_trophy(QPainter &p, const QRectF &r, const QColor &c)
{
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  const qreal w = r.width(), h = r.height();
  const qreal x = r.left(), y = r.top();
  QPainterPath cup;
  cup.moveTo(x + w * 0.22, y + h * 0.08);
  cup.lineTo(x + w * 0.78, y + h * 0.08);
  cup.cubicTo(x + w * 0.78, y + h * 0.5, x + w * 0.62, y + h * 0.6, x + w * 0.5, y + h * 0.6);
  cup.cubicTo(x + w * 0.38, y + h * 0.6, x + w * 0.22, y + h * 0.5, x + w * 0.22, y + h * 0.08);
  p.setPen(Qt::NoPen);
  p.setBrush(c);
  p.drawPath(cup);
  p.drawRect(QRectF(x + w * 0.45, y + h * 0.58, w * 0.1, h * 0.18));
  p.drawRoundedRect(QRectF(x + w * 0.28, y + h * 0.76, w * 0.44, h * 0.14), 1.5, 1.5);
  p.setBrush(Qt::NoBrush);
  p.setPen(QPen(c, qMax(1.2, w * 0.08)));
  p.drawArc(QRectF(x + w * 0.04, y + h * 0.14, w * 0.3, h * 0.3), 90 * 16, 180 * 16);
  p.drawArc(QRectF(x + w * 0.66, y + h * 0.14, w * 0.3, h * 0.3), 270 * 16, 180 * 16);
  p.restore();
}

QPixmap fs_logo(int size)
{
  static QHash<int, QPixmap> cache;
  auto it = cache.constFind(size);
  if (it != cache.constEnd())
    return *it;
  QPixmap pm = QPixmap(":/mixup/mixup_icon.png").scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  cache.insert(size, pm);
  return pm;
}

/* =============================================================== box art */

static QHash<QString, QString> g_boxArt;            // match key -> picture
static QHash<QString, QPixmap> g_boxArtCache;        // path|w|h -> scaled
static QHash<QString, QString> g_catalogSystem;      // match key -> system
static QHash<const FsGame *, QString> g_boxArtPath;  // looked up once per game

void fs_box_art_scan(const QString &baseDir)
{
  g_boxArt.clear();
  g_boxArtCache.clear();
  g_boxArtPath.clear();
  const QStringList imageTypes = { "png", "jpg", "jpeg", "bmp", "webp" };
  const QFileInfoList pics = QDir(baseDir + "/boxart").entryInfoList(QDir::Files, QDir::Name);
  for (const QFileInfo &f : pics)
    if (imageTypes.contains(f.suffix().toLower()))
      g_boxArt.insert(fs_match_key(f.completeBaseName()), f.absoluteFilePath());
  if (g_catalogSystem.isEmpty())
    for (const FsCatalogGame &c : fs_catalog())
    {
      g_catalogSystem.insert(fs_match_key(c.file), c.system);
      g_catalogSystem.insert(fs_match_key(c.name), c.system);
    }
}

static QString fs_box_art_path(const FsGame *game)
{
  if (!game)
    return QString();
  auto it = g_boxArtPath.constFind(game);
  if (it != g_boxArtPath.constEnd())
    return *it;
  /* A picture named like the game, or like its file in roms */
  QString path;
  /* The PS2 cover of a title that is on another console too: "<name> PS2" */
  if (game->rom().core == QLatin1String("pcsx2"))
    path = g_boxArt.value(fs_match_key(game->rom().name) + "ps2");
  if (path.isEmpty())
    path = g_boxArt.value(fs_match_key(game->rom().name));
  if (path.isEmpty())
    path = g_boxArt.value(fs_match_key(QFileInfo(game->rom().path).completeBaseName()));
  g_boxArtPath.insert(game, path);
  return path;
}

bool fs_has_box_art(const FsGame *game)
{
  return !fs_box_art_path(game).isEmpty();
}

QString fs_game_system(const FsGame *game)
{
  if (!game)
    return QString();
  const QString core = game->rom().core;
  if (core == QLatin1String("dolphin"))
  {
    const QString path = game->rom().path;
    if (QFileInfo(path).absolutePath().split('/').contains(QLatin1String("Wii"), Qt::CaseInsensitive) ||
        path.endsWith(QLatin1String(".wbfs"), Qt::CaseInsensitive) ||
        path.endsWith(QLatin1String(".wad"), Qt::CaseInsensitive))
      return "Wii";
    const QString s = g_catalogSystem.value(fs_match_key(QFileInfo(path).completeBaseName()),
                                            g_catalogSystem.value(fs_match_key(game->rom().name)));
    return s == QLatin1String("Wii") ? s : QStringLiteral("GameCube");
  }
  return fs_system_for_core(core);
}

QColor fs_system_color(const QString &system)
{
  /* The same colours as the old Start Game page */
  if (system.contains("GameCube"))
    return QColor("#5B4BB7");
  if (system.contains("64"))
    return QColor("#2E8B57");
  if (system.contains("Wii"))
    return QColor("#3A8DDE");
  if (system.contains("Dreamcast"))
    return QColor("#E8742A");
  if (system.contains("PlayStation 2"))
    return QColor("#1F3FA8");
  if (system.contains("PlayStation"))
    return QColor("#7A7F8C");
  return QColor("#555566");
}

static QPixmap fs_name_card(const QString &name, const QString &system, const QSize &size)
{
  QPixmap pm(size);
  QPainter p(&pm);
  const QRectF r(0, 0, size.width(), size.height());
  const QColor base = fs_system_color(system);
  p.setRenderHint(QPainter::Antialiasing);
  p.fillRect(r, base.darker(170));
  QPolygonF upper;
  upper << QPointF(0, 0) << QPointF(r.width(), 0) << QPointF(r.width(), r.height() * 0.38)
        << QPointF(0, r.height() * 0.6);
  p.setPen(Qt::NoPen);
  p.setBrush(base.darker(115));
  p.drawPolygon(upper);
  const qreal unit = qMin(r.width(), r.height() * 0.75);
  QFont title = fs_theme().body(qMax(9.0, unit * 0.12), QFont::Bold);
  p.setFont(title);
  p.setPen(Qt::white);
  p.drawText(r.adjusted(unit * 0.08, unit * 0.06, -unit * 0.08, -unit * 0.25), Qt::AlignCenter | Qt::TextWordWrap,
             name);
  p.setFont(fs_theme().body(qMax(8.0, unit * 0.075), QFont::DemiBold));
  p.setPen(QColor(255, 255, 255, 200));
  p.drawText(r.adjusted(4, 0, -4, -unit * 0.06), Qt::AlignHCenter | Qt::AlignBottom, system);
  p.end();
  return pm;
}

static QString fs_box_art_key(const FsGame *game, const QSize &size, const QString &path)
{
  return (path.isEmpty() ? "card:" + (game ? game->rom().path : QString()) : path) + "|" +
                      QString::number(size.width()) + "x" + QString::number(size.height()) + "|" + fs_theme().id;
}

QPixmap fs_box_art_cached(const FsGame *game, const QSize &size)
{
  return g_boxArtCache.value(fs_box_art_key(game, size, fs_box_art_path(game)));
}

QPixmap fs_box_art(const FsGame *game, const QSize &size)
{
  const QString path = fs_box_art_path(game);
  const QString key = fs_box_art_key(game, size, path);
  auto it = g_boxArtCache.constFind(key);
  if (it != g_boxArtCache.constEnd())
    return *it;

  QPixmap out;
  if (!path.isEmpty())
  {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    /* Decode straight to about the size shown: big scans load fast */
    const QSize full = reader.size();
    if (full.isValid())
    {
      const QSize target = full.scaled(size, Qt::KeepAspectRatioByExpanding);
      if (target.width() < full.width())
        reader.setScaledSize(target);
    }
    const QImage img = reader.read();
    if (!img.isNull())
    {
      /* Fill the slot (covers crop a little at the sides), like a shelf */
      const QImage scaled = img.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
      out = QPixmap(size);
      out.fill(Qt::black);
      QPainter p(&out);
      p.drawImage((size.width() - scaled.width()) / 2, (size.height() - scaled.height()) / 2, scaled);
    }
  }
  if (out.isNull())
    out = fs_name_card(game ? game->rom().name : QString(), fs_game_system(game), size);
  /* A few hundred covers at grid size is a few tens of MB at most */
  if (g_boxArtCache.size() > 1200)
    g_boxArtCache.clear();
  g_boxArtCache.insert(key, out);
  return out;
}

/* ====================================================== controls per game */

/* How each console's buttons land on the player's controller in Mix-Up.
 * Checked against the cores' own code:
 *  - GameCube / Wii (Dolphin libretro, Source/Core/DolphinLibretro/Input.cpp):
 *    A, B, X, Y on the RetroPad's A, B, X, Y; Z on R; L and R on L2 and R2;
 *    main stick on the left stick, C-stick on the right. Mix-Up swaps A/B and
 *    X/Y (FsGame.cpp) so the pad's A is the GameCube's A, unless mixup.ini
 *    has controls/gamecube_core_layout=true.
 *  - Nintendo 64 (mupen64plus-next, emulate_game_controller_via_libretro.c,
 *    default layout): A on RetroPad B (bottom), B on RetroPad Y (left),
 *    Z on L2, L on L, R on R, C buttons on the right stick.
 *  - Dreamcast (Flycast, shell/libretro/libretro.cpp): A, B, X, Y by position,
 *    L and R triggers on L2 and R2.
 *  - PlayStation and PS2 (SwanStation, LRPS2): by position, Cross bottom,
 *    Circle right, Square left, Triangle top; L1/R1 on the bumpers, L2/R2 on
 *    the triggers. */
static FsControls fs_console_controls(const FsGame *game)
{
  FsControls c;
  const QString core = game ? game->rom().core : QString();
  const QString system = fs_game_system(game);
  auto add = [&c](const char *id, QList<int> b, const QString &a) {
    c.rows.append(FsControlRow{ b, a, QString(), QString::fromLatin1(id) });
  };

  if (core == QLatin1String("dolphin"))
  {
    QString device = "gamecube";
    if (system == QLatin1String("Wii"))
      device = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                 .value("controls/wii_" + fs_match_key(game->rom().name), "gamecube")
                 .toString()
                 .trimmed()
                 .toLower();
    const bool coreLayout = QSettings(QDir::current().filePath("mixup.ini"), QSettings::IniFormat)
                              .value("controls/gamecube_core_layout", false)
                              .toBool();
    if (device != QLatin1String("gamecube"))
    {
      c.title = "Wii buttons";
      add("STICK", { FsPad::LStick }, "Move");
      add("", { FsPad::A, FsPad::B, FsPad::X, FsPad::Y }, "Wii controller set in mixup.ini");
      return c;
    }
    c.title = system == QLatin1String("Wii") ? "GameCube controller (Wii game)" : "GameCube buttons";
    add("STICK", { FsPad::LStick }, "Control stick");
    add("DPAD", { FsPad::DPad }, "+ Control pad");
    add("A", { coreLayout ? FsPad::B : FsPad::A }, "A");
    add("B", { coreLayout ? FsPad::A : FsPad::B }, "B");
    add("X", { coreLayout ? FsPad::Y : FsPad::X }, "X");
    add("Y", { coreLayout ? FsPad::X : FsPad::Y }, "Y");
    add("Z", { FsPad::RB }, "Z");
    add("L", { FsPad::LT }, "L");
    add("R", { FsPad::RT }, "R");
    add("CSTICK", { FsPad::RStick }, "C stick");
    add("START", { FsPad::Start }, "START/PAUSE");
  }
  else if (core == QLatin1String("mupen64plus"))
  {
    c.title = "Nintendo 64 buttons";
    add("STICK", { FsPad::LStick }, "Control stick");
    add("DPAD", { FsPad::DPad }, "+ Control pad");
    add("A", { FsPad::A }, "A");
    add("B", { FsPad::X }, "B");
    add("Z", { FsPad::LT }, "Z");
    add("L", { FsPad::LB }, "L");
    add("R", { FsPad::RB }, "R");
    add("C", { FsPad::RStick }, "C buttons");
    add("START", { FsPad::Start }, "START");
  }
  else if (core == QLatin1String("flycast"))
  {
    c.title = "Dreamcast buttons";
    if (FsGame::usesAnalogStick(fs_match_key(game->rom().name)))
    {
      add("STICK", { FsPad::LStick }, "Analog stick");
      add("DPAD", { FsPad::DPad }, "D-pad");
    }
    else
      add("DPAD", { FsPad::DPad, FsPad::LStick }, "D-pad (the left stick too)");
    if (FsGame::turnsWithStick(fs_match_key(game->rom().name)))
      add("STICK", { FsPad::RStick }, "Analog stick");
    add("A", { FsPad::A }, "A");
    add("B", { FsPad::B }, "B");
    add("X", { FsPad::X }, "X");
    add("Y", { FsPad::Y }, "Y");
    add("L", { FsPad::LT }, "L trigger");
    add("R", { FsPad::RT }, "R trigger");
    add("START", { FsPad::Start }, "START");
  }
  else if (core == QLatin1String("swanstation") || core == QLatin1String("pcsx2"))
  {
    const bool ps2 = core == QLatin1String("pcsx2");
    c.title = ps2 ? "PlayStation 2 buttons" : "PlayStation buttons";
    if (ps2 && FsGame::usesAnalogStick(fs_match_key(game->rom().name)))
    {
      add("STICK", { FsPad::LStick }, "Left analog stick");
      add("DPAD", { FsPad::DPad }, "Directional buttons");
    }
    else
      add("DPAD", { FsPad::DPad, FsPad::LStick }, "Directional buttons (the left stick too)");
    add("CROSS", { FsPad::A }, "Cross");
    add("CIRCLE", { FsPad::B }, "Circle");
    add("SQUARE", { FsPad::X }, "Square");
    add("TRIANGLE", { FsPad::Y }, "Triangle");
    add("L1", { FsPad::LB }, "L1");
    add("R1", { FsPad::RB }, "R1");
    add("L2", { FsPad::LT }, "L2");
    add("R2", { FsPad::RT }, "R2");
    if (ps2)
      add("RSTICK", { FsPad::RStick }, "Right analog stick");
    add("START", { FsPad::Start }, "START");
    add("SELECT", { FsPad::Back }, "SELECT");
  }
  return c;
}

/* The player's-pad buttons for one of the console's buttons ("Z", "CROSS"),
 * taken from the console table so both always agree */
static QList<int> fs_pad_buttons(const FsConsoleTable &console, const QString &id)
{
  for (const FsControlRow &r : console.rows)
    if (r.console == id)
      return r.buttons;
  /* The left stick also presses the D-pad in these games */
  if (id == QLatin1String("STICK"))
    for (const FsControlRow &r : console.rows)
      if (r.console == QLatin1String("DPAD") && r.buttons.contains(FsPad::LStick))
        return { FsPad::LStick };
  return {};
}

/* "{B}" in a hint becomes that console button's name on the player's pad */
static QString fs_fill_names(QString text, const FsConsoleTable &console, FsPad::Kind kind)
{
  int at = 0;
  while ((at = text.indexOf('{', at)) >= 0)
  {
    const int close = text.indexOf('}', at);
    if (close < 0)
      break;
    const QList<int> b = fs_pad_buttons(console, text.mid(at + 1, close - at - 1));
    const QString name = b.isEmpty() ? QString() : fs_button_name(b.first(), kind);
    text.replace(at, close - at + 1, name);
    at += name.size();
  }
  return text;
}

QString fs_control_tip(const FsControls &c, const FsControlRow &row, FsPad::Kind kind)
{
  return fs_fill_names(row.tip, c.console, kind);
}

/* controls.json: { "<game name>": { "core": "dolphin", "source": "...",
 * "rows": [ { "buttons": ["B"], "action": "Special", "tip": "..." } ] } }.
 * Buttons are the console's own (as printed in the game's manual); Mix-Up
 * works out where they are on the player's pad. Built in only for games
 * whose manual has been read, and a player's own controls.json next to
 * MixUp.exe adds to it or replaces entries. */
static const QJsonObject &fs_controls_db()
{
  static QJsonObject db;
  static bool loaded = false;
  if (!loaded)
  {
    loaded = true;
    for (const QString &path : { QStringLiteral(":/mixup/controls.json"), QDir::current().filePath("controls.json") })
    {
      QFile f(path);
      if (!f.open(QIODevice::ReadOnly))
        continue;
      const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
      for (auto it = o.constBegin(); it != o.constEnd(); ++it)
        db.insert(fs_match_key(it.key()), it.value());
    }
  }
  return db;
}

FsControls fs_controls_for(const FsGame *game)
{
  if (!game)
    return FsControls();
  const QJsonObject &db = fs_controls_db();
  /* "<name> pcsx2" is the entry for the PS2 version of a title that has one
   * for another console too */
  QJsonValue v = db.value(fs_match_key(game->rom().name) + game->rom().core);
  if (v.isUndefined())
    v = db.value(fs_match_key(game->rom().name));
  if (v.isUndefined())
    v = db.value(fs_match_key(QFileInfo(game->rom().path).completeBaseName()));
  FsControls plain = fs_console_controls(game);
  plain.console.rows = plain.rows;
  const FsConsoleTable &console = plain.console;
  const QString core = v.toObject().value("core").toString();
  /* A Wii game switched to a Wii controller keeps the plain list: the hints
   * here are written for the GameCube controller. */
  if (v.isObject() && (core.isEmpty() || core == game->rom().core) && plain.title != QLatin1String("Wii buttons"))
  {
    FsControls c;
    c.gameSpecific = true;
    c.title = game->rom().name;
    c.source = v.toObject().value("source").toString();
    c.console = console;
    for (const QJsonValue &rv : v.toObject().value("rows").toArray())
    {
      const QJsonObject r = rv.toObject();
      FsControlRow row;
      for (const QJsonValue &b : r.value("buttons").toArray())
        row.buttons << fs_pad_buttons(console, b.toString().trimmed().toUpper());
      row.action = r.value("action").toString();
      row.tip = r.value("tip").toString();
      if (!row.buttons.isEmpty() && !row.action.isEmpty())
        c.rows << row;
    }
    if (!c.rows.isEmpty())
      return c;
  }
  return plain;
}

/* ============================================================== hint bar */

FsHintBar::FsHintBar(QWidget *parent)
  : QWidget(parent)
{
  setMinimumHeight(52);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  connect(FsThemeNotifier::instance(), &FsThemeNotifier::changed, this, qOverload<>(&QWidget::update));
}

void FsHintBar::paintEvent(QPaintEvent *)
{
  const FsTheme &t = fs_theme();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.fillRect(rect(), t.id == "arcade" ? QColor("#0D0C21") : QColor("#0B0D11"));
  p.setPen(t.line);
  p.drawLine(0, 0, width(), 0);

  const FsPad::Kind kind = FsPad::instance()->glyphKind(m_player);
  const qreal gh = 26;
  qreal x = 22;
  const qreal y = (height() - gh) / 2;
  p.setFont(t.body(13, QFont::DemiBold));
  const QFontMetricsF fm(p.font());
  for (const Hint &h : m_hints)
  {
    const qreal gw = fs_glyph_width(h.button, kind, gh);
    fs_draw_glyph(p, QRectF(x, y, gw, gh), h.button, kind);
    x += gw + 8;
    p.setFont(t.body(13, QFont::DemiBold));
    p.setPen(t.text);
    p.drawText(QRectF(x, 0, fm.horizontalAdvance(h.text) + 2, height()), Qt::AlignVCenter, h.text);
    x += fm.horizontalAdvance(h.text) + 26;
  }
  if (!m_right.isEmpty())
  {
    p.setFont(t.body(12.5));
    p.setPen(t.muted);
    p.drawText(rect().adjusted(0, 0, -22, 0), Qt::AlignVCenter | Qt::AlignRight, m_right);
  }
}

/* ======================================================= controller art */

FsControllerArt::FsControllerArt(QWidget *parent)
  : QWidget(parent)
{
  setMinimumSize(200, 112);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  connect(FsThemeNotifier::instance(), &FsThemeNotifier::changed, this, qOverload<>(&QWidget::update));
}

/* The controller pictures are from AL2009man's Gamepad Asset Pack (MIT
 * license, art/LICENSE-Gamepad-Asset-Pack.txt). Button centres are in the
 * picture's own units, `width` wide. */
namespace
{
struct PadSpot
{
  int button;
  qreal x, y, w, h; // h 0: a circle of radius w
};

struct PadPicture
{
  const char *file;
  qreal width;
  QVector<PadSpot> spots;
};

const PadPicture &fs_pad_picture(FsPad::Kind kind)
{
  static const PadPicture xbox = {
    ":/mixup/art/pad_xbox.png", 800,
    { { FsPad::LStick, 183, 233, 58, 0 }, { FsPad::RStick, 509, 350, 58, 0 }, { FsPad::DPad, 290, 342, 60, 0 },
      { FsPad::A, 613, 267, 32, 0 },      { FsPad::B, 670, 212, 32, 0 },      { FsPad::X, 558, 218, 32, 0 },
      { FsPad::Y, 616, 162, 32, 0 },      { FsPad::Back, 338, 219, 24, 0 },   { FsPad::Start, 460, 219, 24, 0 },
      { FsPad::LB, 160, 74, 124, 34 },    { FsPad::RB, 640, 74, 124, 34 },    { FsPad::LT, 172, 20, 60, 38 },
      { FsPad::RT, 625, 20, 60, 38 } }
  };
  static const PadPicture playstation = {
    ":/mixup/art/pad_dualsense.png", 800,
    { { FsPad::LStick, 269, 348, 55, 0 }, { FsPad::RStick, 531, 348, 55, 0 }, { FsPad::DPad, 142, 234, 68, 0 },
      { FsPad::A, 656, 283, 30, 0 },      { FsPad::B, 718, 232, 30, 0 },      { FsPad::X, 597, 234, 30, 0 },
      { FsPad::Y, 660, 183, 30, 0 },      { FsPad::Back, 205, 155, 20, 0 },   { FsPad::Start, 595, 155, 20, 0 },
      { FsPad::LB, 142, 73, 124, 34 },    { FsPad::RB, 658, 73, 124, 34 },    { FsPad::LT, 150, 26, 60, 38 },
      { FsPad::RT, 650, 26, 60, 38 } }
  };
  /* Nintendo pads: A is the bottom button's position, whatever it's labelled */
  static const PadPicture nintendo = {
    ":/mixup/art/pad_switchpro.png", 1000,
    { { FsPad::LStick, 225, 232, 74, 0 }, { FsPad::RStick, 630, 371, 74, 0 }, { FsPad::DPad, 347, 371, 80, 0 },
      { FsPad::A, 762, 300, 36, 0 },      { FsPad::B, 841, 232, 36, 0 },      { FsPad::X, 685, 232, 36, 0 },
      { FsPad::Y, 762, 163, 36, 0 },      { FsPad::Back, 377, 157, 25, 0 },   { FsPad::Start, 622, 157, 25, 0 },
      { FsPad::LB, 190, 68, 130, 40 },    { FsPad::RB, 810, 68, 130, 40 },    { FsPad::LT, 245, 24, 100, 38 },
      { FsPad::RT, 755, 24, 100, 38 } }
  };
  return kind == FsPad::PlayStation ? playstation : kind == FsPad::Nintendo ? nintendo : xbox;
}
} // namespace

void FsControllerArt::paintEvent(QPaintEvent *)
{
  const PadPicture &pic = fs_pad_picture(m_kind);
  static QHash<QString, QPixmap> full; // each picture is read once
  QPixmap &source = full[QString::fromLatin1(pic.file)];
  if (source.isNull())
    source.load(QString::fromLatin1(pic.file));
  if (source.isNull())
    return;

  /* Scaled once per size; a little room around it for the glow */
  const qreal dpr = devicePixelRatioF();
  const QSize room(width() - 12, height() - 12);
  const QSize fit = source.size().scaled(room, Qt::KeepAspectRatio);
  const QString key = QString::fromLatin1(pic.file) + QString::number(fit.width() * dpr);
  if (m_scaledKey != key)
  {
    m_scaledKey = key;
    m_scaled = source.scaled(fit * dpr, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m_scaled.setDevicePixelRatio(dpr);
  }

  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  const QPointF origin((width() - fit.width()) / 2.0, (height() - fit.height()) / 2.0);
  p.drawPixmap(origin, m_scaled);

  /* The buttons the game uses: a ring and glow in the player's colour, light
   * inside so the button's own letter still reads */
  const QColor accent = m_accent.isValid() ? m_accent : fs_theme().p1;
  const qreal k = fit.width() / pic.width;
  const bool anyDirection = m_lit.contains(FsPad::Up) || m_lit.contains(FsPad::Down) ||
                            m_lit.contains(FsPad::Left) || m_lit.contains(FsPad::Right);
  for (const PadSpot &s : pic.spots)
  {
    if (!m_lit.contains(s.button) && !(s.button == FsPad::DPad && anyDirection))
      continue;
    const bool circle = s.h == 0;
    const QPointF c = origin + QPointF(s.x, s.y) * k;
    const QSizeF size = circle ? QSizeF(2 * s.w, 2 * s.w) * k : QSizeF(s.w, s.h) * k;
    const QRectF r(c - QPointF(size.width() / 2, size.height() / 2), size);
    const qreal radius = qMin(r.width(), r.height()) / 2;
    p.setBrush(Qt::NoBrush);
    for (int i = 4; i >= 1; i--)
    {
      QColor g = accent;
      g.setAlpha(75 - i * 14);
      p.setPen(QPen(g, 3));
      const qreal grow = i * 2.2;
      p.drawRoundedRect(r.adjusted(-grow, -grow, grow, grow), radius + grow, radius + grow);
    }
    QColor inside = accent;
    inside.setAlpha(55);
    p.setBrush(inside);
    p.setPen(QPen(accent, qMax(2.0, 5 * k + 0.6)));
    p.drawRoundedRect(r, radius, radius);
  }
}
