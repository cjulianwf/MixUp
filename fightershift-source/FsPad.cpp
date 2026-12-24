#include "FsPad.h"
#include "FsTheme.h"

#include <QDateTime>
#include <algorithm>

#ifndef QRETRO_HAVE_SDL3
#define QRETRO_HAVE_SDL3 0
#endif

#if QRETRO_HAVE_SDL3
#include <SDL3/SDL.h>
#endif

#define FS_PAD_POLL_MS 16         // about 60 times a second, only while menus are up
#define FS_PAD_REPEAT_FIRST_MS 380 // a held direction repeats after this...
#define FS_PAD_REPEAT_MS 110       // ...then this often
#define FS_PAD_STICK 16000         // stick or trigger past this counts as pressed

FsPad *FsPad::instance()
{
  static FsPad *pad = new FsPad();
  return pad;
}

FsPad::FsPad()
{
#if QRETRO_HAVE_SDL3
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  /* Mix-Up's windows are Qt windows, not SDL ones: read the pads whatever
   * window has focus */
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  m_sdl = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
#endif
  m_timer.setInterval(FS_PAD_POLL_MS);
  m_timer.setTimerType(Qt::PreciseTimer);
  connect(&m_timer, &QTimer::timeout, this, &FsPad::poll);
  refresh();
}

void FsPad::setActive(bool active)
{
  if (active == m_active)
    return;
  m_active = active;
  if (active)
  {
    /* Buttons still held from the game don't count as new presses */
    read(false);
    m_timer.start();
  }
  else
    m_timer.stop();
}

QString FsPad::name(int player) const
{
  return player >= 0 && player < m_pads.size() ? m_pads[player].name : QString();
}

FsPad::Kind FsPad::kind(int player) const
{
  return player >= 0 && player < m_pads.size() ? m_pads[player].kind : Xbox;
}

FsPad::Kind FsPad::glyphKind(int player) const
{
  switch (fs_setting_glyphs())
  {
  case FsGlyphXbox:
    return Xbox;
  case FsGlyphPlayStation:
    return PlayStation;
  default:
    break;
  }
  const Kind k = kind(player);
  return k == Generic ? Xbox : k;
}

unsigned FsPad::deviceId(int player) const
{
  return player >= 0 && player < m_pads.size() ? m_pads[player].id : 0xFFFFFFFFu;
}

QVector<unsigned> FsPad::order() const
{
  QVector<unsigned> ids;
  for (const Pad &p : m_pads)
    ids << p.id;
  return ids;
}

void FsPad::swapPlayers()
{
  if (m_pads.size() < 2)
    return;
  std::swap(m_pads[0], m_pads[1]);
  m_swapped = !m_swapped;
  emit padsChanged();
}

void FsPad::refresh()
{
  sync();
}

bool FsPad::selectHeld()
{
#if QRETRO_HAVE_SDL3
  if (!m_sdl)
    return false;
  sync();
  for (const Pad &p : m_pads)
    if (p.handle && SDL_GetGamepadButton(static_cast<SDL_Gamepad *>(p.handle), SDL_GAMEPAD_BUTTON_BACK))
      return true;
#endif
  return false;
}

bool FsPad::anyHeld()
{
  read(false);
  for (const Pad &p : m_pads)
    for (int b = 0; b < PressableCount; b++)
      if (p.held[b])
        return true;
  return false;
}

/* Keeps m_pads in step with the controllers plugged in. New ones go after
 * the others, by the slot Windows gave them (first plugged in = P1); the
 * order of the ones already known doesn't change, so a swap sticks. */
