/* The players' keys (bindings.h), from Sega Rally 2's src/runtime/bindings.cpp */
#include "bindings.h"
#include <SDL3/SDL_joystick.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr double SETTLE = 0.15;     /* the key that chose the row is let go first */
constexpr double LISTEN_FOR = 8.0;  /* then it gives up */
constexpr double SHOW_DONE = 1.1;   /* a key taken: shown a moment */
constexpr double SHOW_NOTE = 3.0;   /* longer when it was another action's (the other player's, often): read what moved */

struct ActInfo
{
  const char *key;      /* in controls.ini, after p1_ / p2_ */
  const wchar_t *label; /* the row */
};
const ActInfo ACT[ACTS_PER_PLAYER] = {{"up", L"AIM UP"},   {"down", L"AIM DOWN"}, {"left", L"AIM LEFT"}, {"right", L"AIM RIGHT"},
                                      {"shoot", L"SHOOT"}, {"reload", L"RELOAD"}, {"coin", L"COIN"},     {"start", L"START"}};

/* today's keys: player 2 the arrows, Right Ctrl and Right Shift; player 1 the mouse alone */
const int KEY_DEFAULT[ACT_COUNT][BIND_SLOTS] = {
    {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1},
    {SDL_SCANCODE_UP, -1}, {SDL_SCANCODE_DOWN, -1}, {SDL_SCANCODE_LEFT, -1}, {SDL_SCANCODE_RIGHT, -1},
    {SDL_SCANCODE_RCTRL, -1}, {SDL_SCANCODE_RSHIFT, -1}, {-1, -1}, {-1, -1}};

/* COIN and START's own key, always theirs (-1: an action without one) */
int fixed_key(int act)
{
  switch (act)
  {
  case P1_COIN: return SDL_SCANCODE_5;
  case P1_START: return SDL_SCANCODE_1;
  case P2_COIN: return SDL_SCANCODE_6;
  case P2_START: return SDL_SCANCODE_2;
  default: return -1;
  }
}

/* The game's own keys, not given to an action: the pause, the coins and starts, the cabinet's
 * test and service, 3D RESOLUTION, the snapshot, full screen, the turbo and the volume */
bool reserved_key(int sc)
{
  switch (sc)
  {
  case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_F2: case SDL_SCANCODE_F3: case SDL_SCANCODE_F9: case SDL_SCANCODE_F11:
  case SDL_SCANCODE_1: case SDL_SCANCODE_2: case SDL_SCANCODE_5: case SDL_SCANCODE_6: case SDL_SCANCODE_9:
  case SDL_SCANCODE_TAB: case SDL_SCANCODE_EQUALS: case SDL_SCANCODE_MINUS: case SDL_SCANCODE_KP_PLUS: case SDL_SCANCODE_KP_MINUS:
    return true;
  default: return false;
  }
}

struct Layout { int key[ACT_COUNT][BIND_SLOTS]; };
Layout g_lay;
bool g_loaded = false;
std::string g_path;   /* controls.ini ("": none, nothing written) */

/* ---- Joysticks' buttons (issue #77), as Sega Rally 2's wheel.cpp names their devices ---- */

constexpr int JOY_BUTTONS = 256;              /* an input: JOY_INPUT + device * JOY_BUTTONS + button */
std::vector<std::string> g_joy_devs;          /* the devices named in controls.ini or chosen, as written there */
std::vector<SDL_Joystick *> g_joys;           /* every joystick plugged in, opened */

std::string lower(std::string s)
{
  for (char &c : s) c = char(tolower((unsigned char)c));
  return s;
}

/* A device as controls.ini names it: VID:PID (hex), or part of its name in any case */
bool joy_matches_plain(SDL_JoystickID id, const std::string &want)
{
  if (want.empty()) return false;
  unsigned vid = 0, pid = 0;
  char extra = 0;
  if (sscanf(want.c_str(), "%4x:%4x%c", &vid, &pid, &extra) == 2)
    return SDL_GetJoystickVendorForID(id) == vid && SDL_GetJoystickProductForID(id) == pid;
  const char *n = SDL_GetJoystickNameForID(id);
  return lower(n ? n : "").find(lower(want)) != std::string::npos;
}

/* "name #2": the second of the devices that match "name", in the order SDL found them */
bool joy_matches(SDL_JoystickID id, const std::string &want)
{
  const size_t hash = want.rfind('#');
  const int n = hash != std::string::npos && hash + 1 < want.size() ? atoi(want.c_str() + hash + 1) : 0;
  if (n < 1) return joy_matches_plain(id, want);
  std::string base = want.substr(0, hash);
  while (!base.empty() && base.back() == ' ') base.pop_back();
  if (!joy_matches_plain(id, base)) return false;
  int count = 0, nth = 0;
  SDL_JoystickID *ids = SDL_GetJoysticks(&count);
  for (int i = 0; ids && i < count; i++)
    if (ids[i] <= id && joy_matches_plain(ids[i], base)) nth++;
  SDL_free(ids);
  return nth == n;
}

