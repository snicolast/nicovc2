/* GameWindow (game_window.h) */
#include "game_window.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "gun_inputs.h"
#include "../video/wide_hud.h"
#include "../ui/frontend.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>                   /* keep_composited */
#endif

bool GameWindow::open(int scale, bool want_gpu, int aspect)
{
  default_w = H * scale * 4 / 3; default_h = H * scale;
  /* the arcade monitor is 4:3 */
  if (want_gpu)
  {
    /* --aspect wider than 4:3 opens a window of that shape, for the tests */
    const int width = aspect >= 0 && aspect < FrontendSettings::AspectId::R4_3 ? int(float(H * scale) * FrontendSettings::ASPECTS[aspect].widest) : H * scale * 4 / 3;
    /* Created hidden, put in the saved MODE and RESOLUTION and then shown (as Sega Rally 2 and Nico
     * Engine open theirs): the window opens as it stays, with start-up's wait picture in it
     * (VkRenderer::show_wait), not small and then full screen once the menu is ready */
    window = SDL_CreateWindow("Virtua Cop 2", width, H * scale, SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | (open_in_mode ? SDL_WINDOW_HIDDEN : 0));
    if (!window) printf("vulkan: %s\n", SDL_GetError());
    if (window && open_in_mode)
    {
      const FrontendSettings &s = *settings;
      if (s.display_mode != FrontendSettings::Mode::WINDOW || s.res_w > 0) apply_display(s), opened_in_mode = true;
      SDL_ShowWindow(window);
      SDL_SyncWindow(window);
      keep_composited(true);
    }
    use_gpu = window && vk.start(window);
    if (!use_gpu)
    {
      printf("no Vulkan 1.3: drawing with the CPU\n");
      opened_in_mode = false;                      /* (the CPU's window: put in its MODE as before, by the owner) */
      vk.stop();
      if (window) SDL_DestroyWindow(window);
      window = nullptr;
    }
  }
  if (!use_gpu)
  {
    window = SDL_CreateWindow("Virtua Cop 2", H * scale * 4 / 3, H * scale,
                              SDL_WINDOW_RESIZABLE);
    if (!window) { printf("SDL_CreateWindow: %s\n", SDL_GetError()); return false; }
    renderer = SDL_CreateRenderer(window, nullptr);        /* the best there is; SDL falls back to its software one */
    if (!renderer) { printf("SDL_CreateRenderer: %s\n", SDL_GetError()); return false; }
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);
    if (!texture) { printf("SDL_CreateTexture: %s\n", SDL_GetError()); return false; }
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);   /* the 3D's pixels carry no alpha (0x00RRGGBB): drawn as they are, not blended away */
  }
  return true;
}

void GameWindow::output_size(int &w, int &h) const
{
  if (use_gpu) SDL_GetWindowSizeInPixels(window, &w, &h); else SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
}

int GameWindow::wide() const
{
  const int chosen = std::clamp(settings->cur().aspect, 0, FrontendSettings::ASPECT_COUNT - 1);
  if (!use_gpu || cabinet_only || chosen == FrontendSettings::AspectId::R4_3) return 0;
  int ww, wh;
  output_size(ww, wh);
  const float shape = std::min(float(ww) / float(std::max(wh, 1)), FrontendSettings::ASPECTS[chosen].widest);
  return std::clamp(int((float(W) * shape * 0.75f - float(W)) * 0.5f + 0.5f), 0, wide_hud::MARGIN);
}

SDL_Rect GameWindow::picture() const
{
  int ww, wh;
  output_size(ww, wh);
  const int across = W + 2 * wide();               /* the board's W pixels fill a 4:3 screen */
  int w = ww, h = int(int64_t(ww) * 3 * W / (4 * across));
  if (h > wh) { h = wh; w = int(int64_t(wh) * 4 * across / (3 * W)); }
  /* the sides are whole board pixels, so the picture's shape misses the window's by a hair
   * (16:9 at 1920x1080: 1078 rows): stretched over it, no thin black line at the edges */
  if (wh - h <= 2) h = wh;
  if (ww - w <= 2) w = ww;
  return SDL_Rect{(ww - w) / 2, (wh - h) / 2, w, h};
}

SDL_Rect GameWindow::screen() const
{
  SDL_Rect r = picture();
  const int w = int(int64_t(r.w) * W / (W + 2 * wide()));
  r.x += (r.w - w) / 2; r.w = w;
  return r;
}

