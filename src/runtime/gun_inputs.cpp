/* GunInputs (gun_inputs.h) */
#include "gun_inputs.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "model2_board.h"
#include "player_slots.h"
#include "i960_rt.h"
#include "game_state.h"
#include "model2_video.h"
#include "bindings.h"

static void set(uint8_t &port, uint8_t bit, bool pressed) { if (pressed) port &= ~bit; else port |= bit; }

int GunInputs::pad_index(SDL_JoystickID id) const
{
  for (int i = 0; i < 2; i++) if (pads[i] && SDL_GetGamepadID(pads[i]) == id) return i;
  return -1;
}

int GunInputs::pad_event(const SDL_Event &e)
{
  if (e.type == SDL_EVENT_GAMEPAD_ADDED && pad_index(e.gdevice.which) < 0)
    for (int i = 0; i < 2; i++) if (!pads[i]) { pads[i] = SDL_OpenGamepad(e.gdevice.which); return i; }
  if (e.type == SDL_EVENT_GAMEPAD_REMOVED)
    if (const int i = pad_index(e.gdevice.which); i >= 0) { SDL_CloseGamepad(pads[i]); pads[i] = nullptr; return i; }
  return -1;
}

std::wstring GunInputs::gamepad_names() const
{
  std::wstring names;
  for (SDL_Gamepad *pad : pads)
    if (const char *name = pad ? SDL_GetGamepadName(pad) : nullptr)
    {
      if (!names.empty()) names += L", ";
      for (const char *c = name; *c; c++) names += wchar_t((unsigned char)*c < 128 ? *c : '?');
    }
  return names;
}

void GunInputs::open_test_pads()
{
  for (int i = 0; i < 2 && !pad_script.empty(); i++)
  {
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD; d.naxes = SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = i ? "Test pad 2" : "Test pad 1";
    if (const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d)) virtual_pads[i] = SDL_OpenJoystick(id);
  }
}

void GunInputs::press_test_pads(uint64_t frame)
{
  bool start[2] = {}, south[2] = {}, east[2] = {}, right[2] = {};
  for (const PadPress &p : pad_script)
    if (p.pad >= 0 && p.pad < 2 && frame >= p.frame && frame < p.frame + p.count)
      (p.what == "start" ? start : p.what == "south" ? south : p.what == "east" ? east : right)[p.pad] = true;
  for (int i = 0; i < 2; i++)
    if (SDL_Joystick *j = virtual_pads[i])
    {
      SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_START, start[i]);
      SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, south[i]);
      SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_EAST, east[i]);
      SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, right[i] ? 32767 : 0);
    }
}

void GunInputs::still(Model2Board &b)
{
  if (mice.on) { mice.join_allowed = false; mice.update(false); }
  set(b.in0, Model2Board::COIN1, false); set(b.in0, Model2Board::COIN2, false);
  set(b.in0, Model2Board::START1, false); set(b.in0, Model2Board::START2, false);
  set(b.in0, Model2Board::TEST, false); set(b.in0, Model2Board::SERVICE, false);
  set(b.in1, Model2Board::TRIGGER1, false); set(b.in1, Model2Board::TRIGGER2, false);
  input_tick = 0;
}

