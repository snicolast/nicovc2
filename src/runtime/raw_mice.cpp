/* RawMice (raw_mice.h): Windows only */
#include "raw_mice.h"
#include "bindings.h"
#ifdef _WIN32
extern "C" {                 /* (some MinGW headers leave it out) */
#include <hidsdi.h>
}
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cwchar>

static double seconds() { return double(SDL_GetTicksNS()) / 1e9; }

bool RawMice::start(SDL_Window *window)
{
  if (hwnd) return on = true;                          /* asked for before: only turned off since */
  hwnd = HWND(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
  if (!hwnd) return false;
  RAWINPUTDEVICE rid = {0x01, 0x02, 0, hwnd};          /* generic desktop, mouse; while the window has the focus */
  if (!RegisterRawInputDevices(&rid, 1, sizeof rid)) { hwnd = nullptr; return false; }
  SDL_SetWindowsMessageHook(hook, this);
  list_all();
  return on = true;
}

void RawMice::identify(Mouse &m)
{
  UINT len = 0;
  GetRawInputDeviceInfoW(m.device, RIDI_DEVICENAME, nullptr, &len);
  std::wstring path(len, L'\0');
  if (len && GetRawInputDeviceInfoW(m.device, RIDI_DEVICENAME, path.data(), &len) != UINT(-1))
  {
    path.resize(wcslen(path.c_str()));
    for (wchar_t c : path) m.path += char(tolower(c < 128 ? int(c) : '_'));
  }
  HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h != INVALID_HANDLE_VALUE)
  {
    wchar_t product[128] = {};
    if (HidD_GetProductString(h, product, sizeof product)) m.name = product;
    CloseHandle(h);
  }
  if (m.name.empty())                                  /* "VID 2341  PID 8042" from the path */
  {
    const size_t v = m.path.find("vid_"), p = m.path.find("pid_");
    if (v != std::string::npos && p != std::string::npos)
    {
      std::string ids = "VID " + m.path.substr(v + 4, 4) + "  PID " + m.path.substr(p + 4, 4);
      for (char &c : ids) c = char(toupper(c));
      m.name = std::wstring(ids.begin(), ids.end());
    }
    else m.name = L"Mouse";
  }
}

int RawMice::find(HANDLE device)
{
  for (size_t i = 0; i < mice.size(); i++)
    if (mice[i].device == device) return int(i);
  mice.push_back({device});
  const int i = int(mice.size() - 1);
  identify(mice[i]);
  for (int p = 0; p < 2; p++)                          /* a gun picked in GUN TEST is its player's at once */
    if (!saved[p].empty() && mice[i].path == saved[p] && owner[1 - p] != i) owner[p] = i;
  return i;
}

void RawMice::list_all()
{
  UINT n = 0;
  if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || !n) return;
  std::vector<RAWINPUTDEVICELIST> list(n);
  n = GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST));
  if (n == UINT(-1)) return;
  for (UINT i = 0; i < n; i++)
    if (list[i].dwType == RIM_TYPEMOUSE) find(list[i].hDevice);
}

void RawMice::set_saved(const std::string &p1, const std::string &p2)
{
  if (p1 != saved[0] || p2 != saved[1]) owner[0] = owner[1] = -1;   /* a new choice: from scratch */
  saved[0] = p1; saved[1] = p2;
  for (int p = 0; p < 2; p++)
  {
    if (saved[p].empty()) continue;
    owner[p] = -1;
    for (size_t i = 0; i < mice.size(); i++)
      if (mice[i].path == saved[p]) owner[p] = int(i);  /* the newest entry: plugged in again */
  }
  if (owner[0] >= 0 && owner[0] == owner[1]) owner[0] = -1;
  if (hwnd) list_all();                                /* a picked gun plugged in since the start */
}

std::vector<RawMice::Device> RawMice::devices()
{
  std::vector<Device> out;
  if (!hwnd) return out;
  static std::vector<RAWINPUTDEVICELIST> list;
  static double listed_at = -1;
  if (const double now = seconds(); listed_at < 0 || now - listed_at >= 0.25)
  {
    listed_at = now;
    UINT n = 0;
    list.clear();
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) == 0 && n)
    {
      list.resize(n);
      n = GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST));
      list.resize(n == UINT(-1) ? 0 : n);
    }
  }
  const RECT a = area();
  const float aw = float(std::max(a.right - a.left, 1L)), ah = float(std::max(a.bottom - a.top, 1L));
  for (const RAWINPUTDEVICELIST &d : list)
  {
    if (d.dwType != RIM_TYPEMOUSE) continue;
    const int i = find(d.hDevice);
    const Mouse &m = mice[i];
    if (m.path.find("rdp_mou") != std::string::npos) continue;   /* Remote Desktop's, never a real one */
    const std::vector<std::string> names = labels();   /* (find may have added it)  */
    Device o;
    o.path = m.path; o.name = m.name; o.absolute = m.absolute; o.has_pos = m.have_pos;
    o.x = float(m.x - a.left) / aw; o.y = float(m.y - a.top) / ah;
    o.trigger = m.left; o.reload = reloads(m, size_t(i), names); o.presses = m.presses; o.last_input = m.last_input;
    o.player = i == owner[0] ? 0 : i == owner[1] ? 1 : -1;
    out.push_back(o);
  }
  return out;
}