/* How controls.ini names a device: its name, with #N when another has the same */
std::string joy_device_name(SDL_JoystickID id)
{
  const char *n = SDL_GetJoystickNameForID(id);
  std::string name = n && *n ? n : "";
  for (char &c : name)
    if (c == ',' || c == ';') c = ' ';   /* (controls.ini's separators) */
  if (name.empty())
  {
    char vp[16];
    snprintf(vp, sizeof vp, "%04X:%04X", SDL_GetJoystickVendorForID(id), SDL_GetJoystickProductForID(id));
    return vp;
  }
  int count = 0, alike = 0, nth = 0;
  SDL_JoystickID *ids = SDL_GetJoysticks(&count);
  for (int i = 0; ids && i < count; i++)
  {
    const char *o = SDL_GetJoystickNameForID(ids[i]);
    if (!o || strcmp(o, n) != 0) continue;
    alike++;
    if (ids[i] <= id) nth++;
  }
  SDL_free(ids);
  return alike > 1 ? name + " #" + std::to_string(nth) : name;
}

int joy_input(const std::string &device, int button)
{
  if (button < 0 || button >= JOY_BUTTONS) return -1;
  size_t d = 0;
  while (d < g_joy_devs.size() && g_joy_devs[d] != device) d++;
  if (d == g_joy_devs.size()) g_joy_devs.push_back(device);
  return JOY_INPUT + int(d) * JOY_BUTTONS + button;
}

const std::string &joy_device(int input) { return g_joy_devs[size_t((input - JOY_INPUT) / JOY_BUTTONS)]; }
int joy_button(int input) { return (input - JOY_INPUT) % JOY_BUTTONS; }

/* ---- Mice's buttons (issue #77) ---- */

constexpr int MOUSE_BUTTONS = 8;              /* an input: MOUSE_INPUT + device * MOUSE_BUTTONS + SDL's button */
std::vector<std::string> g_mouse_devs = {""}; /* the mice named, as controls.ini writes them ("": any) */
bool (*g_mouse_held)(const std::string &, int, void *) = nullptr;
void *g_mouse_ctx = nullptr;

int mouse_input(const std::string &device, int button)
{
  if (button != SDL_BUTTON_MIDDLE && button != SDL_BUTTON_X1 && button != SDL_BUTTON_X2) return -1;
  size_t d = 0;
  while (d < g_mouse_devs.size() && g_mouse_devs[d] != device) d++;
  if (d == g_mouse_devs.size()) g_mouse_devs.push_back(device);
  if (MOUSE_INPUT + int(d + 1) * MOUSE_BUTTONS > JOY_INPUT) return -1;
  return MOUSE_INPUT + int(d) * MOUSE_BUTTONS + button;
}
const std::string &mouse_device(int input) { return g_mouse_devs[size_t((input - MOUSE_INPUT) / MOUSE_BUTTONS)]; }
int mouse_button(int input) { return (input - MOUSE_INPUT) % MOUSE_BUTTONS; }
std::string mouse_button_name(int b) { return b == SDL_BUTTON_MIDDLE ? "MIDDLE" : b == SDL_BUTTON_X1 ? "4" : b == SDL_BUTTON_X2 ? "5" : std::to_string(b); }

bool mouse_held(int input)
{
  if (!is_mouse_input(input) || size_t((input - MOUSE_INPUT) / MOUSE_BUTTONS) >= g_mouse_devs.size()) return false;
  if (g_mouse_held) return g_mouse_held(mouse_device(input), mouse_button(input), g_mouse_ctx);
  float x, y;
  return mouse_device(input).empty() && (SDL_GetGlobalMouseState(&x, &y) & SDL_BUTTON_MASK(mouse_button(input)));
}

bool joy_held(int input)
{
  if (!is_joy_input(input) || size_t((input - JOY_INPUT) / JOY_BUTTONS) >= g_joy_devs.size()) return false;
  for (SDL_Joystick *j : g_joys)
    if (joy_matches(SDL_GetJoystickID(j), joy_device(input)) && SDL_GetJoystickButton(j, joy_button(input))) return true;
  return false;
}

/* ---- Names: controls.ini's (Sega Rally 2's), and the rows' ---- */

