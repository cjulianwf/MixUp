#include "FsHostPicker.h"

#include "FsCatalog.h"
#include "FsGame.h"

#include <QCollator>
#include <algorithm>
#include "FsLibrary.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QSet>
#include <QToolButton>
#include <QVBoxLayout>

/* Same grid as derailleur's picker. The picture is portrait so box art fits. */
#define FS_PICKER_COLUMNS 4
#define FS_PICKER_ICON_W 132
#define FS_PICKER_ICON_H 176

static const char *const fs_systems[] = { "GameCube", "Nintendo 64", "Wii", "Dreamcast", "PlayStation", "PlayStation 2" };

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
  /* PlayStation's grey, and the PS2's deep blue */
  if (system.contains("PlayStation 2"))
    return QColor("#1F3FA8");
  if (system.contains("PlayStation"))
    return QColor("#7A7F8C");
  return QColor("#555566");
}

/* Without box art, a card: the game's name on its system's colour, with the
 * Mix-Up split across it */
static QPixmap fs_card(const QString &name, const QString &system)
{
  QPixmap pm(FS_PICKER_ICON_W * 2, FS_PICKER_ICON_H * 2);
  QPainter p(&pm);
  const QRectF r(0, 0, pm.width(), pm.height());
  const QColor base = fs_system_color(system);

  p.setRenderHint(QPainter::Antialiasing);
  p.fillRect(r, base.darker(160));
  QPolygonF upper;
  upper << QPointF(0, 0) << QPointF(r.width(), 0) << QPointF(r.width(), r.height() * 0.4)
        << QPointF(0, r.height() * 0.62);
  p.setPen(Qt::NoPen);
  p.setBrush(base);
  p.drawPolygon(upper);

  QFont title;
  title.setBold(true);
  title.setPixelSize(30);
  p.setFont(title);
  p.setPen(Qt::white);
  p.drawText(r.adjusted(14, 10, -14, -50), Qt::AlignCenter | Qt::TextWordWrap, name);

  QFont smallFont;
  smallFont.setPixelSize(20);
  p.setFont(smallFont);
  p.setPen(QColor(255, 255, 255, 200));
  p.drawText(r.adjusted(10, 0, -10, -12), Qt::AlignHCenter | Qt::AlignBottom, system);
  p.end();
  return pm;
}