void FsPad::sync()
{
#if QRETRO_HAVE_SDL3
  if (!m_sdl)
    return;
  SDL_PumpEvents();
  SDL_UpdateGamepads();
  SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST); // state is read directly, so nothing else empties the queue

  int n = 0;
  SDL_JoystickID *ids = SDL_GetGamepads(&n);
  if (!ids)
    return;

  bool changed = false;
  /* Gone */
  for (int i = m_pads.size() - 1; i >= 0; i--)
  {
    bool present = false;
    for (int k = 0; k < n; k++)
      present = present || ids[k] == static_cast<SDL_JoystickID>(m_pads[i].id);
    if (!present)
    {
      if (m_pads[i].handle)
        SDL_CloseGamepad(static_cast<SDL_Gamepad *>(m_pads[i].handle));
      m_pads.removeAt(i);
      changed = true;
    }
  }
  /* New */
  QVector<SDL_JoystickID> fresh;
  for (int k = 0; k < n; k++)
  {
    bool known = false;
    for (const Pad &p : m_pads)
      known = known || static_cast<SDL_JoystickID>(p.id) == ids[k];
    if (!known)
      fresh << ids[k];
  }
  SDL_free(ids);
  std::stable_sort(fresh.begin(), fresh.end(), [](SDL_JoystickID a, SDL_JoystickID b) {
    int pa = SDL_GetGamepadPlayerIndexForID(a);
    int pb = SDL_GetGamepadPlayerIndexForID(b);
    if (pa < 0)
      pa = 1000;
    if (pb < 0)
      pb = 1000;
    return pa < pb;
  });
  for (SDL_JoystickID id : fresh)
  {
    Pad p;
    p.id = static_cast<unsigned>(id);
    p.handle = SDL_OpenGamepad(id);
    const char *nm = SDL_GetGamepadNameForID(id);
    p.name = nm ? QString::fromUtf8(nm) : QStringLiteral("Controller");
    switch (SDL_GetGamepadTypeForID(id))
    {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
      p.kind = PlayStation;
      break;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
      p.kind = Nintendo;
      break;
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE:
      p.kind = Xbox;
      break;
    default:
      p.kind = Generic;
      break;
    }
    /* Whatever is held right now isn't a press */
    if (p.handle)
    {
      auto *gp = static_cast<SDL_Gamepad *>(p.handle);
      for (int b = 0; b < PressableCount; b++)
        p.held[b] = false;
      Q_UNUSED(gp);
    }
    m_pads << p;
    changed = true;
  }
  if (changed)
    emit padsChanged();
#endif
}

void FsPad::poll()
{
  read(true);
}

void FsPad::read(bool emitPresses)
{
#if QRETRO_HAVE_SDL3
  sync();
  QVector<QPair<int, int>> presses;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();

  for (int player = 0; player < m_pads.size(); player++)
  {
    Pad &p = m_pads[player];
    auto *gp = static_cast<SDL_Gamepad *>(p.handle);
    if (!gp)
      continue;

    bool state[PressableCount] = {};
    state[A] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_SOUTH);
    state[B] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_EAST);
    state[X] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_WEST);
    state[Y] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_NORTH);
    state[LB] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    state[RB] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    state[LT] = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > FS_PAD_STICK;
    state[RT] = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > FS_PAD_STICK;
    state[Start] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_START);
    state[Back] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_BACK);
    state[L3] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_LEFT_STICK);
    state[R3] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
    const int lx = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX);
    const int ly = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTY);
    state[Up] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_UP) || ly < -FS_PAD_STICK;
    state[Down] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ly > FS_PAD_STICK;
    state[Left] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || lx < -FS_PAD_STICK;
    state[Right] = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx > FS_PAD_STICK;

    for (int b = 0; b < PressableCount; b++)
    {
      const bool dir = b == Up || b == Down || b == Left || b == Right;
      if (state[b] && !p.held[b])
      {
        p.held[b] = true;
        p.repeatAt[b] = now + FS_PAD_REPEAT_FIRST_MS;
        presses << qMakePair(player, b);
      }
      else if (state[b] && dir && now >= p.repeatAt[b])
      {
        p.repeatAt[b] = now + FS_PAD_REPEAT_MS;
        presses << qMakePair(player, b);
      }
      else if (!state[b])
        p.held[b] = false;
    }
  }
  /* Signalled after reading: a press may swap the players */
  if (emitPresses)
    for (const auto &pr : presses)
      emit pressed(pr.first, pr.second);
#else
  Q_UNUSED(emitPresses);
#endif
}
