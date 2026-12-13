/* A second mouse (or a light gun that presents itself as a mouse) as player 2's gun, as in Lost
 * World. SDL gives the window one pointer for every mouse, so this asks Windows for raw input,
 * where each device reports on its own.
 *
 * Until a second device joins, nothing changes: player 1 plays with the system pointer. A click
 * from a device other than player 1's during a game (join allowed) makes it player 2's gun; from
 * then on each player's sight follows its own device and the system pointer is kept inside the
 * window (ClipCursor), since it moves with both.
 *
 * Positions are fractions of the window's client area, 0..1 from the top left. A normal mouse
 * moves one pixel per count, without the pointer's acceleration, kept inside the window; a device
 * that reports absolute positions, as light guns do, is placed where it points.
 *
 * GUN TEST (Controls) lists every device and what it does, and can pick each player's gun by its
 * device path (settings.ini gun_p1 / gun_p2): a picked gun is its player's from the moment
 * Windows lists it, also after it is plugged in again, without a click to join. As in Lost World
 * (src/runtime/raw_mice.cpp there).
 * Only on Windows; elsewhere start() fails and the window keeps its single pointer. */
#pragma once
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <vector>
#endif

struct RawMice
{
  struct Gun { float x = 0.5f, y = 0.5f; bool trigger = false, reload = false, clicked = false; };
  unsigned long long events = 0;       /* raw mouse reports seen, for the report at the end */
  bool on = false;
  bool join_allowed = false;           /* set by the window each frame: a second device may join now */
  bool joined_now = false;             /* a second device has just joined (the window takes it) */

  /* GUN TEST: a device Windows lists as a mouse and what it is doing */
  struct Device
  {
    std::string path;                  /* the device's path (lower case): what settings.ini keeps */
    std::wstring name;                 /* its product name, or its vendor and product ids */
    bool absolute = false;             /* reports positions over the screen (light guns, tablets) */
    bool has_pos = false;
    float x = 0.f, y = 0.f;            /* fractions of the client area */
    bool trigger = false, reload = false;
    unsigned presses = 0;              /* left button presses so far */
    double last_input = 0;             /* seconds (SDL's clock) of its last report; 0: none yet */
    int player = -1;                   /* whose gun it is now (0, 1; -1 none) */
  };

#ifdef _WIN32
  HWND hwnd = nullptr;
  struct Mouse
  {
    HANDLE device;
    LONG x = 0, y = 0;                 /* screen pixels */
    bool have_pos = false, left = false, right = false, middle = false, clicked = false;   /* right or middle: reload */
    bool x1 = false, x2 = false;       /* the side buttons, 4 and 5 (a light gun's START or SELECT, issue #77) */
    std::string path;                  /* lower case */
    std::wstring name;
    bool absolute = false;
    unsigned presses = 0;
    double last_input = 0;
  };
  std::vector<Mouse> mice;
  int owner[2] = {-1, -1};             /* index in mice of each player's device, once two play */
  int last_clicked = -1;               /* player 1's device until a second one joins */
  bool clipped = false;
  std::string saved[2];                /* GUN TEST's choice: each player's device path ("" none) */

  bool start(SDL_Window *window);

  /* the device's path and name (its USB product string, else its ids) */
  static void identify(Mouse &m);
  /* its right or middle button reloads: not when a player's COIN, START... has it on this gun */
  bool reloads(const Mouse &m, size_t i, const std::vector<std::string> &names) const;
  /* the device's entry, added (and given its picked player) the first time */
  int find(HANDLE device);
  /* every mouse Windows lists now */
  void list_all();

  /* sees every message of the window before SDL; true lets SDL have it too */
  static bool hook(void *self, MSG *msg);

  RECT area() const;                                     /* the client area, screen pixels */

  void from_pointer(Mouse &m);

  void input(HRAWINPUT handle);

  bool two() const { return owner[1] >= 0; }

  /* each frame: the pointer stays in the window while two play there (in_game: no menu open) */
  void update(bool in_game);

  /* a player's gun once two play, in fractions of the client area */
  Gun gun(int player);

  /* Issue #77: the buttons other than the trigger and reload (SDL_BUTTON_MIDDLE, X1, X2) as the
   * players' COIN, START... (bindings.h). The buttons pressed since the last call, each with its
   * device as controls.ini names it (its name, #2 for the second of two alike), read from raw
   * input as Kerubu's hotd3-recomp does, so a gun's press counts even when it points off the
   * window (the trigger too: the prompt says whose it was) */
  struct Press { int button; std::string device; };   /* button: SDL's number */
  std::vector<Press> take_presses();
  /* the button held on the device controls.ini names (part of its name, #N) */
  bool button_held(const std::string &device, int button);
  struct RawPress { int button, mouse; };
  std::vector<RawPress> presses_q;     /* since take_presses() (at most 16) */
  std::string label(int i) const;      /* mice[i] as controls.ini names it */
  std::vector<std::string> labels() const;   /* every mouse's, in mice' order (bind_mouse_matches) */
  /* one gun playing (the window's pointer, whose buttons SDL reads): whose is the right or middle
   * button held now, by raw input. 1: a player's COIN, START... on every mouse holding it (it does
   * not reload); 0: it reloads on one of them; -1: no mouse holds it by raw input (SDL decides) */
  int held_button_taken(int sdl_button) const;

  /* back to one pointer for player 1 */
  void stop();

  /* the guns GUN TEST picked (settings.ini gun_p1 / gun_p2: device paths, "" none) */
  void set_saved(const std::string &p1, const std::string &p2);
  /* GUN TEST: every mouse Windows lists (listed again four times a second) and what it does */
  std::vector<Device> devices();
  static constexpr bool AVAILABLE = true;
#else
  bool start(SDL_Window *) { return false; }
  bool two() const { return false; }
  void update(bool) {}
  Gun gun(int) { return {}; }
  struct Press { int button; std::string device; };
  std::vector<Press> take_presses() { return {}; }
  bool button_held(const std::string &, int) { return false; }
  int held_button_taken(int) const { return -1; }
  void stop() { on = false; }
  void set_saved(const std::string &, const std::string &) {}
  std::vector<Device> devices() { return {}; }
  static constexpr bool AVAILABLE = false;
#endif
};