/* A picture scaled to fit the button, centred, keeping its shape */
static QPixmap fs_fit(const QImage &img)
{
  QPixmap pm(FS_PICKER_ICON_W * 2, FS_PICKER_ICON_H * 2);
  pm.fill(Qt::transparent);
  const QImage scaled = img.scaled(pm.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
  QPainter p(&pm);
  p.drawImage((pm.width() - scaled.width()) / 2, (pm.height() - scaled.height()) / 2, scaled);
  p.end();
  return pm;
}

/* Grayed picture with a circled "?" in the corner, as derailleur's dr_missing_icon */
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

/* "SETUP NEEDED" band across the bottom of the picture: the game still needs
 * its one-time setup (menu steps, then who wins) before it can be played */
static QIcon fs_setup_icon(const QIcon &base, const QToolButton *btn)
{
  QPixmap pm = base.pixmap(QSize(FS_PICKER_ICON_W, FS_PICKER_ICON_H));
  const qreal w = pm.width() / pm.devicePixelRatio();
  const qreal h = pm.height() / pm.devicePixelRatio();
  const QRectF band(0, h - 34, w, 30);
  QPainter p(&pm);
  QFont font = btn->font();

  p.setRenderHint(QPainter::Antialiasing);
  p.fillRect(band, QColor(214, 96, 0, 230));
  p.setPen(Qt::white);
  font.setBold(true);
  font.setPixelSize(14);
  p.setFont(font);
  p.drawText(band, Qt::AlignCenter, QStringLiteral("SETUP NEEDED"));
  p.end();

  return QIcon(pm);
}

void FsHostPicker::refreshBadges()
{
  for (const auto &refresh : m_refreshers)
    refresh();
}

void FsHostPicker::showEvent(QShowEvent *event)
{
  /* Setups finish while playing: bring the badges up to date */
  refreshBadges();
  QScrollArea::showEvent(event);
}

FsHostPicker::FsHostPicker(const QString &baseDir, const QList<FsGame *> &games, QWidget *parent)
  : QScrollArea(parent)
  , m_baseDir(baseDir)
{
  auto *layout = new QVBoxLayout();
  auto *label = new QLabel(tr("Choose Host"));

  m_page = new QWidget(this);
  m_page->setLayout(layout);
  label->setAlignment(Qt::AlignCenter);
  layout->addWidget(label);

  /* Pictures in the boxart folder, by match key of their file name */
  const QStringList imageTypes = { "png", "jpg", "jpeg", "bmp", "webp" };
  const QFileInfoList pics = QDir(baseDir + "/boxart").entryInfoList(QDir::Files, QDir::Name);
  for (const QFileInfo &f : pics)
    if (imageTypes.contains(f.suffix().toLower()))
      m_boxArt.insert(fs_match_key(f.completeBaseName()), f.absoluteFilePath());

  /* Every game file in roms, by match key and core: the same name can be on
   * two consoles (a Dreamcast and a PlayStation version) */
  QHash<QString, FsGame *> byKey;
  for (FsGame *g : games)
    byKey.insert(fs_match_key(QFileInfo(g->rom().path).completeBaseName()) + "|" + g->rom().core, g);
  QHash<QString, QString> filesByKey;
  const QFileInfoList files = fs_rom_files(baseDir + "/roms");
  for (const QFileInfo &f : files)
    filesByKey.insert(fs_match_key(f.completeBaseName()) + "|" + fs_core_for_file(f), f.absoluteFilePath());

  QList<Section> sections;
  for (const char *s : fs_systems)
    sections.append(Section{ QString::fromLatin1(s), {}, {} });
  QSet<FsGame *> shown;

  /* The games in the roms list, in its order, under their system */
  for (const FsCatalogGame &c : fs_catalog())
  {
    const QString core = fs_core_for_system(c.system);
    const QString key = fs_match_key(c.file) + "|" + core;
    Entry e;
    e.name = c.name;
    e.game = byKey.value(key);
    e.romPath = filesByKey.value(key, QDir(baseDir + "/roms").absoluteFilePath(c.file));
    e.core = core.isEmpty() ? fs_core_for_extension(QFileInfo(e.romPath).suffix()) : core;

    Section *section = nullptr;
    for (Section &s : sections)
      if (s.system == c.system)
        section = &s;
    if (!section)
    {
      sections.append(Section{ c.system, {}, {} });
      section = &sections.last();
    }
    if (e.game)
      shown.insert(e.game);
    (e.game ? section->owned : section->missing).append(e);
  }

  /* Then any other game found in the roms folder, like derailleur's custom ROMs */
  Section other{ tr("Other games"), {}, {} };
  for (FsGame *g : games)
    if (!shown.contains(g))
      other.owned.append(Entry{ g->rom().name, g->rom().path, g->rom().core, g });
  sections.append(other);

  /* Each system's games in alphabetical order (numbers in order: 2 before 10) */
  QCollator collator;
  collator.setCaseSensitivity(Qt::CaseInsensitive);
  collator.setNumericMode(true);
  const auto byName = [&collator](const Entry &a, const Entry &b) { return collator.compare(a.name, b.name) < 0; };
  for (Section &s : sections)
  {
    std::stable_sort(s.owned.begin(), s.owned.end(), byName);
    std::stable_sort(s.missing.begin(), s.missing.end(), byName);
  }

  for (const Section &s : sections)
    if (!s.owned.isEmpty() || !s.missing.isEmpty())
      addSection(layout, s);
  layout->addStretch();

  setWidget(m_page);
  setWidgetResizable(true);
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setFrameShape(QFrame::NoFrame);
}

void FsHostPicker::addSection(QVBoxLayout *layout, const Section &section)
{
  auto *header = new QLabel(section.system, m_page);
  QFont font = header->font();
  font.setBold(true);
  font.setPointSizeF(font.pointSizeF() * 1.15);
  header->setFont(font);
  layout->addSpacing(8);
  layout->addWidget(header);

  auto *line = new QFrame(m_page);
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);
  layout->addWidget(line);

  if (!section.owned.isEmpty())
  {
    auto *grid = new QGridLayout;
    for (int i = 0; i < section.owned.size(); i++)
      addButton(grid, i, section.system, section.owned[i]);
    for (int c = 0; c < FS_PICKER_COLUMNS; c++)
      grid->setColumnStretch(c, 1);
    layout->addLayout(grid);
  }

  if (!section.missing.isEmpty())
  {
    const int n = section.missing.size();
    const QString games = n == 1 ? tr("game") : tr("games");
    const QString closed = section.owned.isEmpty()
      ? tr("%1 %2 %3 you don't have").arg(n).arg(section.system, games)
      : tr("%1 more %2 %3 you don't have").arg(n).arg(section.system, games);

    auto *toggle = new QToolButton(m_page);
    toggle->setText(closed);
    toggle->setCheckable(true);
    toggle->setAutoRaise(true);
    toggle->setArrowType(Qt::RightArrow);
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    layout->addWidget(toggle);

    auto *box = new QWidget(m_page);
    auto *grid = new QGridLayout(box);
    grid->setContentsMargins(0, 0, 0, 0);
    for (int i = 0; i < n; i++)
      addButton(grid, i, section.system, section.missing[i]);
    for (int c = 0; c < FS_PICKER_COLUMNS; c++)
      grid->setColumnStretch(c, 1);
    box->setVisible(false);
    layout->addWidget(box);

    connect(toggle, &QToolButton::toggled, this, [toggle, box](bool open) {
      toggle->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
      box->setVisible(open);
    });
  }
}

