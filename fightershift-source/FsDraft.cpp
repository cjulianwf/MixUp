#include "FsDraft.h"

#include "FsGame.h"
#include "FsTheme.h"

#include <QCollator>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QWheelEvent>
#include <algorithm>

static const char *const fs_tab_systems[] = { "GameCube", "Wii", "Nintendo 64", "Dreamcast", "PlayStation",
                                              "PlayStation 2" };

static QString fs_tab_label(const QString &system)
{
  if (system == QLatin1String("Nintendo 64"))
    return "N64";
  if (system == QLatin1String("PlayStation"))
    return "PS1";
  if (system == QLatin1String("PlayStation 2"))
    return "PS2";
  return system;
}

FsDraft::FsDraft(const QList<FsGame *> &games, QWidget *parent)
  : QWidget(parent)
  , m_games(games)
{
  setMouseTracking(true);
  setFocusPolicy(Qt::StrongFocus);
  setAttribute(Qt::WA_OpaquePaintEvent);

  /* Alphabetical, numbers in order (Tekken 2 before Tekken 10) */
  QCollator collator;
  collator.setCaseSensitivity(Qt::CaseInsensitive);
  collator.setNumericMode(true);
  std::stable_sort(m_games.begin(), m_games.end(),
                   [&collator](FsGame *a, FsGame *b) { return collator.compare(a->rom().name, b->rom().name) < 0; });

  m_searchBox = new QLineEdit(this);
  m_searchBox->setPlaceholderText("Search games");
  m_searchBox->setClearButtonEnabled(true);
  connect(m_searchBox, &QLineEdit::textChanged, this, [this](const QString &s) {
    m_search = s.trimmed();
    rebuildList();
  });
  m_searchBox->installEventFilter(this);

  m_hints = new FsHintBar(this);
  m_toastTimer.setSingleShot(true);
  connect(&m_toastTimer, &QTimer::timeout, this, [this]() {
    m_toast.clear();
    update();
  });
  connect(FsThemeNotifier::instance(), &FsThemeNotifier::changed, this, [this]() {
    layoutGrid();
    update();
  });
  connect(FsPad::instance(), &FsPad::padsChanged, this, [this]() { updateHints(); update(); });
}

void FsDraft::begin(int target, int pool, bool blind)
{
  m_target = target;
  m_pool = pool;
  m_blind = blind;
  m_phase = Picking;
  m_turn = 0;
  m_picks[0].clear();
  m_picks[1].clear();
  m_cursor[0] = m_cursor[1] = 0;
  m_cursorGame[0] = m_cursorGame[1] = nullptr;
  m_dupes.clear();
  m_dupeWinner.clear();
  m_repicker = -1;
  m_repickLeft = 0;
  m_toast.clear();
  m_scroll = 0;
  m_readyOnly = fs_setting_hide_setup_needed();
  m_system = 0;
  m_searchBox->clear();

  m_systems = QStringList{ "All" };
  QSet<QString> present;
  for (FsGame *g : m_games)
    present.insert(fs_game_system(g));
  for (const char *s : fs_tab_systems)
    if (present.contains(QString::fromLatin1(s)))
      m_systems << QString::fromLatin1(s);
  m_ready.clear();
  for (FsGame *g : m_games)
    if (g->setupNeed() == FsSetupReady)
      m_ready.insert(g);
  rebuildList();
  updateHints();
}

void FsDraft::rebuildList()
{
  m_list.clear();
  const QString sys = m_system > 0 && m_system < m_systems.size() ? m_systems[m_system] : QString();
  for (FsGame *g : m_games)
  {
    if (m_readyOnly && g->needsSetup())
      continue;
    if (!sys.isEmpty() && fs_game_system(g) != sys)
      continue;
    if (!m_search.isEmpty() && !g->rom().name.contains(m_search, Qt::CaseInsensitive))
      continue;
    m_list << g;
  }
  /* Random Select comes first on every tab. Not while searching: Enter should
   * pick what was typed */
  if (!m_list.isEmpty() && m_search.isEmpty())
    m_list.prepend(nullptr);
  /* Cursors stay on the game they were on, if it's still shown */
  for (int p = 0; p < 2; p++)
  {
    const int i = m_cursorGame[p] ? m_list.indexOf(m_cursorGame[p]) : -1;
    m_cursor[p] = i >= 0 ? i : 0;
    m_cursorGame[p] = m_list.value(m_cursor[p]);
  }
  layoutGrid();
  ensureVisible(m_blind ? 0 : m_turn);
  update();
}

void FsDraft::layoutGrid()
{
  const qreal w = width(), h = height();
  const qreal m = w < 900 ? 24 : 36;
  const qreal sideW = qBound(230.0, w * 0.22, 300.0);

  m_header = QRectF(m, 18, w - 2 * m, 60);
  m_searchBox->setGeometry(int(w - m - sideW), 90, int(sideW), 38);
  /* System tabs and the ready-to-play chip */
  {
    QFont f = fs_theme().body(14, QFont::Bold);
    QFontMetricsF fm(f);
    qreal x = m;
    for (int i = 0; i < 8; i++)
      m_tabs[i] = QRectF();
    for (int i = 0; i < m_systems.size() && i < 8; i++)
    {
      const qreal tw = fm.horizontalAdvance(fs_tab_label(m_systems[i])) + 30;
      m_tabs[i] = QRectF(x, 90, tw, 38);
      x += tw + 8;
    }
    m_readyChip = QRectF(x + 10, 90, fm.horizontalAdvance("Ready to play only") + 54, 38);
  }
  m_side = QRectF(w - m - sideW, 142, sideW, h - 142 - 56 - 18);
  m_grid = QRectF(m, 142, m_side.left() - m - 24, h - 142 - 56);

  m_gap = 16;
  m_cols = qMax(2, int((m_grid.width() + m_gap) / (150 + m_gap)));
  m_tileW = (m_grid.width() - (m_cols - 1) * m_gap) / m_cols;
  if (m_tileW > 190)
  {
    m_tileW = 190;
  }
  m_tileH = qRound(m_tileW * 1.4) + 44;
  m_hints->setGeometry(0, int(h - 56), int(w), 56);

  const qreal rows = (m_list.size() + m_cols - 1) / m_cols;
  const qreal content = rows * (m_tileH + m_gap);
  m_scroll = qBound(0.0, m_scroll, qMax(0.0, content - m_grid.height() + 8));
}

