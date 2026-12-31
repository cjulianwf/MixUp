#include "FsTheme.h"

#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QSettings>
#include <QWidget>

static QSettings &fs_ini()
{
  /* The same file the rest of Mix-Up reads ("controls/..."), next to the exe:
   * main() makes the program folder the working directory */
  static QSettings ini(QDir::current().filePath("mixup.ini"), QSettings::IniFormat);
  return ini;
}

QVariant fs_setting(const QString &key, const QVariant &fallback)
{
  return fs_ini().value("ui/" + key, fallback);
}

void fs_set_setting(const QString &key, const QVariant &value)
{
  fs_ini().setValue("ui/" + key, value);
  fs_ini().sync();
}

bool fs_setting_show_controls() { return fs_setting("show_controls", true).toBool(); }
int fs_setting_ready_start() { return qBound(0, fs_setting("ready_start", FsReadyBothPress).toInt(), 1); }
int fs_setting_glyphs() { return qBound(0, fs_setting("glyphs", FsGlyphEachPad).toInt(), 2); }
int fs_setting_default_target()
{
  const int t = fs_setting("default_target", 5).toInt();
  return qBound(5, t - t % 5, 100);
}
int fs_setting_default_pool()
{
  const int p = fs_setting("default_pool", 6).toInt();
  return qBound(2, p - p % 2, 20);
}
bool fs_setting_blind_picks() { return fs_setting("blind_picks", false).toBool(); }
bool fs_setting_hide_setup_needed() { return fs_setting("hide_setup_needed", true).toBool(); }

/* ---- looks ---- */

QFont FsTheme::display(qreal px) const
{
  QFont f(displayFamily);
  f.setPixelSize(qMax(6, qRound(px * displayScale)));
  f.setItalic(displayItalic);
  f.setWeight(displayFamily.startsWith("Barlow") ? QFont::ExtraBold : QFont::Normal);
  f.setHintingPreference(QFont::PreferNoHinting);
  return f;
}

QFont FsTheme::body(qreal px, int weight) const
{
  QFont f(bodyFamily);
  f.setPixelSize(qMax(6, qRound(px)));
  f.setWeight(static_cast<QFont::Weight>(weight));
  return f;
}

static FsTheme fs_make_midnight()
{
  FsTheme t;
  t.id = "midnight";
  t.name = "Midnight";
  t.bg = QColor("#0E1014");
  t.panel = QColor("#161920");
  t.panel2 = QColor("#1F2430");
  t.line = QColor("#2A2F3B");
  t.text = QColor("#F2F3F5");
  t.muted = QColor("#A7ADB8");
  t.p1 = QColor("#FF5A2B");
  t.p2 = QColor("#22B5FF");
  t.gold = QColor("#F5C451");
  t.good = QColor("#8EE3A8");
  t.warn = QColor("#FFB199");
  t.onAccent = QColor("#120A06");
  t.displayFamily = "Barlow Condensed";
  t.bodyFamily = "Inter";
  t.displayItalic = true;
  t.displayUpper = true;
  t.displayScale = 1.0;
  t.radius = 14;
  t.glow = false;
  return t;
}

static FsTheme fs_make_arcade()
{
  FsTheme t;
  t.id = "arcade";
  t.name = "Arcade";
  t.bg = QColor("#0A0A1A");
  t.panel = QColor("#100F26");
  t.panel2 = QColor("#1B1A3D");
  t.line = QColor("#2C2B52");
  t.text = QColor("#E9E7FF");
  t.muted = QColor("#9B98CF");
  t.p1 = QColor("#FF6A3D");
  t.p2 = QColor("#39C6FF");
  t.gold = QColor("#FFD447");
  t.good = QColor("#7CF29A");
  t.warn = QColor("#FFD447");
  t.onAccent = QColor("#120806");
  t.displayFamily = "Press Start 2P";
  t.bodyFamily = "Chakra Petch";
  t.displayItalic = false;
  t.displayUpper = true;
  t.displayScale = 0.46;
  t.radius = 0;
  t.glow = true;
  return t;
}

static const FsTheme &fs_midnight()
{
  static const FsTheme t = fs_make_midnight();
  return t;
}

static const FsTheme &fs_arcade()
{
  static const FsTheme t = fs_make_arcade();
  return t;
}