bool RawMice::hook(void *self, MSG *msg)
{
  if (msg->message == WM_INPUT) static_cast<RawMice *>(self)->input(HRAWINPUT(msg->lParam));
  return true;
}

RECT RawMice::area() const
{
  RECT rc{};
  GetClientRect(hwnd, &rc);
  POINT tl{0, 0};
  ClientToScreen(hwnd, &tl);
  return {tl.x, tl.y, tl.x + rc.right, tl.y + rc.bottom};
}

void RawMice::from_pointer(Mouse &m)
{
  POINT p;
  GetCursorPos(&p);
  m.x = p.x; m.y = p.y; m.have_pos = true;
}

void RawMice::input(HRAWINPUT handle)
{
  if (!on) return;
  RAWINPUT in;
  UINT size = sizeof in;
  if (GetRawInputData(handle, RID_INPUT, &in, &size, sizeof(RAWINPUTHEADER)) == UINT(-1) || in.header.dwType != RIM_TYPEMOUSE) return;
  if (!in.header.hDevice) return;                      /* no device: input sent by software */
  const RAWMOUSE &rm = in.data.mouse;
  events++;
  const int i = find(in.header.hDevice);
  Mouse &m = mice[i];
  m.last_input = seconds();
  if (owner[0] < 0 && owner[1] >= 0 && i != owner[1]) owner[0] = i;   /* only player 2's gun was picked */
  if (rm.usFlags & MOUSE_MOVE_ABSOLUTE)
  {
    m.absolute = true;
    /* 0..65535 over the primary monitor, or over the whole desktop */
    const bool desk = rm.usFlags & MOUSE_VIRTUAL_DESKTOP;
    const int left = desk ? GetSystemMetrics(SM_XVIRTUALSCREEN) : 0, top = desk ? GetSystemMetrics(SM_YVIRTUALSCREEN) : 0;
    m.x = left + MulDiv(rm.lLastX, GetSystemMetrics(desk ? SM_CXVIRTUALSCREEN : SM_CXSCREEN), 65535);
    m.y = top + MulDiv(rm.lLastY, GetSystemMetrics(desk ? SM_CYVIRTUALSCREEN : SM_CYSCREEN), 65535);
    m.have_pos = true;
  }
  else if (rm.lLastX || rm.lLastY)
  {
    if (!m.have_pos) from_pointer(m);
    const RECT a = area();
    m.x = SDL_clamp(m.x + rm.lLastX, a.left, a.right - 1);
    m.y = SDL_clamp(m.y + rm.lLastY, a.top, a.bottom - 1);
  }
  const USHORT b = rm.usButtonFlags;
  if (b & RI_MOUSE_LEFT_BUTTON_DOWN) { m.left = m.clicked = true; m.presses++; }
  if (b & RI_MOUSE_LEFT_BUTTON_UP) m.left = false;
  if (b & RI_MOUSE_RIGHT_BUTTON_DOWN) m.right = true;
  if (b & RI_MOUSE_RIGHT_BUTTON_UP) m.right = false;
  /* the middle button reloads too: some light guns (RS3 Reaper reversed) send their thumb
   * button as the middle one (issue #58) */
  if (b & RI_MOUSE_MIDDLE_BUTTON_DOWN) m.middle = true;
  if (b & RI_MOUSE_MIDDLE_BUTTON_UP) m.middle = false;
  if (b & RI_MOUSE_BUTTON_4_DOWN) m.x1 = true;
  if (b & RI_MOUSE_BUTTON_4_UP) m.x1 = false;
  if (b & RI_MOUSE_BUTTON_5_DOWN) m.x2 = true;
  if (b & RI_MOUSE_BUTTON_5_UP) m.x2 = false;
  /* (issue #77: the presses, with whose they were, for the prompt of OPTIONS > GUNS) */
  const struct { USHORT flag; int button; } downs[] = {{RI_MOUSE_LEFT_BUTTON_DOWN, SDL_BUTTON_LEFT}, {RI_MOUSE_RIGHT_BUTTON_DOWN, SDL_BUTTON_RIGHT},
      {RI_MOUSE_MIDDLE_BUTTON_DOWN, SDL_BUTTON_MIDDLE}, {RI_MOUSE_BUTTON_4_DOWN, SDL_BUTTON_X1}, {RI_MOUSE_BUTTON_5_DOWN, SDL_BUTTON_X2}};
  for (const auto &d : downs)
    if ((b & d.flag) && presses_q.size() < 16) presses_q.push_back({d.button, i});
  if (!(b & RI_MOUSE_LEFT_BUTTON_DOWN)) return;         /* only the trigger joins, as in Lost World */
  const int first = owner[0] >= 0 ? owner[0] : last_clicked;   /* player 1's gun picked in GUN TEST, or the one it played with */
  if (owner[1] < 0 && join_allowed && first >= 0 && i != first)
  {
    owner[0] = first; owner[1] = i;
    mice[owner[0]].have_pos = false;                   /* player 1 starts where the pointer is */
    joined_now = true;
    printf("mice: a second mouse is player 2's gun\n");
  }
  if (owner[1] < 0) last_clicked = i;
}

