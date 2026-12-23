#ifndef FS_MATCH_SCREENS_H
#define FS_MATCH_SCREENS_H

#include "FsMatch.h"
#include "FsPage.h"
#include "FsUi.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

class FsGame;
class QPropertyAnimation;

/**
 * Ready up: shown once a game has loaded, with the game paused at character
 * select. Each player's side shows their controller with the buttons the
 * game uses lit up, and what each one does. Starts when both players press
 * A, or by itself after 5 seconds (Settings).
 */
class FsReady : public QWidget, public FsPadTarget
{
  Q_OBJECT

public:
  /// `overlay`: a see-through window of its own that shows the same
  /// controls over a running game while Select is held (showOver())
  explicit FsReady(QWidget *parent = nullptr, bool overlay = false);

  /// `pads[port]`: which controller (FsPad player) is on that port, or -1
  void setGame(FsGame *game, int gameNumber, const FsMatch &match, const int pads[2]);
  bool padPressed(int port, int button) override;

  /// Overlay only: shows over `over`, without taking the focus from the game
  void showOver(QWidget *over, FsGame *game, int gameNumber, const FsMatch &match, const int pads[2]);

signals:
  void go();

protected:
  void paintEvent(QPaintEvent *) override;
  void resizeEvent(QResizeEvent *) override;
  void keyPressEvent(QKeyEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void hideEvent(QHideEvent *) override;

private:
  void layoutArt();
  void finish();
  FsPad::Kind kindFor(int port) const;
  void paintPanel(QPainter &p, const QRectF &r, int port);

  FsGame *m_game = nullptr;
  int m_number = 1;
  FsMatch m_match;
  int m_pads[2] = { 0, 1 };
  bool m_ready[2] = { false, false };
  FsControls m_controls;
  FsControllerArt *m_art[2] = { nullptr, nullptr };
  FsHintBar *m_hints = nullptr;
  QRectF m_panel[2];
  QTimer m_tick;
  QElapsedTimer m_clock;
  bool m_auto = false;
  bool m_done = false;
  bool m_overlay = false;
};

/**
 * The score, shown over the game for a few seconds after it starts, then
 * gone so it never covers the fight. A see-through window of its own: the
 * game draws in a native window that ordinary widgets can't cover.
 */
class FsScoreBar : public QWidget
{
  Q_OBJECT

public:
  explicit FsScoreBar(QWidget *parent = nullptr);

  /// Shows over the top middle of `over` for a few seconds
  void flash(QWidget *over, const FsMatch &match, const QString &gameName, int gameNumber);
  void dismiss();

protected:
  void paintEvent(QPaintEvent *) override;

private:
  FsMatch m_match;
  QString m_game;
  int m_number = 1;
  QTimer m_hide;
  QPropertyAnimation *m_fade = nullptr;
};

/**
 * Test mode: what round detection sees, kept at the bottom of the game while
 * it is played. A see-through window of its own, like the score bar.
 */
class FsDetectBar : public QWidget
{
  Q_OBJECT

public:
  explicit FsDetectBar(QWidget *parent = nullptr);

  /// Shows along the bottom of `over`; repaints only when something changed
  void showOver(QWidget *over, const QString &state, const QString &detail, const QColor &color);

protected:
  void paintEvent(QPaintEvent *) override;

private:
  QString m_state, m_detail;
  QColor m_color;
};

/**
 * Match over: who won, the final score, match wins, and every game
 * of the match. Then rematch, new picks, change the target, or the menu.
 */
class FsWinner : public FsPage
{
  Q_OBJECT

public:
  explicit FsWinner(QWidget *parent = nullptr);

  void setMatch(const FsMatch &match);

signals:
  void rematch();
  void newPicks();
  void changeTarget();
  void backToMenu();

protected:
  qreal buildItems(QVector<Item> &items, qreal width, qreal height) override;
  void paintPage(QPainter &p) override;
  void activate(int id, int player) override;
  bool otherButton(int player, int button) override;
  qreal bottomReserve() const override { return 56; }
  void resizeEvent(QResizeEvent *e) override;

private:
  FsMatch m_match;
  FsHintBar *m_hints = nullptr;
  QRectF m_recap;
};

#endif
