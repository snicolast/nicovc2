/* The players' keys (src/runtime/bindings.h): controls.ini read and written with Sega Rally 2's
 * names, the defaults (today's keys), a key taken from another action (not theirs any more), COIN and START
 * always on 5 / 1 and 6 / 2, the game's own keys refused; a joystick's button (issue #77) named,
 * heard and read on SDL's virtual joysticks. No window */
#include "bindings.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_timer.h>
#include <cstdio>
#include <cstring>
#include <string>

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

static bool keys_are(int act, int a, int b = -1) { return bind_keys(act)[0] == a && bind_keys(act)[1] == b; }

int main()
{
  /* names: as Sega Rally 2's controls.ini writes them, and back */
  check(bind_key_name(SDL_SCANCODE_A) == "A" && bind_key_name(SDL_SCANCODE_0) == "0" && bind_key_name(SDL_SCANCODE_KP_7) == "NUM 7",
        "letters, digits and the number pad");
  check(bind_key_name(SDL_SCANCODE_F5) == "F5" && bind_key_name(SDL_SCANCODE_RCTRL) == "RIGHT CTRL" && bind_key_name(SDL_SCANCODE_SEMICOLON) == "OEM 1",
        "F keys, words and the signs' OEM names");
  for (int sc = 1; sc < SDL_SCANCODE_COUNT; sc++)
  {
    const std::string n = bind_key_name(sc);
    if (bind_key_from_name(n) != sc) { printf("  %d -> %s -> %d\n", sc, n.c_str(), bind_key_from_name(n)); check(false, "every name reads back as its key"); break; }
  }
  check(bind_key_from_name("left ctrl") == SDL_SCANCODE_LCTRL && bind_key_from_name(" num 0 ") == SDL_SCANCODE_KP_0, "names read in any case");
  check(bind_key_from_name("NOT A KEY") < 0, "not a key");

  /* the defaults: player 2 the arrows, Right Ctrl, Right Shift; player 1 nothing */
  bind_load_text("");
  check(bind_is_default(), "no controls.ini: the defaults");
  check(keys_are(P2_UP, SDL_SCANCODE_UP) && keys_are(P2_LEFT, SDL_SCANCODE_LEFT) && keys_are(P2_SHOOT, SDL_SCANCODE_RCTRL) &&
            keys_are(P2_RELOAD, SDL_SCANCODE_RSHIFT),
        "player 2's keys as before");
  check(keys_are(P1_SHOOT, -1) && keys_are(P1_UP, -1) && keys_are(P1_COIN, -1), "player 1 without keys");

  /* COIN and START: 5 / 1 and 6 / 2 always */
  bool keys[SDL_SCANCODE_COUNT] = {};
  keys[SDL_SCANCODE_5] = true;
  check(bind_held(P1_COIN, keys) && !bind_held(P2_COIN, keys) && !bind_held(P1_START, keys), "5 is player 1's coin");
  keys[SDL_SCANCODE_5] = false, keys[SDL_SCANCODE_2] = true;
  check(bind_held(P2_START, keys) && !bind_held(P1_START, keys), "2 is player 2's start");
  keys[SDL_SCANCODE_2] = false, keys[SDL_SCANCODE_RCTRL] = true;
  check(bind_held(P2_SHOOT, keys) && !bind_held(P1_SHOOT, keys), "Right Ctrl shoots for player 2");
  keys[SDL_SCANCODE_RCTRL] = false;

  /* a J-PAC's layout by hand: player 1 the arrows and Left Ctrl / Left Alt, player 2 R F D G and A / S */
  bind_load_text("; comment\n[keyboard]\np1_up = UP\np1_down = DOWN\np1_left = LEFT\np1_right = RIGHT\np1_shoot = LEFT CTRL\n"
                 "p1_reload = LEFT ALT, SPACE\np1_coin = 5\np1_start = F2\np2_up = R\np2_down = F\np2_left = D\np2_right = G\n"
                 "p2_shoot = A\np2_reload = S\np2_coin = Q, W, E\n[other]\np2_start = Z\n");
  check(keys_are(P1_UP, SDL_SCANCODE_UP) && keys_are(P1_SHOOT, SDL_SCANCODE_LCTRL) && keys_are(P1_RELOAD, SDL_SCANCODE_LALT, SDL_SCANCODE_SPACE),
        "player 1's keys read, two for an action");
  check(keys_are(P2_UP, SDL_SCANCODE_R) && keys_are(P2_SHOOT, SDL_SCANCODE_A) && keys_are(P2_RELOAD, SDL_SCANCODE_S), "player 2's keys read");
  check(keys_are(P1_COIN, -1) && keys_are(P1_START, -1), "the game's keys refused (5 and F2)");
  check(keys_are(P2_COIN, SDL_SCANCODE_Q, SDL_SCANCODE_W), "two keys at most");
  check(keys_are(P2_START, -1), "only the [keyboard] section");
  keys[SDL_SCANCODE_W] = true;
  check(bind_held(P2_COIN, keys), "a coin key added");
  keys[SDL_SCANCODE_W] = false, keys[SDL_SCANCODE_6] = true;
  check(bind_held(P2_COIN, keys), "and 6 still player 2's coin");
  keys[SDL_SCANCODE_6] = false;

  /* written and read back the same */
  const std::string text = bind_text();
  check(text.find("[keyboard]") != std::string::npos && text.find("p1_reload = LEFT ALT, SPACE\n") != std::string::npos &&
            text.find("p2_start = \n") != std::string::npos,
        "controls.ini written with the names");
  bind_load_text(text);
  check(bind_text() == text, "and read back the same");

  /* a key taken from another action: there it goes; one left with nothing takes the old keys */
  bind_load_text("");
  bind_listen(P1_SHOOT);
  check(bind_listening() && bind_listen_act() == P1_SHOOT, "listening for player 1's SHOOT");
  bind_take_key(SDL_SCANCODE_RCTRL);   /* (too soon: the key that chose the row) */
  check(bind_listening() && keys_are(P1_SHOOT, -1), "the key that chose the row is not taken");
  SDL_Delay(200);
  bind_take_key(SDL_SCANCODE_F11);
  check(bind_listening() && keys_are(P1_SHOOT, -1), "F11 is the game's: refused, still listening");
  bind_take_key(SDL_SCANCODE_RCTRL);
  check(!bind_listening() && keys_are(P1_SHOOT, SDL_SCANCODE_RCTRL), "Right Ctrl taken for player 1's SHOOT");
  check(keys_are(P2_SHOOT, -1), "player 2's SHOOT left with player 1's old keys: none");
  check(!bind_is_default(), "changed");
  bind_listen_cancel();
  bind_listen(P2_SHOOT);
  SDL_Delay(200);
  bind_take_key(SDL_SCANCODE_A);
  bind_listen_cancel();
  bind_listen(P1_SHOOT);
  SDL_Delay(200);
  bind_take_key(SDL_SCANCODE_A);
  check(keys_are(P1_SHOOT, SDL_SCANCODE_A) && keys_are(P2_SHOOT, -1), "taken from player 2: not theirs any more");
  bind_listen(P1_SHOOT, 1);
  SDL_Delay(200);
  bind_take_key(SDL_SCANCODE_B);
  check(bind_keys(P1_SHOOT)[0] == SDL_SCANCODE_A && bind_keys(P1_SHOOT)[1] == SDL_SCANCODE_B, "the second cell: a second key");
  bind_listen_cancel();
  bind_clear(P1_SHOOT, 1);
  check(keys_are(P1_SHOOT, SDL_SCANCODE_A), "one cell cleared");
  bind_listen_cancel();
  bind_listen(P1_COIN);
  SDL_Delay(200);
  bind_take_key(SDL_SCANCODE_5);
  check(bind_listening() && keys_are(P1_COIN, -1), "5 is already player 1's coin");
  bind_listen_cancel();
  bind_clear(P2_UP);
  check(keys_are(P2_UP, -1), "a key cleared");
  check(!bind_is_default(0) && !bind_is_default(1), "both players changed");
  bind_reset(0);
  check(bind_is_default(0) && !bind_is_default(1) && keys_are(P1_SHOOT, -1), "player 1's RESET KEYS: only player 1's");
  bind_reset(1);
  check(bind_is_default(), "and player 2's");

  /* player 1 took player 2's arrows; player 2's RESET KEYS takes them back, player 1 left without */
  bind_load_text("[keyboard]\np1_up = UP\np1_left = LEFT, A\np2_up =\np2_left =\n");
  bind_reset(1);
  check(keys_are(P2_UP, SDL_SCANCODE_UP) && keys_are(P2_LEFT, SDL_SCANCODE_LEFT), "player 2's arrows back");
  check(keys_are(P1_UP, -1) && keys_are(P1_LEFT, SDL_SCANCODE_A), "and gone from player 1 (A stays)");

  /* a joystick's button: BUTTON n @ device, read back; the same text whatever the case */
  bind_load_text("[keyboard]\np1_start = button 9 @ GUN4IR Pro Micro\np2_coin = BUTTON 8 @ 2341:8042, RIGHT ALT\np2_start = BUTTON x @ pad\n");
  check(is_joy_input(bind_keys(P1_START)[0]) && bind_key_name(bind_keys(P1_START)[0]) == "BUTTON 9 @ GUN4IR Pro Micro", "a joystick's button read");
  check(is_joy_input(bind_keys(P2_COIN)[0]) && bind_keys(P2_COIN)[1] == SDL_SCANCODE_RALT, "a button and a key");
  check(keys_are(P2_START, -1), "not a button");
  check(bind_text().find("p1_start = BUTTON 9 @ GUN4IR Pro Micro\n") != std::string::npos &&
            bind_text().find("p2_coin = BUTTON 8 @ 2341:8042, RIGHT ALT\n") != std::string::npos,
        "and written back");

  /* two light guns alike in gamepad mode: their buttons heard, named #1 and #2, and read */
  if (SDL_Init(SDL_INIT_JOYSTICK))
  {
    SDL_Joystick *gun[2] = {nullptr, nullptr};
    for (SDL_Joystick *&g : gun)
    {
      SDL_VirtualJoystickDesc d;
      SDL_INIT_INTERFACE(&d);
      d.type = SDL_JOYSTICK_TYPE_UNKNOWN; d.nbuttons = 16; d.name = "GUN4IR Pro Micro";
      g = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&d));
    }
    for (SDL_Event e; SDL_PollEvent(&e);) bind_joystick_event(e);
    bind_load_text("");
    bind_listen(P2_START);
    SDL_Delay(200);
    bind_take_joy(unsigned(SDL_GetJoystickID(gun[1])), 9);
    check(bind_key_name(bind_keys(P2_START)[0]) == "BUTTON 9 @ GUN4IR Pro Micro #2", "the second gun's START heard");
    bind_listen_cancel();
    const bool none[SDL_SCANCODE_COUNT] = {};
    check(!bind_held(P2_START, none), "not held");
    SDL_SetJoystickVirtualButton(gun[0], 9, true);
    SDL_UpdateJoysticks();
    check(!bind_held(P2_START, none), "the first gun's button is not it");
    SDL_SetJoystickVirtualButton(gun[1], 9, true);
    SDL_UpdateJoysticks();
    check(bind_held(P2_START, none) && bind_held(P2_START, none), "the second gun's is");
    check(!bind_held(P1_START, none), "player 1's START is not");
    SDL_SetJoystickVirtualButton(gun[0], 9, false); SDL_SetJoystickVirtualButton(gun[1], 9, false);
    SDL_UpdateJoysticks();
    bind_press_joy(unsigned(SDL_GetJoystickID(gun[0])), 9);
    check(!bind_held(P2_START, none), "a tap of the first gun's button: not it");
    bind_press_joy(unsigned(SDL_GetJoystickID(gun[1])), 9);
    check(bind_held(P2_START, none), "a tap of the second gun's: player 2's START, let go already (issue #77)");
    bind_press_frame(false);
    bind_close_joysticks();
    for (SDL_Joystick *g : gun) SDL_CloseJoystick(g);
    SDL_Quit();
  }
  else check(false, "SDL's joysticks");

  /* a mouse's or light gun's middle, 4 and 5 buttons (issue #77): named, heard from a given gun,
   * read through the window's reader; the trigger and the right button said and refused */
  bind_load_text("[keyboard]\np1_coin = mouse middle\np2_start = MOUSE 4 @ GUN4IR Pro Micro P2\np2_coin = MOUSE 7, MOUSE 5 @\n");
  check(is_mouse_input(bind_keys(P1_COIN)[0]) && bind_key_name(bind_keys(P1_COIN)[0]) == "MOUSE MIDDLE", "any mouse's middle button");
  check(bind_key_name(bind_keys(P2_START)[0]) == "MOUSE 4 @ GUN4IR Pro Micro P2", "a gun's button 4");
  check(keys_are(P2_COIN, -1), "not mouse buttons the game reads");
  check(bind_text().find("p2_start = MOUSE 4 @ GUN4IR Pro Micro P2\n") != std::string::npos, "written back");
  check(bind_takes_mouse_button(SDL_BUTTON_MIDDLE) && bind_takes_mouse_button(SDL_BUTTON_X1) && !bind_takes_mouse_button(SDL_BUTTON_X2),
        "the buttons the actions have (the middle one stops reloading)");
  struct Reader { std::string dev; int button = -1; } held_now;
  bind_set_mouse_reader([](const std::string &d, int b, void *ctx) {
    const Reader &r = *static_cast<Reader *>(ctx);
    return r.button == b && (d.empty() || d == r.dev);
  }, &held_now);
  const bool no_keys[SDL_SCANCODE_COUNT] = {};
  held_now = {"GUN4IR Pro Micro P2", SDL_BUTTON_X1};
  check(bind_held(P2_START, no_keys) && !bind_held(P1_COIN, no_keys), "player 2's gun's button 4: player 2's START");
  held_now = {"GUN4IR Pro Micro P1", SDL_BUTTON_MIDDLE};
  check(bind_held(P1_COIN, no_keys) && !bind_held(P2_START, no_keys), "any mouse's middle button: player 1's COIN");
  bind_load_text("");
  check(!bind_takes_mouse_button(SDL_BUTTON_MIDDLE), "by default the middle button reloads");
  bind_listen(P2_START);
  SDL_Delay(200);
  bind_take_mouse(SDL_BUTTON_LEFT, "GUN4IR Pro Micro P2");
  check(bind_listening() && bind_listen_hint().find(L"left button (GUN4IR Pro Micro P2): the gun's trigger") != std::wstring::npos,
        "the trigger: said, still listening");
  bind_take_key(SDL_SCANCODE_1);
  check(bind_listening() && bind_listen_hint().find(L"key 1: always PLAYER 1 START") != std::wstring::npos, "1: said whose it is");
  bind_take_mouse(SDL_BUTTON_X2, "GUN4IR Pro Micro P2");
  check(bind_key_name(bind_keys(P2_START)[0]) == "MOUSE 5 @ GUN4IR Pro Micro P2", "the gun's button 5 taken");
  bind_listen_cancel();
  bind_set_mouse_reader(nullptr, nullptr);
  bind_load_text("");

  /* a gun's press over between two frames still puts a coin in / starts (issue #77): held for
   * BIND_PRESS_FRAMES game frames; the menu and the prompt forget it */
  bind_press_key(SDL_SCANCODE_5);
  int frames = 0;
  while (bind_held(P1_COIN, no_keys) && frames < 20) { frames++; bind_press_frame(true); }
  check(frames == BIND_PRESS_FRAMES && !bind_held(P2_COIN, no_keys) && !bind_held(P1_START, no_keys), "a tap of 5: player 1's coin, a few frames");
  bind_press_key(SDL_SCANCODE_A);
  check(!bind_held(P1_COIN, no_keys) && !bind_held(P1_START, no_keys), "a key of nobody's COIN or START: nothing");
  bind_load_text("[keyboard]\np2_start = MOUSE MIDDLE @ GUN4IR Pro Micro #2\np1_coin = MOUSE 4\n");
  bind_press_mouse(SDL_BUTTON_MIDDLE, "GUN4IR Pro Micro #1");
  check(!bind_held(P2_START, no_keys), "the other gun's middle button: not player 2's START");
  bind_press_mouse(SDL_BUTTON_MIDDLE, "GUN4IR Pro Micro #2");
  bind_press_mouse(SDL_BUTTON_X1, "");
  check(bind_held(P2_START, no_keys) && bind_held(P1_COIN, no_keys), "a tap of the gun's middle button, of any mouse's button 4");
  bind_press_frame(false);
  check(!bind_held(P2_START, no_keys) && !bind_held(P1_COIN, no_keys), "the menu forgets them");
  bind_listen(P1_START);
  bind_press_key(SDL_SCANCODE_1);
  bind_listen_cancel();
  check(!bind_held(P1_START, no_keys), "a press the prompt heard: not a start");
  bind_load_text("");

  printf(failures ? "bindings: %d FAILED\n" : "bindings: all passed\n", failures);
  return failures ? 1 : 0;
}