struct KeyName { int sc; const char *name; };
const KeyName KEY_NAMES[] = {
    {SDL_SCANCODE_LEFT, "LEFT"}, {SDL_SCANCODE_RIGHT, "RIGHT"}, {SDL_SCANCODE_UP, "UP"}, {SDL_SCANCODE_DOWN, "DOWN"},
    {SDL_SCANCODE_SPACE, "SPACE"}, {SDL_SCANCODE_RETURN, "ENTER"}, {SDL_SCANCODE_TAB, "TAB"}, {SDL_SCANCODE_BACKSPACE, "BACKSPACE"},
    {SDL_SCANCODE_LSHIFT, "LEFT SHIFT"}, {SDL_SCANCODE_RSHIFT, "RIGHT SHIFT"}, {SDL_SCANCODE_LCTRL, "LEFT CTRL"},
    {SDL_SCANCODE_RCTRL, "RIGHT CTRL"}, {SDL_SCANCODE_LALT, "LEFT ALT"}, {SDL_SCANCODE_RALT, "RIGHT ALT"},
    {SDL_SCANCODE_CAPSLOCK, "CAPS LOCK"}, {SDL_SCANCODE_INSERT, "INSERT"}, {SDL_SCANCODE_DELETE, "DELETE"},
    {SDL_SCANCODE_HOME, "HOME"}, {SDL_SCANCODE_END, "END"}, {SDL_SCANCODE_PAGEUP, "PAGE UP"}, {SDL_SCANCODE_PAGEDOWN, "PAGE DOWN"},
    {SDL_SCANCODE_ESCAPE, "ESC"}, {SDL_SCANCODE_KP_MULTIPLY, "NUM *"}, {SDL_SCANCODE_KP_PLUS, "NUM +"}, {SDL_SCANCODE_KP_MINUS, "NUM -"},
    {SDL_SCANCODE_KP_PERIOD, "NUM ."}, {SDL_SCANCODE_KP_DIVIDE, "NUM /"}, {SDL_SCANCODE_KP_ENTER, "NUM ENTER"},
    /* the signs, by their place (Windows' VK_OEM_ names, as Sega Rally 2 keeps them) */
    {SDL_SCANCODE_SEMICOLON, "OEM 1"}, {SDL_SCANCODE_EQUALS, "OEM PLUS"}, {SDL_SCANCODE_COMMA, "OEM COMMA"},
    {SDL_SCANCODE_MINUS, "OEM MINUS"}, {SDL_SCANCODE_PERIOD, "OEM PERIOD"}, {SDL_SCANCODE_SLASH, "OEM 2"},
    {SDL_SCANCODE_GRAVE, "OEM 3"}, {SDL_SCANCODE_LEFTBRACKET, "OEM 4"}, {SDL_SCANCODE_BACKSLASH, "OEM 5"},
    {SDL_SCANCODE_RIGHTBRACKET, "OEM 6"}, {SDL_SCANCODE_APOSTROPHE, "OEM 7"}, {SDL_SCANCODE_NONUSBACKSLASH, "OEM 102"}};

bool same(const std::string &a, const std::string &b)
{
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++)
    if (toupper((unsigned char)a[i]) != toupper((unsigned char)b[i])) return false;
  return true;
}

bool is_sign(int sc) { return sc >= SDL_SCANCODE_LEFTBRACKET && sc <= SDL_SCANCODE_SLASH && sc != SDL_SCANCODE_EQUALS && sc != SDL_SCANCODE_MINUS; }

std::wstring widen(const std::string &s) { return std::wstring(s.begin(), s.end()); }

/* The row's name of a key: the keyboard's own for the signs (a Spanish one's Ñ...) */
std::wstring key_label(int sc)
{
  if (is_mouse_input(sc))   /* as a joystick's below */
  {
    std::string dev = mouse_device(sc), nth;
    if (const size_t hash = dev.rfind(" #"); hash != std::string::npos) nth = dev.substr(hash), dev.resize(hash);
    if (dev.size() > 20) dev.resize(20);
    while (!dev.empty() && dev.back() == ' ') dev.pop_back();
    for (char &c : dev) c = char(toupper((unsigned char)c));
    return widen((dev.empty() ? "" : dev + nth + " ") + "MOUSE " + mouse_button_name(mouse_button(sc)));
  }
  if (is_joy_input(sc))   /* the device's name cut short (the row is narrow: 20 letters), its #2 kept */
  {
    std::string dev = joy_device(sc), nth;
    if (const size_t hash = dev.rfind(" #"); hash != std::string::npos) nth = dev.substr(hash), dev.resize(hash);
    if (dev.size() > 20) dev.resize(20);
    while (!dev.empty() && dev.back() == ' ') dev.pop_back();
    for (char &c : dev) c = char(toupper((unsigned char)c));
    return widen(dev + nth + " BUTTON " + std::to_string(joy_button(sc)));
  }
  if (is_sign(sc) || sc == SDL_SCANCODE_NONUSBACKSLASH)
    if (const SDL_Keycode k = SDL_GetKeyFromScancode(SDL_Scancode(sc), SDL_KMOD_NONE, false); k > 32 && k < 0x2000)
    {
      wchar_t c = wchar_t(k);
      if (c >= L'a' && c <= L'z') c = wchar_t(c - 32);
      else if (c >= 0xE0 && c <= 0xFE && c != 0xF7) c = wchar_t(c - 32);   /* (Latin-1: ñ -> Ñ, ç -> Ç) */
      return std::wstring(1, c);
    }
  if (sc == SDL_SCANCODE_EQUALS) return L"+";
  if (sc == SDL_SCANCODE_MINUS) return L"-";
  return widen(bind_key_name(sc));
}

