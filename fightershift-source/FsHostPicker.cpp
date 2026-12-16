#include "FsHostPicker.h"

#include "FsCatalog.h"
#include "FsGame.h"
#include "FsLibrary.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QSet>
#include <QToolButton>
#include <QVBoxLayout>

/* Same grid and icon size as derailleur's picker */
#define FS_PICKER_COLUMNS 4
#define FS_PICKER_ICON_W 160
#define FS_PICKER_ICON_H 120

static QColor fs_system_color(const QString &system)
{
  if (system.contains("GameCube"))
    return QColor("#5B4BB7");
  if (system.contains("64"))
    return QColor("#2E8B57");
  if (system.contains("Wii"))
    return QColor("#3A8DDE");
  if (system.contains("Dreamcast"))
    return QColor("#E8742A");
  return QColor("#555566");
}

static QString fs_system_for_core(const QString &core)
{
  if (core == "dolphin")
    return "GameCube / Wii";
  if (core == "mupen64plus")
    return "Nintendo 64";
  if (core == "flycast")
    return "Dreamcast";
  if (core == "mgba")
    return "Game Boy Advance";
  return QString();
}

/* derailleur shows each game's title screen. Mix-Up doesn't ship other games'
 * artwork, so each button is a card: the game's name on its system's colour,
 * with the Mix-Up split across it. */
static QPixmap fs_card(const QString &name, const QString &system)
{
  QPixmap pm(FS_PICKER_ICON_W * 2, FS_PICKER_ICON_H * 2);
  QPainter p(&pm);
  const QRectF r(0, 0, pm.width(), pm.height());
  const QColor base = fs_system_color(system);

  p.setRenderHint(QPainter::Antialiasing);
  p.fillRect(r, base.darker(160));
  QPolygonF upper;
  upper << QPointF(0, 0) << QPointF(r.width(), 0) << QPointF(r.width(), r.height() * 0.35)
        << QPointF(0, r.height() * 0.6);
  p.setPen(Qt::NoPen);
  p.setBrush(base);
  p.drawPolygon(upper);

  QFont title;
  title.setBold(true);
  title.setPixelSize(30);
  p.setFont(title);
  p.setPen(Qt::white);
  p.drawText(r.adjusted(14, 10, -14, -40), Qt::AlignCenter | Qt::TextWordWrap, name);

  QFont smallFont;
  smallFont.setPixelSize(20);
  p.setFont(smallFont);
  p.setPen(QColor(255, 255, 255, 200));
  p.drawText(r.adjusted(10, 0, -10, -10), Qt::AlignHCenter | Qt::AlignBottom, system);
  p.end();
  return pm;
}

/* Grayed card with a circled "?" in the corner, as derailleur's dr_missing_icon */
static QIcon fs_missing_icon(const QIcon &base, const QToolButton *btn)
{
  QPixmap pm = base.pixmap(QSize(FS_PICKER_ICON_W, FS_PICKER_ICON_H), QIcon::Disabled);
  const qreal w = pm.width() / pm.devicePixelRatio();
  const qreal h = pm.height() / pm.devicePixelRatio();
  const qreal d = 28;
  const QRectF circle(w - d - 4, h - d - 4, d, d);
  QPainter p(&pm);
  QFont font = btn->font();

  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(Qt::white, 2));
  p.setBrush(btn->palette().color(QPalette::Highlight));
  p.drawEllipse(circle);
  font.setBold(true);
  font.setPixelSize(static_cast<int>(d * 0.65));
  p.setFont(font);
  p.drawText(circle, Qt::AlignCenter, QStringLiteral("?"));
  p.end();

  return QIcon(pm);
}

FsHostPicker::FsHostPicker(const QString &baseDir, const QList<FsGame *> &games, QWidget *parent)
  : QScrollArea(parent)
  , m_baseDir(baseDir)
{
  auto *layout = new QVBoxLayout();
  auto *label = new QLabel(tr("Choose Host"));

  m_page = new QWidget(this);
  m_page->setLayout(layout);
  m_grid = new QGridLayout;
  label->setAlignment(Qt::AlignCenter);
  layout->addStretch();
  layout->addWidget(label);
  layout->addLayout(m_grid);
  layout->addStretch();

  /* Every game file in roms, by match key */
  QHash<QString, FsGame *> byKey;
  for (FsGame *g : games)
    byKey.insert(fs_match_key(QFileInfo(g->rom().path).completeBaseName()), g);
  QHash<QString, QString> filesByKey;
  const QFileInfoList files = QDir(baseDir + "/roms").entryInfoList(QDir::Files, QDir::Name);
  for (const QFileInfo &f : files)
    if (!fs_core_for_extension(f.suffix()).isEmpty())
      filesByKey.insert(fs_match_key(f.completeBaseName()), f.absoluteFilePath());

  QSet<FsGame *> shown;

  /* The games in the roms list first, in its order */
  for (const FsCatalogGame &c : fs_catalog())
  {
    const QString key = fs_match_key(c.file);
    FsGame *game = byKey.value(key);
    const QString path = filesByKey.value(key, QDir(baseDir + "/roms").absoluteFilePath(c.file));
    const QString core = fs_core_for_extension(QFileInfo(path).suffix());

    if (game)
      shown.insert(game);
    addButton(c.name, c.system, path, core, game);
  }

  /* Then any other game found in the roms folder, like derailleur's custom ROMs */
  for (FsGame *g : games)
    if (!shown.contains(g))
      addButton(g->rom().name, fs_system_for_core(g->rom().core), g->rom().path, g->rom().core, g);

  setWidget(m_page);
  setWidgetResizable(true);
  setFrameShape(QFrame::NoFrame);
}

void FsHostPicker::addButton(const QString &name, const QString &system, const QString &romPath,
  const QString &core, FsGame *game)
{
  QToolButton *btn = new QToolButton(m_page);
  const QIcon icon(fs_card(name, system));
  const QString coresDir = m_baseDir + "/cores";
  auto refresh = [btn, icon, romPath, core, coresDir, game]() {
    QStringList missing;

    if (!QFile::exists(romPath))
      missing.append(QDir::toNativeSeparators(romPath));
    if (!core.isEmpty() && !QFile::exists(fs_core_file(coresDir, core)))
      missing.append(QDir::toNativeSeparators(fs_core_file(coresDir, core)));
    /* A file added after Mix-Up started is only picked up on the next start */
    if (missing.isEmpty() && !game)
      missing.append(QDir::toNativeSeparators(romPath) + "  (restart Mix-Up to load it)");
    btn->setIcon(missing.isEmpty() ? icon : fs_missing_icon(icon, btn));
    return missing;
  };

  btn->setText(name);
  btn->setIconSize(QSize(FS_PICKER_ICON_W, FS_PICKER_ICON_H));
  btn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
  btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  refresh();

  connect(btn, &QToolButton::clicked, this, [this, name, refresh, game]() {
    const QStringList missing = refresh();

    if (missing.isEmpty() && game)
      emit hostChosen(game);
    else
      QMessageBox::warning(this, name,
        tr("%1 can't be started because these files are missing:\n\n%2")
          .arg(name, missing.join("\n")));
  });

  m_grid->addWidget(btn, m_count / FS_PICKER_COLUMNS, m_count % FS_PICKER_COLUMNS);
  m_count++;
}