void GameWindow::list_resolutions(Frontend &fe) const
{
  const SDL_DisplayID display = window ? SDL_GetDisplayForWindow(window) : SDL_GetPrimaryDisplay();
  fe.resolutions.clear();
  auto add = [&](int w, int h) {
    if (w < 640 || h < 480) return;
    for (auto &r : fe.resolutions) if (r.first == w && r.second == h) return;
    fe.resolutions.push_back({w, h});
  };
  int n = 0;
  if (SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &n))
  {
    for (int i = 0; i < n; i++) add(modes[i]->w, modes[i]->h);
    SDL_free(modes);
  }
  if (const SDL_DisplayMode *desk = SDL_GetDesktopDisplayMode(display))
  { fe.desktop_w = desk->w; fe.desktop_h = desk->h; add(desk->w, desk->h); }
  std::sort(fe.resolutions.begin(), fe.resolutions.end(), [](auto &a, auto &b) {
    return a.first * a.second != b.first * b.second ? a.first * a.second < b.first * b.second : a.first < b.first; });
}

void GameWindow::apply_display(const FrontendSettings &s)
{
  if (s.display_mode == FrontendSettings::Mode::WINDOW)
  {
    SDL_SetWindowFullscreen(window, false);
    SDL_SyncWindow(window);
    SDL_SetWindowSize(window, s.res_w > 0 ? s.res_w : default_w, s.res_h > 0 ? s.res_h : default_h);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  }
  else
  {
    SDL_DisplayMode mode;
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    /* borderless: the desktop as it is; exclusive: the monitor's mode nearest to RESOLUTION */
    if (s.display_mode == FrontendSettings::Mode::FULLSCREEN && s.res_w > 0 && SDL_GetClosestFullscreenDisplayMode(display, s.res_w, s.res_h, 0.f, true, &mode))
      SDL_SetWindowFullscreenMode(window, &mode);
    else SDL_SetWindowFullscreenMode(window, nullptr);
    SDL_SetWindowFullscreen(window, true);
  }
  SDL_SyncWindow(window);
  keep_composited();
  if (use_gpu) vk.show_wait_again();               /* (still start-up's picture in the window: again, at its new size) */
}