std::string names(const int *in, const char *sep)
{
  std::string out;
  for (int s = 0; s < BIND_SLOTS; s++)
  {
    if (in[s] < 0) continue;
    if (!out.empty()) out += sep;
    out += bind_key_name(in[s]);
  }
  return out;
}

std::wstring labels(int act, const int *in)
{
  std::wstring out;
  if (fixed_key(act) >= 0) out = key_label(fixed_key(act));
  for (int s = 0; s < BIND_SLOTS; s++)
  {
    if (in[s] < 0) continue;
    if (!out.empty()) out += L" / ";
    out += key_label(in[s]);
  }
  return out.empty() ? L"NONE" : out;
}

std::wstring act_name(int act)
{
  return std::wstring(act < ACTS_PER_PLAYER ? L"PLAYER 1 " : L"PLAYER 2 ") + ACT[act % ACTS_PER_PLAYER].label;
}

std::string ini_key(int act) { return std::string(act < ACTS_PER_PLAYER ? "p1_" : "p2_") + ACT[act % ACTS_PER_PLAYER].key; }

/* ---- controls.ini ---- */

std::string trimmed(std::string s)
{
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
  return s;
}

void defaults(Layout &l)
{
  for (int a = 0; a < ACT_COUNT; a++)
    for (int s = 0; s < BIND_SLOTS; s++) l.key[a][s] = KEY_DEFAULT[a][s];
}