void RawMice::update(bool in_game)
{
  const RECT a = area();
  const bool clip = two() && in_game && GetForegroundWindow() == hwnd && a.right > a.left && a.bottom > a.top;
  if (clip) ClipCursor(&a);
  else if (clipped) ClipCursor(nullptr);
  clipped = clip;
}

RawMice::Gun RawMice::gun(int player)
{
  Gun g;
  if (owner[player] < 0) return g;
  Mouse &m = mice[owner[player]];
  if (!m.have_pos) from_pointer(m);
  const RECT a = area();
  g.x = float(m.x - a.left) / float(std::max(a.right - a.left, 1L));
  g.y = float(m.y - a.top) / float(std::max(a.bottom - a.top, 1L));
  g.trigger = m.left; g.reload = reloads(m, size_t(owner[player]), labels());
  g.clicked = m.clicked;
  m.clicked = false;
  return g;
}

std::string RawMice::label(int i) const
{
  std::string name;
  for (wchar_t c : mice[size_t(i)].name) name += c >= 32 && c < 127 && c != ',' && c != ';' && c != '@' ? char(c) : ' ';
  int alike = 0, nth = 0;
  for (size_t j = 0; j < mice.size(); j++)
    if (mice[j].name == mice[size_t(i)].name) { alike++; if (int(j) <= i) nth++; }
  return alike > 1 ? name + " #" + std::to_string(nth) : name;
}

std::vector<RawMice::Press> RawMice::take_presses()
{
  std::vector<Press> out;
  for (const RawPress &p : presses_q) out.push_back({p.button, label(p.mouse)});
  presses_q.clear();
  return out;
}

bool RawMice::button_held(const std::string &device, int button)
{
  if (!on) return false;
  const std::vector<std::string> names = labels();
  for (size_t i = 0; i < mice.size(); i++)
  {
    if (!bind_mouse_matches(names, i, device)) continue;
    const Mouse &m = mice[i];
    if (button == SDL_BUTTON_RIGHT ? m.right : button == SDL_BUTTON_MIDDLE ? m.middle : button == SDL_BUTTON_X1 ? m.x1 : button == SDL_BUTTON_X2 && m.x2) return true;
  }
  return false;
}

int RawMice::held_button_taken(int sdl_button) const
{
  if (!on) return -1;
  const std::vector<std::string> names = labels();
  int taken = -1;
  for (size_t i = 0; i < mice.size(); i++)
  {
    const Mouse &m = mice[i];
    if (!(sdl_button == SDL_BUTTON_RIGHT ? m.right : sdl_button == SDL_BUTTON_MIDDLE && m.middle)) continue;
    if (!bind_takes_mouse_button(sdl_button, names, i)) return 0;   /* a mouse it reloads on holds it */
    taken = 1;
  }
  return taken;
}

std::vector<std::string> RawMice::labels() const
{
  std::vector<std::string> out;
  for (size_t i = 0; i < mice.size(); i++) out.push_back(label(int(i)));
  return out;
}

bool RawMice::reloads(const Mouse &m, size_t i, const std::vector<std::string> &names) const
{
  /* the right and middle buttons, unless a player's COIN, START... has them on this gun (issue #77) */
  return (m.right && !bind_takes_mouse_button(SDL_BUTTON_RIGHT, names, i)) || (m.middle && !bind_takes_mouse_button(SDL_BUTTON_MIDDLE, names, i));
}

void RawMice::stop()
{
  on = false; owner[0] = owner[1] = -1; last_clicked = -1; joined_now = false;
  /* the buttons let go meanwhile are never heard: none held when it starts again */
  for (Mouse &m : mice) m.left = m.right = m.middle = m.x1 = m.x2 = m.clicked = false;
  presses_q.clear();
  saved[0].clear(); saved[1].clear();
  if (clipped) ClipCursor(nullptr);
  clipped = false;
}
#endif