void GameWindow::keep_composited(bool vulkan)
{
#ifdef _WIN32
  /* SDL's full screen window is a popup (WS_POPUP) over the whole monitor. Drawn with Vulkan, the
   * graphics driver then takes the monitor for itself (exclusive full screen, past the Windows
   * compositor) and windows on top of the game, such as the Sinden light gun's border, are not
   * seen (SDL issues 12791 and 14391). The same window without WS_POPUP, as Lost World's and
   * Star Wars Trilogy's are, stays with the compositor. SDL sets the style again whenever it
   * puts the window in full screen (back from Alt+Tab too): see SdlFront::events() */
  if (!(use_gpu || vulkan) || !window || !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) return;
  if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) return;
  HWND hwnd = HWND(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
  if (!hwnd) return;
  const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
  if (!(style & WS_POPUP)) return;
  MONITORINFO mi{};
  mi.cbSize = sizeof mi;
  if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
  SetWindowLongW(hwnd, GWL_STYLE, style & ~WS_POPUP);
  const RECT &m = mi.rcMonitor;
  SetWindowPos(hwnd, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
  printf("window: full screen without WS_POPUP (the compositor keeps the windows on top)\n");
#else
  (void)vulkan;
#endif
}

bool GameWindow::set_overlay_cpu(const std::vector<uint32_t> &px, int w, int h)
{
  if (!overlay_texture || overlay_w != w || overlay_h != h)
  {
    if (overlay_texture) SDL_DestroyTexture(overlay_texture);
  if (toast_texture) SDL_DestroyTexture(toast_texture);
    overlay_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (overlay_texture)
    {
      SDL_SetTextureBlendMode(overlay_texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
      SDL_SetTextureScaleMode(overlay_texture, SDL_SCALEMODE_NEAREST);
    }
    overlay_w = w; overlay_h = h;
  }
  if (overlay_texture) SDL_UpdateTexture(overlay_texture, nullptr, px.data(), w * 4);
  return overlay_texture != nullptr;
}

void GameWindow::set_toast_cpu(const std::vector<uint32_t> &px, const toast_motion::Box &box, double from)
{
  if (toast_texture && (px.empty() || toast_box.w != box.w || toast_box.h != box.h)) { SDL_DestroyTexture(toast_texture); toast_texture = nullptr; }
  if (px.empty() || box.w <= 0 || box.h <= 0 || px.size() < size_t(box.w) * box.h) return;
  if (!toast_texture)
  {
    toast_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, box.w, box.h);
    if (!toast_texture) return;
    SDL_SetTextureBlendMode(toast_texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    SDL_SetTextureScaleMode(toast_texture, SDL_SCALEMODE_NEAREST);
  }
  SDL_UpdateTexture(toast_texture, nullptr, px.data(), box.w * 4);
  toast_box = box; toast_from = from;
}

bool GameWindow::set_backdrop_cpu(const std::vector<uint32_t> &px, int w, int h)
{
  if (w < 8 || h < 8 || px.size() < size_t(w) * h) return false;
  const int sw = w / 8, sh = h / 8;
  std::vector<uint32_t> blur(size_t(sw) * sh);   /* (not `small`: a macro on Windows) */
  for (int y = 0; y < sh; y++)                     /* box-filtered, as VkRenderer::set_backdrop */
    for (int x = 0; x < sw; x++)
    {
      uint32_t sum[3] = {0, 0, 0};
      for (int v = 0; v < 8; v++)
        for (int u = 0; u < 8; u++)
        {
          const uint32_t c = px[size_t(y * 8 + v) * w + x * 8 + u];
          for (int m = 0; m < 3; m++) sum[m] += (c >> (16 - 8 * m)) & 0xff;
        }
      blur[size_t(y) * sw + x] = 0xff000000u | (sum[0] / 64) << 16 | (sum[1] / 64) << 8 | sum[2] / 64;
    }
  backdrop_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
  backdrop_small = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, sw, sh);
  if (!backdrop_texture || !backdrop_small) return false;
  SDL_UpdateTexture(backdrop_texture, nullptr, px.data(), w * 4);
  SDL_UpdateTexture(backdrop_small, nullptr, blur.data(), sw * 4);
  for (SDL_Texture *t : {backdrop_texture, backdrop_small})
  {
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
  }
  SDL_SetTextureColorMod(backdrop_small, 153, 153, 153);   /* backdrop.frag's 0.6 behind OPTIONS */
  return true;
}

void GameWindow::present_cpu(const uint32_t *frame, bool show_game, bool menu, int backdrop)
{
  SDL_UpdateTexture(texture, nullptr, frame, W * 4);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderClear(renderer);
  if (backdrop >= 0 && backdrop_texture)
  {
    /* backdrop.frag's framing at rest: the picture covers the window, cut at the top and bottom
     * or at the sides (keeping ANCHOR_X of the cut on the left), zoomed 1.05 about (0.3, 0.3);
     * behind OPTIONS the small one, zoomed 1.08 about the middle */
    int ww, wh;
    output_size(ww, wh);
    float pw, ph;
    SDL_GetTextureSize(backdrop_texture, &pw, &ph);
    const float sa = float(ww) / float(std::max(wh, 1)), pa = pw / ph, anchor = 0.15f;
    const bool blurred = backdrop == 1;
    const float zoom = blurred ? 1.08f : 1.05f, cx = blurred ? 0.5f : 0.3f, cy = blurred ? 0.5f : 0.3f;
    auto cover_x = [&](float s) { return sa > pa ? s : anchor * (1.f - sa / pa) + s * sa / pa; };
    auto cover_y = [&](float s) { return sa > pa ? 0.5f + (s - 0.5f) * pa / sa : s; };
    const float x0 = cover_x(cx - cx / zoom), x1 = cover_x(cx + (1.f - cx) / zoom);
    const float y0 = cover_y(cy - cy / zoom), y1 = cover_y(cy + (1.f - cy) / zoom);
    SDL_Texture *pic = blurred && backdrop_small ? backdrop_small : backdrop_texture;
    float tw, th;
    SDL_GetTextureSize(pic, &tw, &th);
    const SDL_FRect from{x0 * tw, y0 * th, (x1 - x0) * tw, (y1 - y0) * th};
    SDL_RenderTexture(renderer, pic, &from, nullptr);
  }
  else if (show_game)
  {
    const SDL_Rect r = picture();
    const SDL_FRect to{float(r.x), float(r.y), float(r.w), float(r.h)};
    SDL_RenderTexture(renderer, texture, nullptr, &to);
  }
  if (menu && overlay_texture) SDL_RenderTexture(renderer, overlay_texture, nullptr, nullptr);
  if (toast_texture)                               /* the achievement notice, placed and faded (no flash or light here) */
  {
    const toast_motion::State st = toast_motion::at(double(SDL_GetTicksNS()) / 1e9 - toast_from);
    if (!st.done && st.alpha > 0.f)
    {
      const toast_motion::Box &b = toast_box;
      const SDL_FRect to{float(b.rest_x) + st.off * float(b.slide), float(b.rest_y), float(b.w), float(b.h)};
      SDL_SetTextureAlphaModFloat(toast_texture, st.alpha);
      SDL_SetTextureColorModFloat(toast_texture, st.alpha, st.alpha, st.alpha);   /* (premultiplied: the colours fade too) */
      SDL_RenderTexture(renderer, toast_texture, nullptr, &to);
    }
  }
  if (gun_border > 0.f)                            /* WHITE BORDER (Sinden light guns), as with Vulkan: over everything */
  {
    int ww, wh;
    output_size(ww, wh);
    const float band = std::clamp(std::round(gun_border * float(wh)), 1.f, float(std::min(ww, wh) / 4));
    const SDL_FRect bands[4] = {{0, 0, float(ww), band}, {0, float(wh) - band, float(ww), band},
                                {0, band, band, float(wh) - 2 * band}, {float(ww) - band, band, band, float(wh) - 2 * band}};
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    SDL_RenderFillRects(renderer, bands, 4);
  }
  SDL_RenderPresent(renderer);
}

SDL_Cursor *GameWindow::sight_cursor(float k, int player)
{
  k = std::max(k, 1.f);
  const int r = int(std::ceil(10.5f * k)), size = 2 * r + 1;
  SDL_Surface *s = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_ARGB8888);
  if (!s) return SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
  uint32_t *px = static_cast<uint32_t *>(s->pixels);
  const int pitch = s->pitch / 4;
  for (int y = 0; y < size; y++)
    for (int x = 0; x < size; x++)
    {
      const float u = std::fabs(float(x - r)) / k, v = std::fabs(float(y - r)) / k;   /* board pixels from the middle */
      auto arm = [&](float e) {
        return (v <= 0.5f + e && u >= 2.5f - e && u <= 9.5f + e) || (u <= 0.5f + e && v >= 2.5f - e && v <= 9.5f + e);
      };
      px[y * pitch + x] = arm(0.f) || (u <= 0.5f && v <= 0.5f) ? GunInputs::SIGHT_COLOR[player & 1] : arm(1.f) ? 0xff000000u : 0u;
    }
  SDL_Cursor *c = SDL_CreateColorCursor(s, r, r);
  SDL_DestroySurface(s);
  return c ? c : SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
}

