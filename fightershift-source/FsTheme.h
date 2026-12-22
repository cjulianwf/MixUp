#ifndef FS_THEME_H
#define FS_THEME_H

#include <QColor>
#include <QFont>
#include <QObject>
#include <QString>
#include <QVariant>

/**
 * Mix-Up's two looks, chosen on the Settings page:
 *  - Midnight (the default): dark, Barlow Condensed headings, Inter text.
 *  - Arcade: navy with neon, Press Start 2P headings, Chakra Petch text.
 * Both have exactly the same screens and options; only colours and fonts
 * differ. Custom-drawn widgets read the colours from fs_theme() when they
 * paint, and repaint when FsThemeNotifier::changed() fires.
 */
struct FsTheme
{
  QString id;      // "midnight" or "arcade"
  QString name;    // shown on the Settings page
  QColor bg;       // window background
  QColor panel;    // cards and panels
  QColor panel2;   // inputs, inner boxes, selected rows
  QColor line;     // borders
  QColor text;
  QColor muted;    // secondary text (4.5:1 or better on bg and panel)
  QColor p1;       // Player 1 (orange)
  QColor p2;       // Player 2 (blue)
  QColor gold;     // match wins only
  QColor good;     // ready / joined
  QColor warn;     // setup needed
  QColor onAccent; // text on a P1/P2 coloured button
  QString displayFamily;
  QString bodyFamily;
  bool displayItalic = true;
  bool displayUpper = true;
  qreal displayScale = 1.0; // Press Start 2P is much wider than Barlow
  int radius = 14;          // 0 for Arcade's square corners
  bool glow = false;        // Arcade: neon glow on accents and scanlines

  QFont display(qreal px) const;
  QFont body(qreal px, int weight = QFont::Normal) const;
  QString displayText(const QString &s) const { return displayUpper ? s.toUpper() : s; }
};

/// The look in use now
const FsTheme &fs_theme();

/// Both looks, Midnight first
const FsTheme &fs_theme_by_id(const QString &id);

/// Loads the bundled fonts once and applies the saved look to the whole app
void fs_theme_init();

/// Switches the look (saved in mixup.ini) and restyles every window
void fs_theme_set(const QString &id);

/// The style sheet for ordinary Qt widgets in the current look
QString fs_theme_stylesheet();

class FsThemeNotifier : public QObject
{
  Q_OBJECT

public:
  static FsThemeNotifier *instance();

signals:
  void changed();
};

/* ---- Settings kept in mixup.ini (next to MixUp.exe), section [ui] ---- */

enum FsReadyStart
{
  FsReadyBothPress = 0, // both players press A
  FsReadyAfter5s = 1    // starts by itself after 5 seconds (A starts it sooner)
};

enum FsGlyphStyle
{
  FsGlyphEachPad = 0, // each player's hints match their own controller
  FsGlyphXbox = 1,
  FsGlyphPlayStation = 2
};

QVariant fs_setting(const QString &key, const QVariant &fallback);
void fs_set_setting(const QString &key, const QVariant &value);

/* The ui settings with their defaults */
bool fs_setting_show_controls();      // controls on the ready-up screen
int fs_setting_ready_start();         // FsReadyStart
int fs_setting_glyphs();              // FsGlyphStyle
int fs_setting_default_target();      // 5..100, steps of 5
int fs_setting_default_pool();        // even, 2..20
bool fs_setting_blind_picks();        // pick mode default
bool fs_setting_hide_setup_needed();  // the "ready to play" filter, default on

#endif