QIcon FsHostPicker::boxArt(const QString &name, const QString &romPath) const
{
  /* A picture named like the game, or like its file in roms */
  QString path = m_boxArt.value(fs_match_key(name));
  if (path.isEmpty())
    path = m_boxArt.value(fs_match_key(QFileInfo(romPath).completeBaseName()));
  if (path.isEmpty())
    return QIcon();

  QImageReader reader(path);
  reader.setAutoTransform(true);
  const QImage img = reader.read();
  return img.isNull() ? QIcon() : QIcon(fs_fit(img));
}

void FsHostPicker::addButton(QGridLayout *grid, int index, const QString &system, const Entry &entry)
{
  QToolButton *btn = new QToolButton(m_page);
  QIcon art = boxArt(entry.name, entry.romPath);
  const QString cardSystem = system == tr("Other games") ? fs_system_for_core(entry.core) : system;
  const QIcon icon = art.isNull() ? QIcon(fs_card(entry.name, cardSystem)) : art;
  const QString coresDir = m_baseDir + "/cores";
  const QString romPath = entry.romPath;
  const QString core = entry.core;
  FsGame *game = entry.game;
  const QString fullName = entry.name;
  auto refresh = [btn, icon, romPath, core, coresDir, game, fullName]() {
    QStringList missing;

    if (!QFile::exists(romPath))
      missing.append(QDir::toNativeSeparators(romPath));
    if (!core.isEmpty() && !QFile::exists(fs_core_file(coresDir, core)))
      missing.append(QDir::toNativeSeparators(fs_core_file(coresDir, core)));
    /* A file added after Mix-Up started is only picked up on the next start */
    if (missing.isEmpty() && !game)
      missing.append(QDir::toNativeSeparators(romPath) + "  (restart Mix-Up to load it)");
    if (!missing.isEmpty())
      btn->setIcon(fs_missing_icon(icon, btn));
    else if (game && game->needsSetup())
      btn->setIcon(fs_setup_icon(icon, btn));
    else
      btn->setIcon(icon);
    btn->setToolTip(missing.isEmpty() && game && game->needsSetup()
      ? tr("%1\nSetup needed: the first time it comes up, get it to character select, "
           "then show the program who wins a few times.").arg(fullName)
      : fullName);
    return missing;
  };

  /* Long names are shortened to the card's width; the full name shows on hover */
  btn->setText(btn->fontMetrics().elidedText(entry.name, Qt::ElideRight, FS_PICKER_ICON_W + 24));
  btn->setIconSize(QSize(FS_PICKER_ICON_W, FS_PICKER_ICON_H));
  btn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
  btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  refresh();
  m_refreshers.append([refresh]() { refresh(); });

  const QString name = entry.name;
  connect(btn, &QToolButton::clicked, this, [this, name, refresh, game]() {
    const QStringList missing = refresh();

    if (missing.isEmpty() && game)
      emit hostChosen(game);
    else
      QMessageBox::warning(this, name,
        tr("%1 can't be started because these files are missing:\n\n%2")
          .arg(name, missing.join("\n")));
  });

  grid->addWidget(btn, index / FS_PICKER_COLUMNS, index % FS_PICKER_COLUMNS);
}