bool GunInputs::read(Model2Board &b, PlayerSlots &slots, const Area &a, SDL_Window *window, bool menu,
                     const bool coin[2], const bool start[2])
{
  bool pointer_changes = false;
  pointer_player = slots.mouse_player();         /* (the players' rows read a gun's button by it) */
  const bool *k = SDL_GetKeyboardState(nullptr);
  /* 5 / 1 and 6 / 2, and the keys OPTIONS > GUNS adds to them (bindings.h) */
  set(b.in0, Model2Board::COIN1, bind_held(P1_COIN, k) || coin[0]);
  set(b.in0, Model2Board::COIN2, bind_held(P2_COIN, k) || coin[1]);
  set(b.in0, Model2Board::START1, bind_held(P1_START, k) || start[0]);
  set(b.in0, Model2Board::START2, bind_held(P2_START, k) || start[1]);
  set(b.in0, Model2Board::TEST, k[SDL_SCANCODE_F2]);
  set(b.in0, Model2Board::SERVICE, k[SDL_SCANCODE_9]);
  float mx, my;
  SDL_MouseButtonFlags buttons = SDL_GetMouseState(&mx, &my);
  /* with the window in front, the pointer and its buttons wherever they are, as Lost World reads
   * them: a light gun's shot beside a window (the pointer outside it) reloads too */
  if (SDL_GetKeyboardFocus() == window)
  {
    int wx = 0, wy = 0;
    float gx, gy;
    buttons = SDL_GetGlobalMouseState(&gx, &gy);
    if (SDL_GetWindowPosition(window, &wx, &wy)) { mx = gx - float(wx); my = gy - float(wy); }
  }
  const int ww = a.ww, wh = a.wh, lw = a.lw, lh = a.lh;
  const SDL_Rect &r = a.r;
  const float side = a.side;
  const uint64_t tick = SDL_GetPerformanceCounter();
  const float dt = input_tick ? std::min(float(tick - input_tick) / float(SDL_GetPerformanceFrequency()), 0.1f) : 0.f;
  input_tick = tick;
  bool trigger[2] = {false, false}, reload[2] = {false, false};
  /* the right and middle buttons reload unless a player's COIN, START... has them (issue #77):
   * with the raw mice (SECOND MOUSE), on that gun only (raw_mice.cpp); without them on the one
   * pointer, which has every mouse's buttons */
  const bool middle_reloads = !bind_takes_mouse_button(SDL_BUTTON_MIDDLE, pointer_player),
             right_reloads = !bind_takes_mouse_button(SDL_BUTTON_RIGHT, pointer_player);
  /* the players' keys (OPTIONS > GUNS, bindings.h): they add to the guns, mice and gamepads */
  bool key_shoot[2], key_reload[2];
  float key_x[2], key_y[2];
  for (int p = 0; p < 2; p++)
  {
    key_shoot[p] = bind_held(bind_act(p, P1_SHOOT), k);
    key_reload[p] = bind_held(bind_act(p, P1_RELOAD), k);
    key_x[p] = float(bind_held(bind_act(p, P1_RIGHT), k)) - float(bind_held(bind_act(p, P1_LEFT), k));
    key_y[p] = float(bind_held(bind_act(p, P1_DOWN), k)) - float(bind_held(bind_act(p, P1_UP), k));
  }
  bool pointing[2] = {false, false};                /* aimed by a mouse or a light gun, not by a gamepad or keys */
  /* SECOND MOUSE: a click from another mouse or light gun during a game makes it player 2's gun
   * and joins player 2 (credit and start). The game's own flags say who plays (vc2::playing) */
  const bool playing[2] = {vc2::playing(0), vc2::playing(1)};
  /* AUTO: with nobody playing for some seconds (a game over, the menu), the pads start over */
  if (slots.count_nobody(playing[0] || playing[1])) pointer_changes = true;
  if (mice.on)
  {
    mice.join_allowed = playing[0] || playing[1];
    mice.update(true);
    if (mice.joined_now) { mice.joined_now = false; pointer_changes = true; }
  }
  const double now = double(SDL_GetTicksNS()) / 1e9;
  /* the sight of a player out of the game while the other plays: only while its devices are used */
  auto idle = [&](int p) { return !playing[p] && playing[1 - p] && now - used_at[p] > IDLE_SECONDS; };
  if (mice.two())
  {
    for (int p = 0; p < 2; p++)
    {
      const RawMice::Gun g = mice.gun(p);
      const float x = (g.x * float(ww) - float(r.x)) / float(std::max(r.w, 1));
      const float y = (g.y * float(wh) - float(r.y)) / float(std::max(r.h, 1));
      if (x != sight[p].x || y != sight[p].y || g.trigger || g.reload) used_at[p] = now;
      sight[p].shown = !idle(p);
      sight[p].x = x;
      sight[p].y = y;
      trigger[p] = g.trigger || key_shoot[p]; reload[p] = g.reload || key_reload[p]; pointing[p] = true;
      if (key_shoot[p] || key_reload[p]) used_at[p] = now;
      if (g.clicked && !playing[p] && playing[1 - p]) slots.join(p);
    }
  }
  else
  {
    const int mp = slots.mouse_player();           /* the mouse's player: 1, or 2 once a pad took player 1 */
    /* the mouse, where it is whenever it moves or clicks (a gamepad may aim for that player too) */
    if (mx != last_mouse[0] || my != last_mouse[1] || (buttons & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK | SDL_BUTTON_MMASK)))
    {
      used_at[mp] = now;
      /* guarded as the raw mice above: a minimized window can have no size */
      sight[mp].x = (mx * float(ww) / float(std::max(lw, 1)) - float(r.x)) / float(std::max(r.w, 1));
      sight[mp].y = (my * float(wh) / float(std::max(lh, 1)) - float(r.y)) / float(std::max(r.h, 1));
      pad_aims = false;
    }
    last_mouse[0] = mx; last_mouse[1] = my;
    /* right and middle (issue #58), unless a player's COIN, START... has them (issue #77) */
    /* (SDL's buttons, as before issue #77: the raw mice only say whose gun a button held is, a
     * raw state never makes a reload by itself; a reload stuck on from it left no shot at all) */
    const auto reloads = [&](Uint32 mask, int button, bool free) {
      const int whose = mice.held_button_taken(button);
      return (buttons & mask) && (whose < 0 ? free : whose == 0);
    };
    trigger[mp] = buttons & SDL_BUTTON_LMASK;
    reload[mp] = reloads(SDL_BUTTON_RMASK, SDL_BUTTON_RIGHT, right_reloads) || reloads(SDL_BUTTON_MMASK, SDL_BUTTON_MIDDLE, middle_reloads);
    /* the mouse as player 2's gun: a click while player 1 plays alone joins player 2 */
    if (mp == 1 && trigger[1] && !hold_fire && playing[0] && !playing[1]) slots.join(1);
    /* the players' keys (player 2's: the arrows, Right Ctrl and Right Shift unless changed); the
     * gamepads aim for their players */
    float vx[2] = {key_x[0], key_x[1]}, vy[2] = {key_y[0], key_y[1]};
    for (int p = 0; p < 2; p++) { trigger[p] = trigger[p] || key_shoot[p]; reload[p] = reload[p] || key_reload[p]; }
    for (int i = 0; i < 2; i++)
    {
      SDL_Gamepad *pad = pads[i];
      if (!pad) continue;
      const int pp = slots.pad_player_of(i);
      auto axis = [&](SDL_GamepadAxis ax) {
        const float v = SDL_GetGamepadAxis(pad, ax) / 32767.f;
        return std::fabs(v) < 0.15f ? 0.f : v * std::fabs(v);          /* dead zone, finer near the centre */
      };
      const float dx = axis(SDL_GAMEPAD_AXIS_LEFTX) + float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) * 0.3f
                       - float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) * 0.3f;
      const float dy = axis(SDL_GAMEPAD_AXIS_LEFTY) + float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) * 0.3f
                       - float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) * 0.3f;
      const bool fire = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) || SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 12000;
      const bool load = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST) || SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000;
      vx[pp] += dx; vy[pp] += dy;
      trigger[pp] = trigger[pp] || fire;
      reload[pp] = reload[pp] || load;
      /* START pauses a pad that plays (player_slots.h): has this one been playing? */
      if (!playing[pp]) pad_played[i] = false;
      else if (dx != 0 || dy != 0 || fire || load) pad_played[i] = true;
      if (!menu)                                             /* (with the menu: Start is credit and start or the pause, Back the pause) */
      {
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START)) set(b.in0, pp ? Model2Board::START2 : Model2Board::START1, true);
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK)) set(b.in0, pp ? Model2Board::COIN2 : Model2Board::COIN1, true);
      }
    }
    for (int p = 0; p < 2; p++)
      if (vx[p] != 0 || vy[p] != 0 || trigger[p] || reload[p]) used_at[p] = now;
    /* drawn sights: the one the mouse's pointer does not show */
    const int other = 1 - mp;
    if (vx[other] != 0 || vy[other] != 0 || trigger[other] || reload[other]) sight[other].shown = true;
    if (idle(other)) sight[other].shown = false;
    sight[mp].shown = false;
    if (idle(mp) != pointer_idle) { pointer_idle = !pointer_idle; pointer_changes = true; }
    for (int p = 0; p < 2; p++)
      if (vx[p] != 0 || vy[p] != 0)
      {
        sight[p].x = std::clamp(sight[p].x + vx[p] * sight_speed * dt, -side, 1.f + side);
        sight[p].y = std::clamp(sight[p].y + vy[p] * sight_speed * dt * 4.f / 3.f, 0.f, 1.f);
      }
    pointing[mp] = !pad_aims;
    /* a gamepad moved the mouse's player's sight: the pointer, which shows it, goes there too */
    if ((vx[mp] != 0 || vy[mp] != 0) && r.w > 0 && ww > 0 && wh > 0)
    {
      pad_aims = true;
      last_mouse[0] = (float(r.x) + sight[mp].x * float(r.w)) * float(lw) / float(ww);
      last_mouse[1] = (float(r.y) + sight[mp].y * float(r.h)) * float(lh) / float(wh);
      SDL_WarpMouseInWindow(window, last_mouse[0], last_mouse[1]);
    }
  }
  /* wide screen: the guns reach the picture's sides too (the gun board's values go on beyond
   * the cabinet's screen) */
  b.aim_side = side;
  rt_gun_wide = side > 0;
  rt_wide_side = side;                            /* and the scenery the game leaves out there */
  /* EDGE RELOAD: a shot outside the picture or on its very edge, where a light gun puts a shot
   * that misses the screen, reloads as on the cabinet (Lost World's shot_outside_reloads). Off: a
   * mouse or gun's shot there is a shot, at the picture's edge; only the reload buttons reload */
  if (!edge_reload)
    for (int p = 0; p < 2; p++)
      if (pointing[p])
      {
        sight[p].x = std::clamp(sight[p].x, -side, 1.f + side);
        sight[p].y = std::clamp(sight[p].y, 0.f, 1.f);
      }
  const float ex = r.w > 0 ? 1.5f * float(ww) / float(std::max(lw, 1)) / float(r.w) : 0.f;
  const float ey = r.h > 0 ? 1.5f * float(wh) / float(std::max(lh, 1)) / float(r.h) : 0.f;
  for (int p = 0; p < 2; p++)
    if (edge_reload && pointing[p] && trigger[p] && (sight[p].x <= -side + ex || sight[p].x >= 1.f + side - ex || sight[p].y <= ey || sight[p].y >= 1.f - ey))
      reload[p] = true;
  /* the click or button that left the menu is not a shot */
  if (hold_fire && (trigger[0] || trigger[1] || reload[0] || reload[1])) trigger[0] = trigger[1] = reload[0] = reload[1] = false;
  else hold_fire = false;
  for (int p = 0; p < 2; p++)
  {
    if (reload[p]) b.aim(p, -1.f, -1.f);                    /* the gun points away from the screen */
    else b.aim(p, sight[p].x, sight[p].y);
    set(b.in1, p ? Model2Board::TRIGGER2 : Model2Board::TRIGGER1, trigger[p] || reload[p]);
  }
  return pointer_changes;
}