QRectF FsDraft::tileRect(int i) const
{
  const int row = i / m_cols, col = i % m_cols;
  return QRectF(m_grid.left() + col * (m_tileW + m_gap), m_grid.top() + 6 + row * (m_tileH + m_gap) - m_scroll,
                m_tileW, m_tileH);
}

int FsDraft::tileAt(const QPointF &pos) const
{
  if (!m_grid.contains(pos))
    return -1;
  for (int i = 0; i < m_list.size(); i++)
    if (tileRect(i).contains(pos))
      return i;
  return -1;
}

bool FsDraft::eventFilter(QObject *watched, QEvent *event)
{
  /* In the search box: Esc, Enter, Up or Down go back to the games */
  if (watched == m_searchBox && event->type() == QEvent::KeyPress)
  {
    const int k = static_cast<QKeyEvent *>(event)->key();
    if (k == Qt::Key_Escape || k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Down || k == Qt::Key_Up)
    {
      if (k == Qt::Key_Escape)
        m_searchBox->clear();
      setFocus();
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void FsDraft::resizeEvent(QResizeEvent *)
{
  layoutGrid();
}

void FsDraft::showEvent(QShowEvent *)
{
  layoutGrid();
  setFocus();
}

int FsDraft::actor(int player) const
{
  const int pads = FsPad::instance()->count();
  if (m_phase == Reveal || m_phase == Complete)
    return player < 0 ? 0 : player;
  if (m_phase == Repick)
    return (player < 0 || pads < 2 || player == m_repicker) ? m_repicker : -1;
  if (!m_blind)
    return (player < 0 || pads < 2 || player == m_turn) ? m_turn : -1;
  /* Blind: each pad is its own player; the keyboard, mouse or a lone pad
   * picks for whoever isn't done yet */
  if (player >= 0 && pads >= 2)
    return player <= 1 ? (done(player) ? -1 : player) : -1;
  return done(0) ? (done(1) ? -1 : 1) : 0;
}

bool FsDraft::takenFor(int player, FsGame *g) const
{
  if (m_blind && m_phase == Picking)
    return m_picks[player].contains(g);
  return m_picks[0].contains(g) || m_picks[1].contains(g);
}

void FsDraft::updateHints()
{
  QList<FsHintBar::Hint> h;
  const int who = m_phase == Repick ? m_repicker : m_blind ? (done(0) ? 1 : 0) : m_turn;
  m_hints->setPlayer(qMax(0, who));
  if (m_phase == Reveal)
    h = { { FsPad::A, "Continue" } };
  else if (m_phase == Complete)
    h = { { FsPad::Start, "Start the match" }, { FsPad::B, "Undo" } };
  else
    h = { { FsPad::A, "Pick" },        { FsPad::B, "Undo" },        { FsPad::X, "Random" },
          { FsPad::Y, "Next letter" }, { FsPad::LB, "System" },     { FsPad::Back, "Ready to play only" } };
  m_hints->setHints(h);
  m_hints->setRightText(QString("First to %1  ·  %2 picks each").arg(m_target).arg(perPlayer()));
}

/* ------------------------------------------------------------- actions */

void FsDraft::afterPick()
{
  if (m_phase == Picking && !m_blind)
  {
    if (m_turn == 0 && done(0))
    {
      m_turn = 1;
      m_cursor[1] = m_cursor[0];
      m_cursorGame[1] = m_list.value(m_cursor[1]);
    }
    if (done(0) && done(1))
      m_phase = Complete;
  }
  else if (m_phase == Picking && m_blind)
  {
    if (done(0) && done(1))
      reveal();
  }
  else if (m_phase == Repick && m_repickLeft == 0)
  {
    m_repicker = -1;
    /* The other player may also have lost a coin flip */
    for (int p = 0; p < 2; p++)
      if (!done(p))
      {
        m_repicker = p;
        m_repickLeft = perPlayer() - m_picks[p].size();
        m_repickBase = m_picks[p].size();
      }
    m_phase = m_repicker >= 0 ? Repick : Complete;
  }
  updateHints();
  update();
}

void FsDraft::showToast(const QString &text, int ms)
{
  m_toast = text;
  m_toastTimer.start(ms);
  update();
}

/* Whether every Random Select picked so far (with `extra`, if given) can still
 * get a game of its own. In blind picks only the player's own picks count: the
 * answer must not give away what the other one picked. */
bool FsDraft::randomsFit(int player, const Pick *extra) const
{
  QList<Pick> picks = m_picks[player];
  if (!(m_blind && m_phase == Picking))
    picks += m_picks[1 - player];
  if (extra)
    picks << *extra;

  QHash<QString, int> free, wanted;
  int freeAll = 0, wantedAll = 0;
  for (FsGame *g : m_ready)
    if (!picks.contains(Pick(g)))
    {
      free[fs_game_system(g)]++;
      freeAll++;
    }
  for (const Pick &k : picks)
    if (!k.game)
    {
      wantedAll++;
      if (!k.system.isEmpty() && ++wanted[k.system] > free.value(k.system))
        return false;
    }
  return wantedAll <= freeAll;
}

/* The picks with every Random Select turned into a game: one that is ready to
 * play, from its console, that nobody has yet */
void FsDraft::drawRandoms(QList<FsGame *> out[2]) const
{
  QSet<FsGame *> used;
  for (int p = 0; p < 2; p++)
  {
    out[p].clear();
    for (const Pick &k : m_picks[p])
    {
      out[p] << k.game;
      used.insert(k.game);
    }
  }
  auto draw = [&](const QString &system, bool readyOnly) -> FsGame * {
    QList<FsGame *> from;
    for (FsGame *g : m_games)
      if (!used.contains(g) && (!readyOnly || m_ready.contains(g)) &&
          (system.isEmpty() || fs_game_system(g) == system))
        from << g;
    return from.isEmpty() ? nullptr : from.at(QRandomGenerator::global()->bounded(from.size()));
  };
  /* The ones tied to a console first, while it still has its games. After
   * blind picks it can run out, as neither player knew of the other's: then
   * any ready game, and failing that any game at all. */
  for (const bool tied : { true, false })
    for (int p = 0; p < 2; p++)
      for (int i = 0; i < out[p].size(); i++)
      {
        const Pick &k = m_picks[p].at(i);
        if (k.game || k.system.isEmpty() == tied)
          continue;
        FsGame *g = draw(k.system, true);
        if (!g)
          g = draw(QString(), true);
        if (!g)
          g = draw(QString(), false);
        out[p][i] = g;
        used.insert(g);
      }
  for (int p = 0; p < 2; p++)
    out[p].removeAll(nullptr);
}

void FsDraft::addPick(int who, const Pick &k)
{
  m_picks[who] << k;
  if (m_phase == Repick)
    m_repickLeft--;
  afterPick();
}

void FsDraft::pick(int who)
{
  if (who < 0 || m_list.isEmpty())
    return;
  if (m_phase == Complete)
    return;
  if (done(who) && m_phase != Repick)
    return;
  FsGame *g = m_list.value(m_cursor[who]);
  if (!g)
  {
    randomSelect(who);
    return;
  }
  if (takenFor(who, g))
  {
    showToast(m_picks[who].contains(g) ? QString("You already picked %1").arg(g->rom().name)
                                       : QString("%1 is taken").arg(g->rom().name), 1800);
    return;
  }
  /* The last games a Random Select can still become stay free for it */
  const Pick k(g);
  if (randomsFit(who, nullptr) && !randomsFit(who, &k))
  {
    showToast("The games left here are saved for Random Select", 2500);
    return;
  }
  addPick(who, k);
}

void FsDraft::undo(int who)
{
  if (m_phase == Reveal)
    return;
  if (m_phase == Picking && !m_blind && m_picks[0].isEmpty())
  {
    emit back();
    return;
  }
  if (m_phase == Picking && m_blind && m_picks[0].isEmpty() && m_picks[1].isEmpty())
  {
    emit back();
    return;
  }
  if (m_phase == Complete && !m_blind)
  {
    m_phase = Picking;
    m_turn = 1;
  }
  if (m_phase == Complete && m_blind)
    return; /* the reveal is final */

  if (m_phase == Repick)
  {
    /* Only the games picked again can be taken back */
    if (m_picks[m_repicker].size() > m_repickBase)
    {
      m_picks[m_repicker].removeLast();
      m_repickLeft++;
    }
  }
  else if (!m_blind)
  {
    if (m_turn == 1 && m_picks[1].isEmpty())
      m_turn = 0;
    if (!m_picks[m_turn].isEmpty())
      m_picks[m_turn].removeLast();
  }
  else if (who >= 0 && !m_picks[who].isEmpty())
    m_picks[who].removeLast();
  updateHints();
  update();
}

/* Adds a mystery game from the console tab that is open */
void FsDraft::randomSelect(int who)
{
  if (who < 0 || m_phase == Reveal || m_phase == Complete || (done(who) && m_phase != Repick))
    return;
  Pick k;
  if (m_system > 0)
    k.system = m_systems.value(m_system);
  if (!randomsFit(who, &k))
  {
    showToast(k.system.isEmpty() ? QString("No more games are ready for Random Select")
                                 : QString("No more %1 games are ready for Random Select").arg(fs_tab_label(k.system)),
              2500);
    return;
  }
  addPick(who, k);
}

void FsDraft::jumpLetter(int who)
{
  if (who < 0 || m_list.isEmpty())
    return;
  const auto letter = [this](int i) {
    return m_list[i] ? m_list[i]->rom().name.left(1).toUpper().at(0) : QChar();
  };
  const QChar cur = letter(m_cursor[who]);
  for (int k = 1; k <= m_list.size(); k++)
  {
    const int i = (m_cursor[who] + k) % m_list.size();
    if (m_list[i] && letter(i) != cur)
    {
      m_cursor[who] = i;
      m_cursorGame[who] = m_list[i];
      ensureVisible(who);
      update();
      return;
    }
  }
}

void FsDraft::moveCursor(int who, int dx, int dy)
{
  if (who < 0 || m_list.isEmpty())
    return;
  int i = m_cursor[who];
  if (dx)
    i = qBound(0, i + dx, m_list.size() - 1);
  if (dy)
  {
    const int j = i + dy * m_cols;
    if (j >= 0 && j < m_list.size())
      i = j;
    else if (dy > 0 && (i / m_cols) < (m_list.size() - 1) / m_cols)
      i = m_list.size() - 1;
  }
  m_cursor[who] = i;
  m_cursorGame[who] = m_list.value(i);
  ensureVisible(who);
  update();
}

void FsDraft::ensureVisible(int who)
{
  if (who < 0 || m_list.isEmpty())
    return;
  const int row = m_cursor[who] / m_cols;
  const qreal top = row * (m_tileH + m_gap);
  if (top < m_scroll)
    m_scroll = top;
  else if (top + m_tileH + 12 > m_scroll + m_grid.height())
    m_scroll = top + m_tileH + 12 - m_grid.height();
  layoutGrid();
}

void FsDraft::setSystem(int index)
{
  if (m_systems.isEmpty())
    return;
  m_system = (index + m_systems.size()) % m_systems.size();
  m_scroll = 0;
  rebuildList();
}

void FsDraft::reveal()
{
  m_dupes.clear();
  m_dupeWinner.clear();
  for (const Pick &k : m_picks[0])
    if (k.game && m_picks[1].contains(k))
      m_dupes << k.game;
  /* A coin flip for each game both picked: the loser picks again */
  for (FsGame *g : m_dupes)
  {
    const int winner = 1 + int(QRandomGenerator::global()->bounded(2));
    m_dupeWinner.insert(g, winner);
  }
  m_phase = Reveal;
  updateHints();
  update();
}

void FsDraft::continueReveal()
{
  for (FsGame *g : m_dupes)
    m_picks[m_dupeWinner.value(g) == 1 ? 1 : 0].removeAll(g);
  m_repicker = -1;
  for (int p = 1; p >= 0; p--)
    if (!done(p))
    {
      m_repicker = p;
      m_repickLeft = perPlayer() - m_picks[p].size();
      m_repickBase = m_picks[p].size();
    }
  m_phase = m_repicker >= 0 ? Repick : Complete;
  if (m_repicker >= 0)
  {
    m_toast = QString("P%1 lost the coin flip: pick %2 more").arg(m_repicker + 1).arg(m_repickLeft);
    m_toastTimer.start(3500);
  }
  updateHints();
  update();
}

bool FsDraft::padPressed(int player, int button)
{
  if (m_phase == Reveal)
  {
    if (button == FsPad::A || button == FsPad::Start)
      continueReveal();
    return true;
  }
  if (m_phase == Complete && (button == FsPad::Start || button == FsPad::A))
  {
    QStringList a, b;
    QList<FsGame *> games[2];
    drawRandoms(games);
    for (FsGame *g : games[0])
      a << g->rom().path;
    for (FsGame *g : games[1])
      b << g->rom().path;
    emit picksDone(a, b);
    return true;
  }
  const int who = actor(player);
  switch (button)
  {
  case FsPad::Up: moveCursor(who, 0, -1); break;
  case FsPad::Down: moveCursor(who, 0, 1); break;
  case FsPad::Left: moveCursor(who, -1, 0); break;
  case FsPad::Right: moveCursor(who, 1, 0); break;
  case FsPad::A: pick(who); break;
  case FsPad::B: undo(who < 0 ? player : who); break;
  case FsPad::X: randomSelect(who); break;
  case FsPad::Y: jumpLetter(who); break;
  case FsPad::LB: setSystem(m_system - 1); break;
  case FsPad::RB: setSystem(m_system + 1); break;
  case FsPad::Back:
    m_readyOnly = !m_readyOnly;
    rebuildList();
    break;
  default:
    return false;
  }
  return true;
}

/* ----------------------------------------------------------- mouse/keys */

void FsDraft::mouseMoveEvent(QMouseEvent *e)
{
  const int i = tileAt(e->position());
  const bool clickable = i >= 0 || m_readyChip.contains(e->position()) ||
                         (m_phase == Complete && m_startBtn.contains(e->position())) ||
                         (m_phase == Reveal && m_continueBtn.contains(e->position()));
  setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
  if (i != m_hoverTile)
  {
    m_hoverTile = i;
    const int who = actor(-1);
    if (i >= 0 && who >= 0 && m_phase != Reveal && m_phase != Complete)
    {
      m_cursor[who] = i;
      m_cursorGame[who] = m_list.value(i);
    }
    update();
  }
}

void FsDraft::mousePressEvent(QMouseEvent *e)
{
  const QPointF pos = e->position();
  if (e->button() == Qt::RightButton)
  {
    undo(actor(-1));
    return;
  }
  if (m_phase == Reveal)
  {
    if (m_continueBtn.contains(pos))
      continueReveal();
    return;
  }
  if (m_phase == Complete && m_startBtn.contains(pos))
  {
    padPressed(-1, FsPad::Start);
    return;
  }
  for (int i = 0; i < m_systems.size() && i < 8; i++)
    if (m_tabs[i].contains(pos))
    {
      setSystem(i);
      return;
    }
  if (m_readyChip.contains(pos))
  {
    m_readyOnly = !m_readyOnly;
    rebuildList();
    return;
  }
  const int i = tileAt(pos);
  const int who = actor(-1);
  if (i >= 0 && who >= 0)
  {
    m_cursor[who] = i;
    m_cursorGame[who] = m_list.value(i);
    pick(who);
  }
}

void FsDraft::wheelEvent(QWheelEvent *e)
{
  m_scroll -= e->angleDelta().y() * 0.8;
  layoutGrid();
  update();
}

void FsDraft::keyPressEvent(QKeyEvent *e)
{
  int b = -1;
  switch (e->key())
  {
  case Qt::Key_Up: b = FsPad::Up; break;
  case Qt::Key_Down: b = FsPad::Down; break;
  case Qt::Key_Left: b = FsPad::Left; break;
  case Qt::Key_Right: b = FsPad::Right; break;
  case Qt::Key_Return:
  case Qt::Key_Enter: b = FsPad::A; break;
  case Qt::Key_Escape:
  case Qt::Key_Backspace: b = FsPad::B; break;
  case Qt::Key_PageUp: b = FsPad::LB; break;
  case Qt::Key_PageDown: b = FsPad::RB; break;
  default: break;
  }
  if (b >= 0)
  {
    padPressed(-1, b);
    return;
  }
  /* Typing goes into the search box */
  if (!e->text().isEmpty() && e->text().at(0).isPrint())
  {
    m_searchBox->setFocus();
    m_searchBox->insert(e->text());
    return;
  }
  QWidget::keyPressEvent(e);
}

/* -------------------------------------------------------------- painting */

/* The Random Select cover: a tilted wall of the covers it draws from, split in
 * the players' colours, with a big question mark. Kept as one picture. */
void FsDraft::paintRandomTile(QPainter &p, const QRectF &tile, int &budget, bool &pending)
{
  const FsTheme &t = fs_theme();
  const QSize size(int(tile.width()), int(qRound(tile.width() * 1.4)));
  const QString key = QString("%1|%2x%3|%4|%5").arg(t.id).arg(size.width()).arg(size.height())
                        .arg(m_systems.value(m_system)).arg(devicePixelRatioF());
  if (key != m_randomKey)
  {
    bool complete = true;
    QPixmap pm(size * devicePixelRatioF());
    pm.setDevicePixelRatio(devicePixelRatioF());
    pm.fill(Qt::transparent);
    const QRectF art(QPointF(0, 0), QSizeF(size));
    const qreal w = art.width(), h = art.height();
    QPainter a(&pm);
    a.setRenderHint(QPainter::Antialiasing);
    a.setRenderHint(QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    const qreal rad = t.radius ? 10 : 0;
    clip.addRoundedRect(art, rad, rad);
    a.setClipPath(clip);
    a.fillRect(art, t.panel2);

    QList<FsGame *> covers;
    const QString system = m_system > 0 ? m_systems.value(m_system) : QString();
    for (FsGame *g : m_games)
      if (system.isEmpty() || fs_game_system(g) == system)
        covers << g;
    a.save();
    a.translate(art.center());
    a.rotate(-12);
    const qreal gap = 5;
    const QSize cover(int(w / 2.55), int(w / 2.55 * 1.4));
    int k = 0;
    for (int y = -2; y <= 2; y++)
      for (int x = -2; x <= 2; x++, k++)
      {
        /* Spread over the whole list, not just the first few letters */
        FsGame *g = covers.value(int(qint64(k * 7 % 25) * covers.size() / 25));
        if (!g)
          continue;
        QPixmap c = fs_box_art_cached(g, cover);
        if (c.isNull() && budget > 0)
        {
          budget--;
          c = fs_box_art(g, cover);
        }
        if (c.isNull())
        {
          complete = false;
          continue;
        }
        a.drawPixmap(QPointF(x * (cover.width() + gap) - cover.width() / 2.0,
                             y * (cover.height() + gap) - cover.height() / 2.0 + (x & 1 ? cover.height() * 0.35 : 0)), c);
      }
    a.restore();

    const QPointF left(0, h * 0.66), right(w, h * 0.34);
    QColor c1 = t.p1, c2 = t.p2;
    c1.setAlpha(145);
    c2.setAlpha(145);
    QPainterPath top, bottom;
    top.addPolygon(QPolygonF{ art.topLeft(), art.topRight(), right, left });
    bottom.addPolygon(QPolygonF{ art.bottomLeft(), art.bottomRight(), right, left });
    a.fillPath(top, c1);
    a.fillPath(bottom, c2);
    QRadialGradient shade(art.center(), h * 0.62);
    shade.setColorAt(0, QColor(6, 7, 10, 130));
    shade.setColorAt(0.55, QColor(6, 7, 10, 50));
    shade.setColorAt(1, QColor(6, 7, 10, 20));
    a.fillRect(art, shade);
    a.setPen(QPen(QColor(255, 255, 255, 230), 3));
    a.drawLine(left, right);

    QPainterPath mark;
    mark.addText(0, 0, t.display(h * (t.radius ? 0.56 : 0.45)), "?");
    mark.translate(art.center() - mark.boundingRect().center());
    a.strokePath(mark, QPen(QColor(8, 9, 13), 14, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    a.fillPath(mark, Qt::white);
    fs_draw_display(a, QRectF(0, h - w * 0.21, w, w * 0.21), Qt::AlignCenter, "Random", w * (t.radius ? 0.16 : 0.125),
                    Qt::white);
    a.end();
    m_randomArt = pm;
    if (complete)
      m_randomKey = key;
    else
      pending = true; /* a few more covers on the next frame */
  }
  p.drawPixmap(tile.topLeft(), m_randomArt);
  p.setFont(t.body(13, QFont::DemiBold));
  p.setPen(t.text);
  p.drawText(QRectF(tile.left(), tile.top() + size.height() + 6, tile.width(), 20), Qt::AlignHCenter | Qt::AlignTop,
             "Random Select");
}

/* The same cover, tiny, for a picked Random Select */
void FsDraft::paintRandomChip(QPainter &p, const QRectF &r) const
{
  const FsTheme &t = fs_theme();
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  QPainterPath clip;
  clip.addRoundedRect(r, t.radius ? 5 : 0, t.radius ? 5 : 0);
  p.setClipPath(clip, Qt::IntersectClip);
  p.fillRect(r, t.p1);
  const QPointF left(r.left(), r.top() + r.height() * 0.66), right(r.right(), r.top() + r.height() * 0.34);
  QPainterPath bottom;
  bottom.addPolygon(QPolygonF{ r.bottomLeft(), r.bottomRight(), right, left });
  p.fillPath(bottom, t.p2);
  QPainterPath mark;
  mark.addText(0, 0, t.display(r.height() * 0.74), "?");
  mark.translate(r.center() - mark.boundingRect().center());
  p.strokePath(mark, QPen(QColor(8, 9, 13), 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  p.fillPath(mark, Qt::white);
  p.restore();
}

void FsDraft::paintTile(QPainter &p, int i, int &budget)
{
  const FsTheme &t = fs_theme();
  FsGame *g = m_list[i];
  const QRectF r = tileRect(i);
  const QRectF art(r.left(), r.top(), r.width(), qRound(r.width() * 1.4));
  const QSize artSize(int(art.width()), int(art.height()));

  /* Covers on screen are read a few per frame, so scrolling never stalls */
  QPixmap pm = fs_box_art_cached(g, artSize);
  if (pm.isNull() && budget > 0)
  {
    budget--;
    pm = fs_box_art(g, artSize);
  }
  p.save();
  QPainterPath clip;
  const qreal rad = t.radius ? 10 : 0;
  clip.addRoundedRect(art, rad, rad);
  /* Within the grid's own clip, not instead of it: a cover scrolled partly out
   * of the grid must not paint over the heading and the console tabs */
  p.setClipPath(clip, Qt::IntersectClip);
  if (pm.isNull())
    p.fillRect(art, t.panel2);
  else
    p.drawPixmap(art.topLeft(), pm);

  /* Taken (or picked) games: darkened with whose they are */
  const bool showPicks = !(m_blind && m_phase == Picking);
  int owner = 0;
  if (showPicks)
    owner = m_picks[0].contains(g) ? 1 : m_picks[1].contains(g) ? 2 : 0;
  if (owner)
    p.fillRect(art, QColor(8, 9, 12, 175));
  p.restore();

  if (owner)
  {
    const QColor c = owner == 1 ? t.p1 : t.p2;
    const QRectF tag(art.center().x() - 42, art.center().y() - 18, 84, 36);
    fs_draw_panel(p, tag, c, c);
    p.setFont(t.body(14, QFont::ExtraBold));
    p.setPen(t.onAccent);
    p.drawText(tag, Qt::AlignCenter, QString("P%1").arg(owner));
  }
  if (g->needsSetup())
  {
    const QRectF badge(art.left() + 6, art.top() + 6, 64, 22);
    fs_draw_panel(p, badge, QColor(10, 10, 14, 220), t.warn);
    p.setFont(t.body(10.5, QFont::Bold));
    p.setPen(t.warn);
    p.drawText(badge, Qt::AlignCenter, "SETUP");
  }

  /* Name */
  p.setFont(t.body(13, QFont::DemiBold));
  p.setPen(owner ? t.muted : t.text);
  /* Up to two lines, the second cut short with "..." */
  {
    const QFontMetricsF fm(p.font());
    const qreal maxW = r.width() - 4;
    const QStringList words = g->rom().name.split(' ', Qt::SkipEmptyParts);
    QString line1;
    int k = 0;
    for (; k < words.size(); k++)
    {
      const QString tryLine = line1.isEmpty() ? words[k] : line1 + ' ' + words[k];
      if (fm.horizontalAdvance(tryLine) > maxW && !line1.isEmpty())
        break;
      line1 = tryLine;
    }
    const QString rest = words.mid(k).join(' ');
    const qreal lh = fm.lineSpacing();
    p.drawText(QRectF(r.left() + 2, art.bottom() + 6, maxW, lh), Qt::AlignHCenter | Qt::AlignTop,
               fm.elidedText(line1, Qt::ElideRight, maxW));
    if (!rest.isEmpty())
      p.drawText(QRectF(r.left() + 2, art.bottom() + 6 + lh, maxW, lh), Qt::AlignHCenter | Qt::AlignTop,
                 fm.elidedText(rest, Qt::ElideRight, maxW));
  }

  paintCursors(p, i, art);
}

void FsDraft::paintCursors(QPainter &p, int i, const QRectF &art)
{
  const FsTheme &t = fs_theme();
  const qreal rad = t.radius ? 10 : 0;
  auto ring = [&](int player, qreal inset) {
    const QColor c = player == 0 ? t.p1 : t.p2;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(Qt::NoBrush);
    if (t.glow)
    {
      QColor gl = c;
      gl.setAlpha(70);
      p.setPen(QPen(gl, 9));
      p.drawRect(art.adjusted(-inset, -inset, inset, inset));
    }
    p.setPen(QPen(c, 3.5));
    if (t.radius)
      p.drawRoundedRect(art.adjusted(-inset, -inset, inset, inset), rad + inset, rad + inset);
    else
      p.drawRect(art.adjusted(-inset, -inset, inset, inset));
    /* Whose cursor it is */
    const QRectF tag(art.right() - 34 + inset, art.bottom() - 24 + inset, 34, 24);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRect(tag);
    p.setFont(t.body(12, QFont::ExtraBold));
    p.setPen(t.onAccent);
    p.drawText(tag, Qt::AlignCenter, QString("P%1").arg(player + 1));
    p.restore();
  };
  const bool picking = m_phase == Picking || m_phase == Repick;
  if (picking)
  {
    if (m_phase == Repick)
    {
      if (m_cursor[m_repicker] == i)
        ring(m_repicker, 4);
    }
    else if (!m_blind)
    {
      if (m_cursor[m_turn] == i)
        ring(m_turn, 4);
    }
    else
    {
      const bool a = !done(0) && m_cursor[0] == i, b = !done(1) && m_cursor[1] == i;
      if (a)
        ring(0, 4);
      if (b)
        ring(1, a ? 9 : 4);
    }
  }
}

void FsDraft::paintSide(QPainter &p)
{
  const FsTheme &t = fs_theme();
  const QRectF r = m_side;
  fs_draw_panel(p, r, t.panel, t.line);
  const qreal pad = 16;
  qreal y = r.top() + pad;
  const int n = perPlayer();
  const qreal slotH = qBound(30.0, (r.height() - 150 - (m_phase == Complete ? 70 : 0)) / (2 * n + 2) - 6, 48.0);
  const bool hidden = m_blind && m_phase == Picking;

  for (int pl = 0; pl < 2; pl++)
  {
    const QColor c = pl == 0 ? t.p1 : t.p2;
    fs_draw_display(p, QRectF(r.left() + pad, y, 80, 30), Qt::AlignLeft | Qt::AlignVCenter, QString("P%1").arg(pl + 1),
                    26, c);
    p.setFont(t.body(13, QFont::DemiBold));
    p.setPen(t.muted);
    QString status = QString("%1 / %2").arg(m_picks[pl].size()).arg(n);
    if (done(pl) && m_phase != Repick)
      status = hidden ? "Locked in" : "Done";
    p.drawText(QRectF(r.left() + pad, y, r.width() - 2 * pad, 30), Qt::AlignRight | Qt::AlignVCenter, status);
    y += 36;
    for (int k = 0; k < n; k++)
    {
      const QRectF s(r.left() + pad, y, r.width() - 2 * pad, slotH);
      const bool picked = k < m_picks[pl].size();
      const Pick pick = m_picks[pl].value(k);
      FsGame *g = pick.game;
      if (picked && !g && !hidden)
      {
        fs_draw_panel(p, s, t.panel2, c, 1);
        const QRectF chip(s.left() + 4, s.top() + 3, int(slotH * 0.72), int(slotH - 6));
        paintRandomChip(p, chip);
        const QRectF tr = s.adjusted(chip.width() + 12, 0, -10, 0);
        const QString name = pick.system.isEmpty() ? QString("Random")
                                                   : QString("Random %1").arg(fs_tab_label(pick.system));
        p.setFont(t.body(13, QFont::DemiBold));
        p.setPen(t.text);
        p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, name);
        const qreal nameW = QFontMetricsF(p.font()).horizontalAdvance(name);
        p.setFont(t.body(12));
        p.setPen(t.muted);
        if (nameW + 10 + QFontMetricsF(p.font()).horizontalAdvance("Mystery game") <= tr.width())
          p.drawText(tr, Qt::AlignVCenter | Qt::AlignRight, "Mystery game");
      }
      else if (g && !hidden)
      {
        fs_draw_panel(p, s, t.panel2, c, 1);
        const QSize thumb(int(slotH * 0.72), int(slotH - 6));
        QPixmap pm = fs_box_art(g, thumb);
        p.drawPixmap(QPointF(s.left() + 4, s.top() + 3), pm);
        p.setFont(t.body(13, QFont::DemiBold));
        p.setPen(t.text);
        const QRectF tr = s.adjusted(thumb.width() + 12, 0, -8, 0);
        p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetrics(p.font()).elidedText(g->rom().name, Qt::ElideRight, int(tr.width())));
      }
      else if (picked)
      {
        fs_draw_panel(p, s, t.panel2, c, 1);
        p.setFont(t.body(13, QFont::Bold));
        p.setPen(c);
        p.drawText(s, Qt::AlignCenter, "LOCKED IN");
      }
      else
      {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(t.line, 1.2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        if (t.radius)
          p.drawRoundedRect(s.adjusted(1, 1, -1, -1), 8, 8);
        else
          p.drawRect(s.adjusted(1, 1, -1, -1));
        p.restore();
        p.setFont(t.body(12.5));
        p.setPen(t.muted);
        p.drawText(s, Qt::AlignCenter, QString("Pick %1").arg(k + 1));
      }
      y += slotH + 6;
    }
    y += 12;
  }

  if (m_phase == Complete)
  {
    m_startBtn = QRectF(r.left() + pad, r.bottom() - pad - 58, r.width() - 2 * pad, 58);
    fs_draw_panel(p, m_startBtn, t.p1, t.p1);
    const qreal gh = 24;
    const FsPad::Kind kind = FsPad::instance()->glyphKind(0);
    const QString label = t.displayText("Start match");
    QFont f = t.display(24);
    const qreal tw = QFontMetricsF(f).horizontalAdvance(label);
    const qreal gw = fs_glyph_width(FsPad::Start, kind, gh);
    const qreal x0 = m_startBtn.center().x() - (tw + gw + 10) / 2;
    fs_draw_glyph(p, QRectF(x0, m_startBtn.center().y() - gh / 2, gw, gh), FsPad::Start, kind);
    p.setFont(f);
    p.setPen(t.onAccent);
    p.drawText(QRectF(x0 + gw + 10, m_startBtn.top(), tw + 4, m_startBtn.height()), Qt::AlignVCenter, label);
  }
  else
    m_startBtn = QRectF();
}

void FsDraft::paintReveal(QPainter &p)
{
  const FsTheme &t = fs_theme();
  p.fillRect(rect(), QColor(4, 5, 8, 200));
  const qreal w = qMin(860.0, width() - 60.0);
  const int n = perPlayer();
  const qreal rowH = 44;
  const qreal h = 150 + n * (rowH + 8) + (m_dupes.isEmpty() ? 40 : 30 + m_dupes.size() * 26) + 80;
  const QRectF card((width() - w) / 2, qMax(20.0, (height() - 56 - h) / 2), w, h);
  fs_draw_panel(p, card, t.panel, t.line, 1.5);
  fs_draw_display(p, QRectF(card.left(), card.top() + 18, card.width(), 50), Qt::AlignCenter, "The reveal", 44, t.text);

  const qreal colW = (card.width() - 3 * 24) / 2;
  for (int pl = 0; pl < 2; pl++)
  {
    const QColor c = pl == 0 ? t.p1 : t.p2;
    const qreal x = card.left() + 24 + pl * (colW + 24);
    qreal y = card.top() + 84;
    fs_draw_display(p, QRectF(x, y, colW, 34), Qt::AlignLeft | Qt::AlignVCenter, QString("P%1 picked").arg(pl + 1), 26, c);
    y += 44;
    for (const Pick &k : m_picks[pl])
    {
      FsGame *g = k.game;
      const bool dupe = g && m_dupes.contains(g);
      const QRectF s(x, y, colW, rowH);
      fs_draw_panel(p, s, t.panel2, dupe ? t.gold : t.line, dupe ? 2 : 1);
      const QSize thumb(30, 40);
      if (g)
        p.drawPixmap(QPointF(s.left() + 4, s.top() + 2), fs_box_art(g, thumb));
      else
        paintRandomChip(p, QRectF(QPointF(s.left() + 4, s.top() + 2), QSizeF(thumb)));
      p.setFont(t.body(14, QFont::DemiBold));
      p.setPen(t.text);
      const QRectF tr = s.adjusted(44, 0, -8, 0);
      const QString name = g ? g->rom().name
                             : k.system.isEmpty() ? QString("Random")
                                                  : QString("Random %1").arg(fs_tab_label(k.system));
      p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft,
                 QFontMetrics(p.font()).elidedText(name, Qt::ElideRight, int(tr.width())));
      y += rowH + 8;
    }
  }
  qreal y = card.top() + 128 + n * (rowH + 8) + 8;
  p.setFont(t.body(15, QFont::DemiBold));
  if (m_dupes.isEmpty())
  {
    p.setPen(t.good);
    p.drawText(QRectF(card.left(), y, card.width(), 30), Qt::AlignCenter, "No game was picked twice. Ready to go.");
    y += 40;
  }
  else
  {
    p.setPen(t.gold);
    p.drawText(QRectF(card.left(), y, card.width(), 26), Qt::AlignCenter, "Both picked the same game, so a coin flip decides:");
    y += 30;
    p.setPen(t.text);
    for (FsGame *g : m_dupes)
    {
      const int win = m_dupeWinner.value(g);
      const QString tail = QString(" goes to P%1. P%2 picks another game.").arg(win).arg(win == 1 ? 2 : 1);
      const QFontMetricsF fm(p.font());
      const QString name = fm.elidedText(g->rom().name, Qt::ElideRight, card.width() - 48 - fm.horizontalAdvance(tail));
      p.drawText(QRectF(card.left(), y, card.width(), 24), Qt::AlignCenter, name + tail);
      y += 26;
    }
  }
  m_continueBtn = QRectF(card.center().x() - 140, card.bottom() - 74, 280, 54);
  fs_draw_panel(p, m_continueBtn, t.p1, t.p1);
  const FsPad::Kind kind = FsPad::instance()->glyphKind(0);
  const QString label = t.displayText("Continue");
  QFont f = t.display(24);
  const qreal tw = QFontMetricsF(f).horizontalAdvance(label);
  const qreal x0 = m_continueBtn.center().x() - (tw + 34) / 2;
  fs_draw_glyph(p, QRectF(x0, m_continueBtn.center().y() - 12, 24, 24), FsPad::A, kind);
  p.setFont(f);
  p.setPen(t.onAccent);
  p.drawText(QRectF(x0 + 34, m_continueBtn.top(), tw + 4, m_continueBtn.height()), Qt::AlignVCenter, label);
}

void FsDraft::paintEvent(QPaintEvent *)
{
  const FsTheme &t = fs_theme();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  p.fillRect(rect(), t.bg);
  if (t.glow)
  {
    p.setPen(QColor(255, 255, 255, 7));
    for (int y = 0; y < height(); y += 4)
      p.drawLine(0, y, width(), y);
  }

  /* Header: title, and whose pick it is */
  fs_draw_display(p, m_header, Qt::AlignLeft | Qt::AlignVCenter, "Pick your games", 46, t.text);
  {
    QString who;
    QColor c = t.text;
    if (m_phase == Picking && !m_blind)
    {
      who = QString("P%1 picking  ·  %2 of %3").arg(m_turn + 1).arg(m_picks[m_turn].size() + 1).arg(perPlayer());
      c = m_turn == 0 ? t.p1 : t.p2;
    }
    else if (m_phase == Picking)
      who = QString("Blind picks  ·  P1 %1/%3   P2 %2/%3").arg(m_picks[0].size()).arg(m_picks[1].size()).arg(perPlayer());
    else if (m_phase == Repick)
    {
      who = QString("P%1 picks again  ·  %2 left").arg(m_repicker + 1).arg(m_repickLeft);
      c = m_repicker == 0 ? t.p1 : t.p2;
    }
    else if (m_phase == Complete)
      who = "Picks are in";
    fs_draw_display(p, m_header, Qt::AlignRight | Qt::AlignVCenter, who, 28, c);
  }

  /* System tabs */
  for (int i = 0; i < m_systems.size() && i < 8; i++)
  {
    const bool sel = i == m_system;
    fs_draw_panel(p, m_tabs[i], sel ? t.text : t.panel, sel ? t.text : t.line);
    p.setFont(t.body(14, QFont::Bold));
    p.setPen(sel ? t.bg : t.text);
    p.drawText(m_tabs[i], Qt::AlignCenter, fs_tab_label(m_systems[i]));
  }
  {
    /* Ready-to-play switch */
    fs_draw_panel(p, m_readyChip, m_readyOnly ? t.panel2 : t.panel, m_readyOnly ? t.good : t.line);
    const QRectF box(m_readyChip.left() + 12, m_readyChip.center().y() - 9, 18, 18);
    p.save();
    p.setPen(QPen(m_readyOnly ? t.good : t.muted, 1.6));
    p.setBrush(m_readyOnly ? t.good : Qt::NoBrush);
    p.drawRoundedRect(box, t.radius ? 4 : 0, t.radius ? 4 : 0);
    if (m_readyOnly)
    {
      p.setPen(QPen(t.bg, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.drawPolyline(QPolygonF{ box.topLeft() + QPointF(4, 9.5), box.topLeft() + QPointF(7.5, 13),
                                box.topLeft() + QPointF(14, 5.5) });
    }
    p.restore();
    p.setFont(t.body(14, QFont::DemiBold));
    p.setPen(t.text);
    p.drawText(m_readyChip.adjusted(40, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, "Ready to play only");
  }

  /* Grid: only the rows on screen */
  p.save();
  p.setClipRect(m_grid.adjusted(-8, -2, 8, 0));
  int budget = 6;
  bool pending = false;
  if (m_list.isEmpty())
  {
    p.setFont(t.body(16));
    p.setPen(t.muted);
    p.drawText(m_grid.adjusted(0, 40, 0, 0), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
               m_readyOnly ? "No games here are ready to play yet.\nTurn off \"Ready to play only\" to see games that "
                             "need their one-time setup."
                           : "No games match.");
  }
  else
  {
    const int firstRow = qMax(0, int((m_scroll - 6) / (m_tileH + m_gap)));
    const int lastRow = int((m_scroll + m_grid.height()) / (m_tileH + m_gap)) + 1;
    for (int i = firstRow * m_cols; i < qMin<int>(m_list.size(), (lastRow + 1) * m_cols); i++)
    {
      if (!m_list[i])
      {
        const QRectF tile = tileRect(i);
        paintRandomTile(p, tile, budget, pending);
        paintCursors(p, i, QRectF(tile.left(), tile.top(), tile.width(), qRound(tile.width() * 1.4)));
        continue;
      }
      paintTile(p, i, budget);
      if (budget == 0 && fs_box_art_cached(m_list[i], QSize(int(m_tileW), int(qRound(m_tileW * 1.4)))).isNull())
        pending = true;
    }
  }
  p.restore();
  if (pending)
    QTimer::singleShot(0, this, qOverload<>(&QWidget::update));

  paintSide(p);

  if (!m_toast.isEmpty())
  {
    p.setFont(t.body(15, QFont::DemiBold));
    const qreal tw = QFontMetricsF(p.font()).horizontalAdvance(m_toast) + 48;
    const QRectF r(m_grid.center().x() - tw / 2, height() - 56 - 70, tw, 48);
    fs_draw_panel(p, r, t.panel2, t.line, 1);
    p.setPen(t.text);
    p.drawText(r, Qt::AlignCenter, m_toast);
  }
  if (m_phase == Reveal)
    paintReveal(p);
  /* The search box is a widget of its own: out of the way of the reveal */
  m_searchBox->setVisible(m_phase != Reveal);
}
