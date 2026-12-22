#ifndef FS_PAD_H
#define FS_PAD_H

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

/**
 * Controllers for Mix-Up's own screens (New match, game picks, ready up,
 * match over). Reads the pads through SDL3, the same library the games use,
 * but only while one of these screens is up: during play the game reads the
 * pads and this stays off, so menus never cost the game any time.
 *
 * Players are numbered by the order the controllers were plugged in (SDL's
 * player slot), the same order the games use, so P1's controller is P1 in
 * menus and in every game. swapPlayers() swaps them everywhere.
 *
 * Buttons are named by position, Xbox style: A = bottom, B = right,
 * X = left, Y = top. A PlayStation pad's Cross is A, Circle is B, etc.
 */
class FsPad : public QObject
{
  Q_OBJECT

public:
  enum Button
  {
    A = 0, B, X, Y, LB, RB, LT, RT, Up, Down, Left, Right, Start, Back, L3, R3,
    PressableCount,
    /* Not pressed in menus: used by the button guides */
    LStick = PressableCount, RStick, DPad, ButtonCount
  };

  enum Kind
  {
    Xbox = 0,
    PlayStation,
    Nintendo,
    Generic
  };

  static FsPad *instance();

  /// Reads the pads while on (Mix-Up's menus are up). Off during play.
  void setActive(bool active);
  bool active() const { return m_active; }

  /// Connected controllers, in player order
  int count() const { return m_pads.size(); }
  QString name(int player) const;
  Kind kind(int player) const;
  /// The kind whose button pictures to show for `player`, after the
  /// Settings choice ("each player's pad", Xbox or PlayStation)
  Kind glyphKind(int player) const;
  unsigned deviceId(int player) const;
  /// SDL instance ids in player order (what the games are given)
  QVector<unsigned> order() const;
  void swapPlayers();

  /// Reads the controllers once now (also when not active)
  void refresh();
  /// True while any button on any controller is held down
  bool anyHeld();
  /// True while Select (View, Create, -) is down on any controller. Reads the
  /// controllers now, so it works during play.
  bool selectHeld();
  /// True while `button` is down on `player`'s controller, as last read
  bool isHeld(int player, int button) const
  {
    return player >= 0 && player < m_pads.size() && button >= 0 && button < PressableCount
      && m_pads[player].held[button];
  }

signals:
  void pressed(int player, int button);
  void padsChanged();

private:
  FsPad();
  void poll();
  void read(bool emitPresses);
  void sync();

  struct Pad
  {
    unsigned id = 0;
    void *handle = nullptr; // SDL_Gamepad*
    QString name;
    Kind kind = Generic;
    bool held[PressableCount] = {};
    qint64 repeatAt[PressableCount] = {};
  };

  QVector<Pad> m_pads;
  QTimer m_timer;
  bool m_active = false;
  bool m_sdl = false;
  bool m_swapped = false;
};

#endif
