#ifndef FS_UI_H
#define FS_UI_H

#include "FsPad.h"

#include <QHash>
#include <QList>
#include <QPixmap>
#include <QString>
#include <QWidget>

class FsGame;
class QPainter;

/* ---- drawing helpers shared by Mix-Up's screens ---- */

/// A controller button picture (A/B/X/Y, Cross/Circle..., LB, stick, D-pad)
void fs_draw_glyph(QPainter &p, const QRectF &r, int button, FsPad::Kind kind);
/// How wide fs_draw_glyph draws `button` at height h
qreal fs_glyph_width(int button, FsPad::Kind kind, qreal h);
/// The button's name on that controller ("A", "Cross", "LB", "R2"...)
QString fs_button_name(int button, FsPad::Kind kind);

/// A panel in the current look: rounded (Midnight) or square (Arcade)
void fs_draw_panel(QPainter &p, const QRectF &r, const QColor &fill, const QColor &border,
                   qreal borderWidth = 1.0);
/// Heading text in the look's display font (uppercased, italic in Midnight)
void fs_draw_display(QPainter &p, const QRectF &r, int flags, const QString &text, qreal px,
                     const QColor &color);
/// The Mix-Up wordmark: MIX in P1 orange, -UP in P2 blue
void fs_draw_wordmark(QPainter &p, const QPointF &baselineLeft, qreal px);
/// A trophy (match wins); gold in both looks
void fs_draw_trophy(QPainter &p, const QRectF &r, const QColor &color);

/// The Mix-Up icon, cached
QPixmap fs_logo(int size);

/* ---- box art ---- */

/// The game's box art (from the boxart folder) fitted to `size`, or a card
/// with its name on its system's colour. Cached: each picture is read and
/// scaled once.
QPixmap fs_box_art(const FsGame *game, const QSize &size);
/// The picture only if it's already been read (else a null pixmap): lets a
/// screen draw what's ready and read the rest over the next frames
QPixmap fs_box_art_cached(const FsGame *game, const QSize &size);
/// True when the boxart folder has a picture for the game
bool fs_has_box_art(const FsGame *game);
/// Reads the boxart folder (call once at start, and to pick up new pictures)
void fs_box_art_scan(const QString &baseDir);
/// The game's system ("GameCube", "Nintendo 64"...)
QString fs_game_system(const FsGame *game);
/// The system's colour, for cards without box art
QColor fs_system_color(const QString &system);

/* ---- what each button does in a game ---- */

struct FsControlRow
{
  QList<int> buttons; // FsPad::Button, on the player's controller
  QString action;     // "Attack"
  QString tip;        // "Up + B to recover" (may be empty)
  QString console;    // the console's button ("Z"), for the console table
};

struct FsConsoleTable
{
  QList<FsControlRow> rows;
};

struct FsControls
{
  QList<FsControlRow> rows;
  bool gameSpecific = false; // false: just the console's buttons on the player's pad
  QString title;             // "Super Smash Bros." / "GameCube buttons"
  QString source;            // where the game's list comes from (manual)
  FsConsoleTable console;    // where each console button is on the pad
};

/// A row's hint with the pad's own button names filled in
QString fs_control_tip(const FsControls &controls, const FsControlRow &row, FsPad::Kind kind);

/// The controls for `game`: its own list when Mix-Up has one (controls.json),
/// else how the console's buttons land on the player's pad. Every mapping
/// comes from the emulator cores' own source and Mix-Up's settings for them.
FsControls fs_controls_for(const FsGame *game);

/* ---- widgets ---- */

/// The row of button hints at the bottom of a screen
class FsHintBar : public QWidget
{
  Q_OBJECT

public:
  explicit FsHintBar(QWidget *parent = nullptr);

  struct Hint
  {
    int button;
    QString text;
  };
  void setHints(const QList<Hint> &hints) { m_hints = hints; update(); }
  /// Whose controller the pictures follow
  void setPlayer(int player) { m_player = player; update(); }
  void setRightText(const QString &text) { m_right = text; update(); }

  QSize sizeHint() const override { return QSize(600, 56); }

protected:
  void paintEvent(QPaintEvent *) override;

private:
  QList<Hint> m_hints;
  int m_player = 0;
  QString m_right;
};

/// A controller drawn in the current look, with the buttons a game uses lit
/// up in the player's colour. Xbox-shaped or DualSense-shaped by `kind`.
class FsControllerArt : public QWidget
{
  Q_OBJECT

public:
  explicit FsControllerArt(QWidget *parent = nullptr);

  void setKind(FsPad::Kind kind) { m_kind = kind; update(); }
  void setAccent(const QColor &c) { m_accent = c; update(); }
  void setLit(const QList<int> &buttons) { m_lit = buttons; update(); }

  QSize sizeHint() const override { return QSize(380, 230); }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int w) const override { return w * 230 / 380; }

protected:
  void paintEvent(QPaintEvent *) override;

private:
  FsPad::Kind m_kind = FsPad::Xbox;
  QColor m_accent;
  QList<int> m_lit;
  QPixmap m_scaled;
  QString m_scaledKey;
};

/// Implemented by Mix-Up's pages that a controller can drive
class FsPadTarget
{
public:
  virtual ~FsPadTarget() = default;
  /// A press from `player` (0 = P1). Return true if it was used.
  virtual bool padPressed(int player, int button) = 0;
};

#endif