SDL_Cursor *GameWindow::picture_cursor(const uint32_t *px, int w, int h)
{
  SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
  if (!s) return nullptr;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
    {
      const uint32_t c = px[size_t(y) * w + x], a = c >> 24;     /* the pointer's colours: straight alpha */
      auto un = [&](int sh) { return a ? std::min(255u, (((c >> sh) & 255u) * 255u + a / 2) / a) : 0u; };
      static_cast<uint32_t *>(s->pixels)[size_t(y) * (s->pitch / 4) + x] = a << 24 | un(16) << 16 | un(8) << 8 | un(0);
    }
  SDL_Cursor *c = SDL_CreateColorCursor(s, w / 2, h / 2);
  SDL_DestroySurface(s);
  return c;
}

void GameWindow::close()
{
  if (use_gpu) vk.stop();
  if (overlay_texture) SDL_DestroyTexture(overlay_texture);
  if (toast_texture) SDL_DestroyTexture(toast_texture);
  if (backdrop_texture) SDL_DestroyTexture(backdrop_texture);
  if (backdrop_small) SDL_DestroyTexture(backdrop_small);
  if (texture) SDL_DestroyTexture(texture);
  if (renderer) SDL_DestroyRenderer(renderer);
  if (window) SDL_DestroyWindow(window);
}