static QString g_themeId;

const FsTheme &fs_theme_by_id(const QString &id)
{
  return id == QLatin1String("arcade") ? fs_arcade() : fs_midnight();
}

const FsTheme &fs_theme()
{
  if (g_themeId.isEmpty())
    g_themeId = fs_setting("theme", "midnight").toString();
  return fs_theme_by_id(g_themeId);
}

FsThemeNotifier *FsThemeNotifier::instance()
{
  static FsThemeNotifier n;
  return &n;
}

QString fs_theme_stylesheet()
{
  const FsTheme &t = fs_theme();
  const QString r = QString::number(t.radius);
  const QString rs = QString::number(t.radius ? 8 : 0);

  /* Plain widgets (Log, the test mode list, dialogs, the setup buttons) in the
   * current look. Custom pages draw themselves. */
  return QString(R"(
QWidget { background: %1; color: %2; font-family: "%3"; font-size: 14px; }
QToolTip { background: %4; color: %2; border: 1px solid %5; padding: 6px; }
QLabel { background: transparent; }
QPushButton { background: %6; color: %2; border: 1px solid %5; border-radius: %8px; padding: 9px 16px; font-weight: 600; }
QPushButton:hover { border-color: %9; }
QPushButton:focus { border: 2px solid %9; }
QPushButton:disabled { color: %7; background: %4; }
QPushButton[accent="true"] { background: %9; color: %10; border: 0; }
QLineEdit, QComboBox, QPlainTextEdit, QTreeWidget, QListWidget { background: %4; color: %2; border: 1px solid %5; border-radius: %8px; padding: 6px; selection-background-color: %6; selection-color: %2; }
QComboBox::drop-down { border: 0; width: 24px; }
QComboBox QAbstractItemView { background: %4; color: %2; border: 1px solid %5; selection-background-color: %6; }
QTreeWidget::item, QListWidget::item { padding: 6px; }
QTreeWidget::item:selected { background: %6; color: %2; }
QCheckBox { spacing: 8px; }
QScrollArea { border: 0; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: %5; border-radius: 4px; min-height: 30px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: %5; border-radius: 4px; min-width: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QMessageBox { background: %4; }
QListWidget#fsSidebar { background: %11; border: 0; border-right: 1px solid %5; border-radius: 0; padding: 8px 10px; font-size: 14px; outline: 0; }
QListWidget#fsSidebar::item { padding: 12px 12px; border-radius: %12px; color: %7; margin: 2px 0; }
QListWidget#fsSidebar::item:selected { background: %6; color: %2; border-left: 3px solid %9; }
QListWidget#fsSidebar::item:hover:!selected { background: %4; }
QWidget#fsSidebarHead { background: %11; border-right: 1px solid %5; }
)")
    .arg(t.bg.name(), t.text.name(), t.bodyFamily, t.panel.name(), t.line.name(), t.panel2.name(),
         t.muted.name(), rs, t.p1.name())
    .arg(t.onAccent.name(), t.id == "arcade" ? QString("#0D0C21") : QString("#13161C"), rs);
}

void fs_theme_init()
{
  static bool loaded = false;

  if (!loaded)
  {
    loaded = true;
    const QStringList files = { "BarlowCondensed-ExtraBoldItalic.ttf", "BarlowCondensed-BoldItalic.ttf",
                                "Inter-Regular.ttf", "Inter-Medium.ttf", "Inter-SemiBold.ttf",
                                "Inter-Bold.ttf", "Inter-ExtraBold.ttf", "PressStart2P-Regular.ttf",
                                "ChakraPetch-Medium.ttf", "ChakraPetch-SemiBold.ttf", "ChakraPetch-Bold.ttf" };
    for (const QString &f : files)
      QFontDatabase::addApplicationFont(":/mixup/fonts/" + f);
  }
  qApp->setFont(fs_theme().body(14));
  qApp->setStyleSheet(fs_theme_stylesheet());
}

void fs_theme_set(const QString &id)
{
  g_themeId = (id == QLatin1String("arcade")) ? QStringLiteral("arcade") : QStringLiteral("midnight");
  fs_set_setting("theme", g_themeId);
  fs_theme_init();
  emit FsThemeNotifier::instance()->changed();
  for (QWidget *w : QApplication::allWidgets())
    w->update();
}
