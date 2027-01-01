#ifndef FS_DRAFT_H
#define FS_DRAFT_H

#include "FsUi.h"

#include <QHash>
#include <QPixmap>
#include <QList>
#include <QSet>
#include <QTimer>
#include <QWidget>

class FsGame;
class FsHintBar;
class QLineEdit;

/**
 * Game picks: each player picks half of the pool from a wall of box art.
 *  - Take turns: P1 picks all of theirs, then P2. Taken games are off the board.
 *  - Blind: both pick at once with their own cursor; nobody sees the picks
 *    until the reveal. A game both picked goes to one of them on a coin
 *    flip, and the other picks again.
 * The first tile is Random Select: picked as often as a player likes, it adds
 * a mystery game from the console tab it was picked on. Which game it is gets
 * drawn when the match starts, and never repeats another pick.
 * "Ready to play only" hides games that still need their one-time setup.
 * Drawn by hand (only the covers on screen), so hundreds of games scroll
 * smoothly.
 */
class FsDraft : public QWidget, public FsPadTarget
{
  Q_OBJECT

public:
  FsDraft(const QList<FsGame *> &games, QWidget *parent = nullptr);

  /// Starts picking for a new match
  void begin(int target, int pool, bool blind);
  /// Starts again with the same settings (new picks after a match)
  void restart() { begin(m_target, m_pool, m_blind); }

  bool padPressed(int player, int button) override;
  int target() const { return m_target; }
  bool blind() const { return m_blind; }

signals:
  void picksDone(const QStringList &p1, const QStringList &p2);
  void back();

protected:
  void paintEvent(QPaintEvent *) override;
  void resizeEvent(QResizeEvent *) override;
  void mouseMoveEvent(QMouseEvent *) override;
  void mousePressEvent(QMouseEvent *) override;
  void wheelEvent(QWheelEvent *) override;
  void keyPressEvent(QKeyEvent *) override;
  void showEvent(QShowEvent *) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  enum Phase
  {
    Picking,
    Reveal,
    Repick,
    Complete
  };

  /// One pick: a game, or a Random Select that is drawn when the match starts
  struct Pick
  {
    Pick(FsGame *g = nullptr) : game(g) {}
    FsGame *game;     // null: Random Select
    QString system;   // Random Select: only this console's games; empty = any
    bool operator==(const Pick &o) const { return game == o.game && system == o.system; }
  };

  int perPlayer() const { return m_pool / 2; }
  bool done(int player) const { return m_picks[player].size() >= perPlayer(); }
  /// Who an input from `player` (-1 = keyboard or mouse) acts for, or -1
  int actor(int player) const;
  bool takenFor(int player, FsGame *g) const;
  void rebuildList();
  void layoutGrid();
  void pick(int player);
  void undo(int player);
  void randomSelect(int player);
  void addPick(int player, const Pick &pick);
  bool randomsFit(int player, const Pick *extra) const;
  void drawRandoms(QList<FsGame *> out[2]) const;
  void showToast(const QString &text, int ms);
  void jumpLetter(int player);
  void moveCursor(int player, int dx, int dy);
  void ensureVisible(int player);
  void afterPick();
  void reveal();
  void continueReveal();
  void setSystem(int index);
  void updateHints();
  int tileAt(const QPointF &pos) const;
  QRectF tileRect(int index) const; // in widget coordinates

  void paintTile(QPainter &p, int index, int &budget);
  void paintRandomTile(QPainter &p, const QRectF &tile, int &budget, bool &pending);
  void paintRandomChip(QPainter &p, const QRectF &r) const;
  void paintCursors(QPainter &p, int index, const QRectF &art);
  void paintSide(QPainter &p);
  void paintReveal(QPainter &p);

  QList<FsGame *> m_games;
  QList<FsGame *> m_list; // shown, after the filters; null = the Random Select tile
  QSet<FsGame *> m_ready; // nothing left to set up: what Random Select draws from
  QStringList m_systems; // tabs: "All" then each system with games

  int m_target = 5, m_pool = 6;
  bool m_blind = false;
  Phase m_phase = Picking;
  int m_turn = 0; // take turns: who's picking
  QList<Pick> m_picks[2];
  int m_cursor[2] = { 0, 0 };
  FsGame *m_cursorGame[2] = { nullptr, nullptr };
  int m_system = 0;
  bool m_readyOnly = true;
  QString m_search;

  /* Reveal */
  QList<FsGame *> m_dupes;
  QHash<FsGame *, int> m_dupeWinner; // game -> 1 or 2
  int m_repicker = -1;
  int m_repickLeft = 0;
  int m_repickBase = 0;
  QString m_toast;
  QTimer m_toastTimer;

  /* Layout */
  QRectF m_header, m_tabs[8], m_readyChip, m_grid, m_side, m_startBtn, m_continueBtn;
  int m_cols = 4;
  qreal m_tileW = 128, m_tileH = 210, m_gap = 16, m_scroll = 0;
  QLineEdit *m_searchBox = nullptr;
  FsHintBar *m_hints = nullptr;
  int m_hoverTile = -1;
  QPixmap m_randomArt;    // the Random Select cover, for the tab, size and look in m_randomKey
  QString m_randomKey;
};

#endif
