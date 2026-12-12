/* The keyboard's keys for the two players (issue #59), chosen in OPTIONS > GUNS and kept in
 * controls.ini next to settings.ini. As Sega Rally 2's (SegaRally2Native src/runtime/bindings.*):
 * the same controls.ini ([keyboard], the same names of the keys), up to two keys for an action, a
 * key given to another action leaves the first (and one left with nothing takes the old keys:
 * they swap), RESET KEYS. Here the actions are each player's, read as SDL scancodes.
 *
 * Kept for the game whatever controls.ini says: Esc (the pause), 5 / 1 and 6 / 2 (coin and start:
 * the light guns and J-PAC send them), F2 / 9 (test, service), F3, F9, F11, Tab and + / -. COIN and
 * START take keys besides those, never in their place. Mice, light guns and gamepads keep their
 * own buttons: the keys only add to them.
 *
 * An action can also take a joystick's button (issue #77: a GUN4IR in gamepad or hybrid mode
 * sends its START and SELECT so, and MAME keeps them per gun). As Sega Rally 2's wheel.ini names
 * them: "BUTTON 9 @ GUN4IR Pro Micro", the device being part of its name, its VID:PID, or "#2"
 * after the name for the second of two alike.
 *
 * And a mouse's button other than the trigger and reload (the middle one, 4 and 5): a light gun
 * can send its START and SELECT so. "MOUSE 4 @ GUN4IR Pro Micro P2" is that gun's (Windows' raw
 * input tells the guns apart), "MOUSE 4" any mouse's. The middle button reloads (issue #58) until
 * an action takes it */
#pragma once
#include <SDL3/SDL_events.h>
#include <string>
#include <vector>

enum BindAct
{
  P1_UP, P1_DOWN, P1_LEFT, P1_RIGHT, P1_SHOOT, P1_RELOAD, P1_COIN, P1_START,
  P2_UP, P2_DOWN, P2_LEFT, P2_RIGHT, P2_SHOOT, P2_RELOAD, P2_COIN, P2_START,
  ACT_COUNT
};
constexpr int ACTS_PER_PLAYER = ACT_COUNT / 2;
constexpr int BIND_SLOTS = 2;
inline int bind_act(int player, int act0) { return player * ACTS_PER_PLAYER + act0; }   /* act0: P1's (P1_UP..P1_START) */

/* controls.ini's path, read now (a missing file is written with the defaults: today's keys, to be
 * edited by hand too). Without it (tests, no menu) the defaults, nothing written */
void bind_init(const std::string &path);
/* A joystick's button as an action's input: JOY_INPUT and up (the device and the button) */
constexpr int JOY_INPUT = 0x10000;
inline bool is_joy_input(int input) { return input >= JOY_INPUT; }
/* A mouse's button: MOUSE_INPUT .. JOY_INPUT - 1 (the device and SDL's button number) */
constexpr int MOUSE_INPUT = 0x8000;
inline bool is_mouse_input(int input) { return input >= MOUSE_INPUT && input < JOY_INPUT; }

/* The keys of an action (BIND_SLOTS SDL scancodes or joystick buttons, -1 = none); COIN and
 * START's fixed key aside */
const int *bind_keys(int act);
/* Any key of the action held in `keys` (SDL_GetKeyboardState), or its joystick button; COIN and
 * START's fixed key too */
bool bind_held(int act, const bool *keys);
/* Joysticks plugged in and out (SDL_EVENT_JOYSTICK_ADDED / REMOVED): every one is opened, gamepads
 * too, so that its buttons can be read and chosen */
void bind_joystick_event(const SDL_Event &e);
void bind_close_joysticks();
/* Who reads a mouse's button on the device controls.ini names ("" any mouse) for a player's
 * action: GunInputs, which has the raw mice */
void bind_set_mouse_reader(bool (*held)(const std::string &device, int sdl_button, int player, void *ctx), void *ctx);
/* Without the raw mice (SECOND MOUSE off), the one pointer is pointer_player's gun: some action
 * has this mouse button (SDL_BUTTON_RIGHT, MIDDLE...) of any mouse, or a gun's own as one of
 * that player's actions (the other player's gun is not there) */
bool bind_takes_mouse_button(int sdl_button, int pointer_player);
/* The mice by name (RawMice's labels, " #N" on two alike): mice[i] is the one controls.ini's
 * device names: part of its name in any case, with " #N" the Nth of those that match. The same
 * rule for a button held and for a reload left out (a button is COIN or RELOAD, never both) */
bool bind_mouse_matches(const std::vector<std::string> &mice, size_t i, const std::string &device);
/* Some action has this button of mice[i] (or of any mouse): it no longer reloads on that gun alone */
bool bind_takes_mouse_button(int sdl_button, const std::vector<std::string> &mice, size_t i);

/* OPTIONS > GUNS > PLAYER 1 KEYS and PLAYER 2 KEYS: a page each, one row per action (ACT_COUNT
 * rows here, player 1's then player 2's), two inputs a row (R: the player's as they came) */
struct BindRow
{
  std::wstring label, value, hint;
  std::wstring slot[BIND_SLOTS];   /* each of its two inputs' name ("": none), the KEYS page's cells */
  std::wstring fixed;              /* COIN and START's own key (5, 1, 6, 2; "": none) */
};
std::vector<BindRow> bind_rows();
bool bind_is_default(int player = -1);   /* -1: both players */
void bind_listen(int act, int slot = 0);   /* the cell chosen: the next key pressed becomes it */
bool bind_listening();              /* waiting for a key (8 seconds, then it gives up) */
int bind_listen_act();              /* which action (-1: none) */
int bind_listen_slot();             /* and which of its two */
std::wstring bind_listen_text();    /* the row's value meanwhile: PRESS A KEY, or what was taken or refused */
std::wstring bind_listen_hint();    /* and the panel's description */
/* KEYS' line under the controls: a key the game keeps (still listening), or what an input just
 * taken was before ("" nothing to say) */
std::wstring bind_listen_note();
void bind_listen_cancel();          /* Esc, a click */
void bind_take_key(int scancode);   /* a key pressed while listening */
void bind_take_joy(unsigned joystick_id, int button);   /* a joystick's button (a gamepad's too) pressed while listening */
/* a mouse's button pressed while listening: the middle one, 4 and 5 are taken (`device`: which
 * mouse, "" unknown); the trigger and the right button stay the gun's, and it says so */
void bind_take_mouse(int sdl_button, const std::string &device);
void bind_clear(int act, int slot = -1);   /* Delete on a cell: that input gone (-1: both; COIN, START: only theirs) */
void bind_reset(int player = -1);    /* RESET KEYS: a player's keys as they came (-1: both) */

/* controls.ini's name of a key, as Sega Rally 2 writes it (A, 7, NUM 0, F5, LEFT CTRL, OEM 1...),
 * or of a joystick's button (BUTTON 9 @ GUN4IR Pro Micro), and back (-1: not a key) */
std::string bind_key_name(int scancode);
int bind_key_from_name(const std::string &name);
/* controls.ini as bind_init reads it (for the tests): the text in, the layout out */
void bind_load_text(const std::string &text);
std::string bind_text();