void parse(const std::string &text)
{
  defaults(g_lay);
  bool keyboard = false;   /* in [keyboard] */
  size_t from = 0;
  while (from < text.size())
  {
    size_t nl = text.find('\n', from);
    std::string l = trimmed(text.substr(from, nl == std::string::npos ? std::string::npos : nl - from));
    from = nl == std::string::npos ? text.size() : nl + 1;
    if (l.empty() || l[0] == ';' || l[0] == '#') continue;
    if (l[0] == '[') { keyboard = same(l, "[keyboard]"); continue; }
    const size_t eq = l.find('=');
    if (!keyboard || eq == std::string::npos) continue;
    const std::string k = trimmed(l.substr(0, eq)), v = trimmed(l.substr(eq + 1));
    for (int a = 0; a < ACT_COUNT; a++)
    {
      if (!same(k, ini_key(a))) continue;
      int *in = g_lay.key[a];
      std::fill(in, in + BIND_SLOTS, -1);   /* (empty: nothing) */
      int s = 0;
      size_t at = 0;
      while (at <= v.size() && s < BIND_SLOTS)
      {
        const size_t comma = v.find(',', at);
        const std::string name = trimmed(v.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
        const int code = name.empty() ? -1 : bind_key_from_name(name);
        if (code >= 0 && (code >= MOUSE_INPUT || !reserved_key(code)) && std::find(in, in + s, code) == in + s) in[s++] = code;
        if (comma == std::string::npos) break;
        at = comma + 1;
      }
    }
  }
  g_loaded = true;
}

void save()
{
  if (g_path.empty()) return;
  if (FILE *f = fopen(g_path.c_str(), "wb"))
  {
    const std::string t = bind_text();
    fwrite(t.data(), 1, t.size(), f);
    fclose(f);
  }
}

Layout &lay()
{
  if (!g_loaded) parse("");
  return g_lay;
}

/* ---- Listening for a key ---- */

double now_s()
{
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

struct Listen
{
  bool on = false;
  int act = -1;
  double since = 0;
  std::wstring reject;          /* a key the game keeps: said, still listening */
  std::wstring done, note;      /* just taken, and what it took from */
  double done_at = -1;
} g_l;

/* Gives `input` to `act` alone. It leaves any other action it was on; one left with nothing gets
 * what `act` had (they swap). Returns what to say about it */
std::wstring assign(int act, int input)
{
  int(*t)[BIND_SLOTS] = lay().key;
  int old[BIND_SLOTS];
  std::copy(t[act], t[act] + BIND_SLOTS, old);
  std::wstring note;
  for (int a = 0; a < ACT_COUNT; a++)
  {
    if (a == act) continue;
    bool had = false;
    for (int s = 0; s < BIND_SLOTS; s++)
      if (t[a][s] == input) t[a][s] = -1, had = true;
    if (!had) continue;
    std::sort(t[a], t[a] + BIND_SLOTS, [](int x, int y) { return (x >= 0) > (y >= 0); });   /* what is left first */
    const std::wstring what = key_label(input);
    if (t[a][0] < 0 && fixed_key(a) < 0)   /* left with nothing: it takes the old ones (but not `input`) */
    {
      int s = 0;
      for (int o : old)
        if (o >= 0 && o != input) t[a][s++] = o;
      note = what + L" was " + act_name(a) + L"'s: " + act_name(a) + L" is now " + labels(a, t[a]);
    }
    else note = what + L" was also " + act_name(a) + L"'s: " + act_name(a) + L" keeps " + labels(a, t[a]);
  }
  t[act][0] = input;   /* the action's key now (a second one: in controls.ini, by hand) */
  for (int s = 1; s < BIND_SLOTS; s++) t[act][s] = -1;
  return note;
}

void expire()
{
  if (!g_l.on) return;
  const double now = now_s();
  if (g_l.done_at >= 0 ? now - g_l.done_at >= (g_l.note.empty() ? SHOW_DONE : SHOW_NOTE) : now - g_l.since >= LISTEN_FOR) g_l = Listen{};
}

void take(int input);   /* the input heard becomes the action's */

}  // namespace

std::string bind_key_name(int sc)
{
  if (is_mouse_input(sc))
    return size_t((sc - MOUSE_INPUT) / MOUSE_BUTTONS) < g_mouse_devs.size()
               ? "MOUSE " + mouse_button_name(mouse_button(sc)) + (mouse_device(sc).empty() ? "" : " @ " + mouse_device(sc))
               : "";
  if (is_joy_input(sc))
    return size_t((sc - JOY_INPUT) / JOY_BUTTONS) < g_joy_devs.size() ? "BUTTON " + std::to_string(joy_button(sc)) + " @ " + joy_device(sc) : "";
  if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return std::string(1, char('A' + sc - SDL_SCANCODE_A));
  if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return std::string(1, char('1' + sc - SDL_SCANCODE_1));
  if (sc == SDL_SCANCODE_0) return "0";
  if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return "NUM " + std::to_string(sc - SDL_SCANCODE_KP_1 + 1);
  if (sc == SDL_SCANCODE_KP_0) return "NUM 0";
  if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return "F" + std::to_string(sc - SDL_SCANCODE_F1 + 1);
  if (sc >= SDL_SCANCODE_F13 && sc <= SDL_SCANCODE_F24) return "F" + std::to_string(sc - SDL_SCANCODE_F13 + 13);
  for (const KeyName &k : KEY_NAMES)
    if (k.sc == sc) return k.name;
  return "SCANCODE " + std::to_string(sc);
}

int bind_key_from_name(const std::string &name)
{
  const std::string s = trimmed(name);
  if (lower(s).rfind("mouse ", 0) == 0)   /* MOUSE 4 @ GUN4IR Pro Micro P2, MOUSE MIDDLE */
  {
    const size_t at = s.find('@');
    const std::string b = lower(trimmed(s.substr(6, at == std::string::npos ? std::string::npos : at - 6)));
    const std::string dev = at == std::string::npos ? "" : trimmed(s.substr(at + 1));
    const int button = b == "middle" ? SDL_BUTTON_MIDDLE : b == "4" ? SDL_BUTTON_X1 : b == "5" ? SDL_BUTTON_X2 : -1;
    return at != std::string::npos && dev.empty() ? -1 : mouse_input(dev, button);
  }
  if (const size_t at = s.find('@'); at != std::string::npos)   /* BUTTON 9 @ GUN4IR Pro Micro */
  {
    const std::string b = trimmed(s.substr(0, at)), dev = trimmed(s.substr(at + 1));
    char *end = nullptr;
    const long n = lower(b).rfind("button ", 0) == 0 ? strtol(b.c_str() + 7, &end, 10) : -1;
    return n >= 0 && end && *end == 0 && !dev.empty() ? joy_input(dev, int(n)) : -1;
  }
  if (s.rfind("SCANCODE ", 0) == 0 || s.rfind("scancode ", 0) == 0)
  {
    const int sc = atoi(s.c_str() + 9);
    return sc > 0 && sc < SDL_SCANCODE_COUNT ? sc : -1;
  }
  for (int sc = 1; sc < SDL_SCANCODE_COUNT; sc++)
    if (bind_key_name(sc).rfind("SCANCODE ", 0) != 0 && same(bind_key_name(sc), s)) return sc;
  return -1;
}

void bind_load_text(const std::string &text) { parse(text); }

std::string bind_text()
{
  std::string t =
      "; Nico VC2: the keyboard's keys for the two players.\n"
      "; OPTIONS > CONTROLS sets them: choose an action and press the key.\n"
      "; They can be edited here too: up to two for an action, with a comma between\n"
      "; them; empty for none; a line taken out goes back to its default.\n"
      "; Kept for the game whatever is here: Esc (pause), 5 / 1 (coin, start; 6 / 2\n"
      "; player 2's: coin and start below are keys besides those), F2 / 9 (test,\n"
      "; service), F3, F9, F11, Tab and + / -. Mice, light guns and gamepads keep their\n"
      "; own buttons. Names: A..Z, 0..9, NUM 0..NUM 9, F1..F24, LEFT, RIGHT, UP, DOWN,\n"
      "; SPACE, ENTER, BACKSPACE, LEFT / RIGHT SHIFT, CTRL and ALT, INSERT, DELETE,\n"
      "; HOME, END, PAGE UP, PAGE DOWN, NUM * + - . / ENTER, OEM 1..OEM 7 (the signs).\n"
      "; A joystick's button too (a light gun's in gamepad mode, a GUN4IR's START):\n"
      "; BUTTON 9 @ name, the name being part of the device's, or its VID:PID, with\n"
      "; #2 after it for the second of two alike; for example p1_start = BUTTON 9 @ GUN4IR\n"
      "; And a mouse's or light gun's MOUSE MIDDLE, MOUSE 4, MOUSE 5, of any mouse or, with\n"
      "; @ name, of that one; for example p2_start = MOUSE 4 @ GUN4IR Pro Micro P2\n"
      "\n[keyboard]\n";
  for (int a = 0; a < ACT_COUNT; a++)
  {
    if (a == ACTS_PER_PLAYER) t += "\n";
    t += ini_key(a) + " = " + names(lay().key[a], ", ") + "\n";
  }
  return t;
}

void bind_init(const std::string &path)
{
  g_path = path;
  std::string text;
  bool found = false;
  if (FILE *f = fopen(path.c_str(), "rb"))
  {
    found = true;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
    fclose(f);
  }
  parse(text);
  if (!found) save();   /* the defaults, to be edited by hand too */
}

const int *bind_keys(int act) { return lay().key[std::clamp(act, 0, ACT_COUNT - 1)]; }

/* ---- COIN and START from the presses (issue #77) ---- */

int g_pressed[ACT_COUNT] = {};   /* game frames left of a press of the action's keys or buttons */
const int PRESS_ACTS[] = {P1_COIN, P1_START, P2_COIN, P2_START};

template <class Match> void press(Match match)
{
  if (g_l.on) return;   /* listening: the press is the row's */
  for (int act : PRESS_ACTS)
  {
    bool hit = match(fixed_key(act));
    for (int s = 0; s < BIND_SLOTS && !hit; s++)
      if (const int in = lay().key[act][s]; in >= 0) hit = match(in);
    if (hit) g_pressed[act] = BIND_PRESS_FRAMES;
  }
}

void bind_press_key(int sc) { press([&](int in) { return in >= 0 && in == sc; }); }

void bind_press_joy(unsigned joystick_id, int button)
{
  press([&](int in) { return is_joy_input(in) && joy_button(in) == button && joy_matches(SDL_JoystickID(joystick_id), joy_device(in)); });
}

void bind_press_mouse(int sdl_button, const std::string &device)
{
  /* the device as controls.ini names it ("" any mouse), in the name the press came with */
  press([&](int in) {
    return is_mouse_input(in) && mouse_button(in) == sdl_button &&
           (mouse_device(in).empty() || (!device.empty() && lower(device).find(lower(mouse_device(in))) != std::string::npos));
  });
}

void bind_press_frame(bool in_game)
{
  for (int &f : g_pressed) f = in_game && f > 0 ? f - 1 : 0;
}

bool bind_held(int act, const bool *keys)
{
  if (!keys || act < 0 || act >= ACT_COUNT) return false;
  if (g_l.on && g_l.done_at < 0) return false;   /* listening: the keys are the menu's */
  if (g_pressed[act] > 0) return true;           /* pressed since the last frame, maybe let go already */
  if (fixed_key(act) >= 0 && keys[fixed_key(act)]) return true;
  for (int s = 0; s < BIND_SLOTS; s++)
    if (const int sc = lay().key[act][s]; sc >= 0 && (is_joy_input(sc) ? joy_held(sc) : is_mouse_input(sc) ? mouse_held(sc) : keys[sc])) return true;
  return false;
}

void bind_joystick_event(const SDL_Event &e)
{
  if (e.type == SDL_EVENT_JOYSTICK_ADDED)
  {
    for (SDL_Joystick *j : g_joys)
      if (SDL_GetJoystickID(j) == e.jdevice.which) return;
    if (SDL_Joystick *j = SDL_OpenJoystick(e.jdevice.which))
    {
      g_joys.push_back(j);
      printf("[controls] joystick: %s\n", joy_device_name(e.jdevice.which).c_str());
    }
  }
  if (e.type == SDL_EVENT_JOYSTICK_REMOVED)
    for (size_t i = 0; i < g_joys.size(); i++)
      if (SDL_GetJoystickID(g_joys[i]) == e.jdevice.which) { SDL_CloseJoystick(g_joys[i]); g_joys.erase(g_joys.begin() + long(i)); break; }
}

void bind_set_mouse_reader(bool (*held)(const std::string &, int, void *), void *ctx)
{
  g_mouse_held = held;
  g_mouse_ctx = ctx;
}

bool bind_takes_mouse_button(int sdl_button)
{
  for (int a = 0; a < ACT_COUNT; a++)
    for (int s = 0; s < BIND_SLOTS; s++)
      if (const int in = lay().key[a][s]; is_mouse_input(in) && mouse_button(in) == sdl_button) return true;
  return false;
}

void bind_close_joysticks()
{
  for (SDL_Joystick *j : g_joys) SDL_CloseJoystick(j);
  g_joys.clear();
}

std::vector<BindRow> bind_rows()
{
  expire();
  std::vector<BindRow> rows;
  for (int a = 0; a < ACT_COUNT; a++)
  {
    const int p = a / ACTS_PER_PLAYER, a0 = a % ACTS_PER_PLAYER;
    const int *in = lay().key[a];
    const bool any = in[0] >= 0 || in[1] >= 0;
    BindRow r;
    r.label = ACT[a0].label;
    r.value = labels(a, in);
    const std::wstring who = p ? L"Player 2" : L"Player 1";
    if (a0 <= P1_RIGHT)
      r.hint = who + L"'s sight moves while it is held, as fast as GAMEPAD SPEED sets.  With two light guns (SECOND MOUSE) the guns aim";
    else if (a0 == P1_SHOOT) r.hint = who + L" shoots, as the trigger of their gun";
    else if (a0 == P1_RELOAD) r.hint = who + L" reloads, as a shot off the screen";
    else
      r.hint = widen(bind_key_name(fixed_key(a))) + (a0 == P1_COIN ? L" always puts " : L" always starts ") + (p ? L"player 2's" : L"player 1's") +
               (a0 == P1_COIN ? L" coin in" : L" game") + L" (light guns and J-PAC send it): a key chosen here works besides it";
    r.hint += any ? L".  Choose it and press another key or button to change it; Delete or R clears it"
                  : L".  Choose it and press the key, or a light gun's or joystick's button, you want for it";
    r.hint += L".  A key taken from another action leaves it there; if that one is left with nothing they swap";
    rows.push_back(r);
  }
  return rows;
}

bool bind_is_default(int player)
{
  for (int a = 0; a < ACT_COUNT; a++)
    if (player < 0 || a / ACTS_PER_PLAYER == player)
    for (int s = 0; s < BIND_SLOTS; s++)
      if (lay().key[a][s] != KEY_DEFAULT[a][s]) return false;
  return true;
}

void bind_listen(int act)
{
  if (act < 0 || act >= ACT_COUNT) return;
  g_l = Listen{};
  g_l.on = true;
  g_l.act = act;
  g_l.since = now_s();
}

bool bind_listening()
{
  expire();
  return g_l.on && g_l.done_at < 0;
}

int bind_listen_act()
{
  expire();
  return g_l.on ? g_l.act : -1;
}

std::wstring bind_listen_text()
{
  expire();
  if (!g_l.on) return L"";
  if (g_l.done_at >= 0) return g_l.done;
  const int left = int(LISTEN_FOR - (now_s() - g_l.since) + 0.999);
  return L"PRESS A KEY OR BUTTON...  " + std::to_wstring(std::max(left, 1));
}

std::wstring bind_listen_hint()
{
  expire();
  if (!g_l.on) return L"";
  if (g_l.done_at >= 0) return g_l.note.empty() ? L"Saved in controls.ini, beside the game" : g_l.note;
  return (g_l.reject.empty() ? L"" : g_l.reject + L".  ") + L"Press the key or button for " + act_name(g_l.act) +
         L": a key, a gamepad's or joystick's button, or a mouse's or light gun's middle, 4 or 5 button.  Esc cancels.  Esc, 1, 2, 5, 6, 9, F2, F3, F9, F11, Tab and + / - stay the game's";
}

void bind_listen_cancel() { g_l = Listen{}; }

void bind_take_key(int sc)
{
  if (!g_l.on || g_l.done_at >= 0 || now_s() - g_l.since < SETTLE || sc <= 0 || sc >= SDL_SCANCODE_COUNT) return;
  if (reserved_key(sc) || sc == fixed_key(g_l.act))
  {
    int owner = -1;   /* 1, 2, 5, 6: another action's own key */
    for (int a = 0; a < ACT_COUNT; a++)
      if (fixed_key(a) == sc) owner = a;
    g_l.reject = L"That was the key " + key_label(sc) +
                 (sc == fixed_key(g_l.act) ? L": already this one's"
                  : owner >= 0             ? L": always " + act_name(owner) + L", choose another"
                                           : L": kept for the game, choose another");
    return;
  }
  take(sc);
}

void bind_take_mouse(int sdl_button, const std::string &device)
{
  if (!g_l.on || g_l.done_at >= 0 || now_s() - g_l.since < SETTLE) return;
  const std::wstring from = device.empty() ? L"" : L" (" + widen(device) + L")";
  if (sdl_button == SDL_BUTTON_LEFT || sdl_button == SDL_BUTTON_RIGHT)   /* said, still listening */
  {
    g_l.reject = (sdl_button == SDL_BUTTON_LEFT ? L"That was the mouse's left button" : L"That was the mouse's right button") + from +
                 (sdl_button == SDL_BUTTON_LEFT ? L": the gun's trigger, kept" : L": it reloads, kept") + L".  Press another";
    return;
  }
  if (const int in = mouse_input(device, sdl_button); in >= 0) take(in);
  else g_l.reject = L"That was the mouse's button " + std::to_wstring(sdl_button) + from + L": not one the game can read.  Press another";
}

void bind_take_joy(unsigned joystick_id, int button)
{
  if (!g_l.on || g_l.done_at >= 0 || now_s() - g_l.since < SETTLE) return;
  if (const int in = joy_input(joy_device_name(SDL_JoystickID(joystick_id)), button); in >= 0) take(in);
}

namespace {
void take(int sc)
{
  const std::wstring note = assign(g_l.act, sc);
  save();
  g_l.done = std::wstring(ACT[g_l.act % ACTS_PER_PLAYER].label) + L": " + key_label(sc);
  g_l.note = note;
  g_l.done_at = now_s();
  printf("[controls] %s = %s\n", ini_key(g_l.act).c_str(), names(lay().key[g_l.act], ", ").c_str());
}
}  // namespace

void bind_clear(int act)
{
  if (act < 0 || act >= ACT_COUNT) return;
  std::fill(lay().key[act], lay().key[act] + BIND_SLOTS, -1);
  save();
  printf("[controls] %s cleared\n", ini_key(act).c_str());
}

void bind_reset(int player)
{
  for (int a = 0; a < ACT_COUNT; a++)
    if (player < 0 || a / ACTS_PER_PLAYER == player)
      for (int s = 0; s < BIND_SLOTS; s++) lay().key[a][s] = KEY_DEFAULT[a][s];
  if (player >= 0)   /* the keys it got back leave the other player (a key is one action's) */
    for (int a = 0; a < ACT_COUNT; a++)
      if (a / ACTS_PER_PLAYER != player)
        for (int s = 0; s < BIND_SLOTS; s++)
          for (int d = player * ACTS_PER_PLAYER; d < (player + 1) * ACTS_PER_PLAYER; d++)
            if (lay().key[a][s] >= 0 && (lay().key[a][s] == KEY_DEFAULT[d][0] || lay().key[a][s] == KEY_DEFAULT[d][1])) lay().key[a][s] = -1;
  for (int a = 0; a < ACT_COUNT; a++)   /* what is left first */
    std::sort(lay().key[a], lay().key[a] + BIND_SLOTS, [](int x, int y) { return (x >= 0) > (y >= 0); });
  save();
  printf(player < 0 ? "[controls] the defaults\n" : "[controls] player %d's defaults\n", player + 1);
}
