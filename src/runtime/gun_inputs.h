/* The players' guns from the PC's devices: the mouse (player 1's, or player 2's once a gamepad
 * took player 1), up to two gamepads, player 2's keys and, on Windows, a second mouse or light
 * gun (raw_mice.h), into the board's trigger and gun inputs; and the sights drawn for the guns
 * that have no system pointer. Whose each device is comes from PlayerSlots.
 *
 *   mouse        left button: trigger, right or middle button: shot off screen = reload
 *   gamepads     left stick or pad moves the sight, A or right trigger shoots, B or left trigger
 *                reloads, Start is credit and start (without the menu: start, Back the coin)
 *   player 2     the arrows, right Ctrl shoots, right Shift reloads */
#pragma once
#include <SDL3/SDL.h>
#include <cstdint>
#include <string>
#include <vector>
#include "raw_mice.h"

struct Model2Board;
struct PlayerSlots;

struct GunInputs
{
  static constexpr float SIGHT_SPEED = 0.8f;   /* picture widths per second at full deflection */
  /* the sights' colours, player 1's and 2's (drawn ones and the pointer's): the game's own, blue
   * sparks where player 1's shots hit and red ones for player 2's */
  static constexpr uint32_t SIGHT_COLOR[2] = {0xff40c0ff, 0xffff4040};

  /* where the guns aim on the window: its size in pixels (ww, wh) and in window coordinates
   * (lw, lh), the cabinet's 4:3 screen in it (r) and the wide picture's sides in screen widths */
  struct Area { int ww, wh, lw, lh; SDL_Rect r; float side; };

  /* guns that are not the system pointer: where they aim (0..1) and whether to draw a sight */
  struct Sight { float x = 0.5f, y = 0.5f; bool shown = false; };
  Sight sight[2];
  float last_mouse[2] = {-1.f, -1.f};      /* where the mouse was (window coordinates): it aims when it moves */
  bool pad_aims = false;                   /* the gamepad moved player 1's sight last, not the mouse */
  float sight_speed = SIGHT_SPEED;
  bool edge_reload = true;                 /* EDGE RELOAD: a shot at the picture's edge or beside it reloads (false: it is a shot there) */
  bool hold_fire = false;                  /* leaving the menu: no shot from the click or button that chose */
  uint64_t input_tick = 0;                 /* when the guns last moved (0: start again, as after a pause) */
  SDL_Gamepad *pads[2] = {nullptr, nullptr};
  bool pad_played[2] = {false, false};     /* the pad has aimed or shot for its player while that player plays */
  /* A player out of the game while the other plays shows no sight (drawn, or the pointer when it
   * is the mouse's) until one of its devices moves or shoots, and again a few seconds after: a
   * game alone with a gamepad as player 1 shows no player 2 sight (the mouse's, then) */
  static constexpr double IDLE_SECONDS = 3.0;
  double used_at[2] = {-100.0, -100.0};    /* seconds (SDL's clock) when each player's devices were last used */
  bool pointer_idle = false;               /* the pointer's player is out and its mouse still: no pointer */
  RawMice mice;
  /* --test-pads: two virtual gamepads pressed by a script (tests): FRAME:PAD:WHAT:FRAMES, WHAT
   * one of start, south (fire), east (reload), right (the stick) */
  struct PadPress { uint64_t frame; int pad; std::string what; uint64_t count; };
  std::vector<PadPress> pad_script;
  SDL_Joystick *virtual_pads[2] = {nullptr, nullptr};

  bool any_pad() const { return pads[0] || pads[1]; }
  int pad_index(SDL_JoystickID id) const;
  /* a gamepad plugged in or out: the pad slot it took or left (-1: none) */
  int pad_event(const SDL_Event &e);
  std::wstring gamepad_names() const;
  /* the test pads, when there is a script */
  void open_test_pads();
  void press_test_pads(uint64_t frame);
  /* the menu has the keys and the pointer: nothing pressed, the guns still */
  void still(Model2Board &b);
  /* this frame's guns into the board, coin and start included; true when the pointer must
   * change (a device joined, the pads shared again) */
  bool read(Model2Board &b, PlayerSlots &slots, const Area &a, SDL_Window *window, bool menu,
            const bool coin[2], const bool start[2]);
  /* the direction the gamepads' left sticks push furthest (0 up, 1 down, 2 left, 3 right; -1 none) */
  int stick() const;
  /* the sights of the guns that have no system pointer, on a 496x384 picture whose rows are
   * `stride` pixels apart (0 is transparent) with `margin` pixels more at each side */
  /* skip: bit p, player p's sight is drawn elsewhere (the GPU's crosshair picture) */
  void draw_sights(uint32_t *px, int stride, int margin = 0, unsigned skip = 0) const;
  void close();
  /* bindings.h's reader of a mouse's button: on the raw mouse controls.ini names, or any mouse's */
  static bool mouse_button_held(const std::string &device, int sdl_button, int player, void *self);
  int pointer_player = 0;                  /* whose gun the one pointer is (PlayerSlots::mouse_player) */
};