int GunInputs::stick() const
{
  float x = 0.f, y = 0.f;                        /* the pad whose stick is pushed furthest */
  for (SDL_Gamepad *pad : pads)
    if (pad)
    {
      const float px = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.f, py = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
      if (std::max(std::fabs(px), std::fabs(py)) > std::max(std::fabs(x), std::fabs(y))) x = px, y = py;
    }
  return std::fabs(x) < 0.6f && std::fabs(y) < 0.6f ? -1 : std::fabs(y) >= std::fabs(x) ? (y < 0 ? 0 : 1) : (x < 0 ? 2 : 3);
}

void GunInputs::draw_sights(uint32_t *px, int stride, int margin, unsigned skip) const
{
  constexpr int W = Model2Video::WIDTH, H = Model2Video::HEIGHT;
  for (int p = 0; p < 2; p++)
  {
    if (skip & (1u << p)) continue;
    const float reach = float(margin) / float(W);
    if (!sight[p].shown || sight[p].x < -reach || sight[p].x > 1 + reach || sight[p].y < 0 || sight[p].y > 1) continue;
    const int cx = int(std::floor(sight[p].x * (W - 1) + 0.5f)), cy = int(sight[p].y * (H - 1) + 0.5f);
    auto dot = [&](int x, int y, uint32_t c) { if (x >= -margin && x < W + margin && y >= 0 && y < H) px[y * stride + x] = c; };
    for (int pass = 0; pass < 2; pass++)                    /* a black edge first, then the colour */
      for (int d = 3; d <= 9; d++)
        for (int edge = 0; edge < 4; edge++)
        {
          const int x = cx + (edge == 0 ? d : edge == 1 ? -d : 0), y = cy + (edge == 2 ? d : edge == 3 ? -d : 0);
          if (pass) dot(x, y, SIGHT_COLOR[p]);
          else for (int e = -1; e <= 1; e++) for (int g = -1; g <= 1; g++) dot(x + e, y + g, 0xff000000);
        }
    dot(cx, cy, SIGHT_COLOR[p]);
  }
}

void GunInputs::close()
{
  if (mice.on) printf("mice: %s, %llu raw reports\n", mice.two() ? "two guns" : "one gun", mice.events);
}

bool GunInputs::mouse_button_held(const std::string &device, int sdl_button, int player, void *self)
{
  GunInputs &g = *static_cast<GunInputs *>(self);
  /* a gun's own button (its device named) from the raw mice; with SECOND MOUSE off there is only
   * the one pointer: its player's rows keep working, the other player's gun is not there, so the
   * same button set on both guns is one action, not two (issue #77) */
  if (!device.empty() && g.mice.on) return g.mice.button_held(device, sdl_button);
  if (!device.empty() && player != g.pointer_player) return false;
  float x, y;
  return SDL_GetGlobalMouseState(&x, &y) & SDL_BUTTON_MASK(sdl_button);
}
