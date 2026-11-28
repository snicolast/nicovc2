/* GameWindow (game_window.h) */
#include "game_window.h"
#include <cmath>
#include <cstdio>
#include "gun_inputs.h"
#include "../video/wide_hud.h"
#include "../ui/frontend.h"

bool GameWindow::open(int scale, bool want_gpu, int aspect)
{
  default_w = H * scale * 4 / 3; default_h = H * scale;
  /* the arcade monitor is 4:3 */
  if (want_gpu)
  {
    /* --aspect wider than 4:3 opens a window of that shape, for the tests */
    const int width = aspect >= 0 && aspect < FrontendSettings::AspectId::R4_3 ? int(float(H * scale) * FrontendSettings::ASPECTS[aspect].widest) : H * scale * 4 / 3;
    window = SDL_CreateWindow("Virtua Cop 2", width, H * scale, SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN);
    if (!window) printf("vulkan: %s\n", SDL_GetError());
    use_gpu = window && vk.start(window);
    if (!use_gpu)
    {
      printf("no Vulkan 1.3: drawing with the CPU\n");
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
}

bool GameWindow::set_overlay_cpu(const std::vector<uint32_t> &px, int w, int h)
{
  if (!overlay_texture || overlay_w != w || overlay_h != h)
  {
    if (overlay_texture) SDL_DestroyTexture(overlay_texture);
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

void GameWindow::present_cpu(const uint32_t *frame, bool show_game, bool menu)
{
  SDL_UpdateTexture(texture, nullptr, frame, W * 4);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderClear(renderer);
  const SDL_Rect r = picture();
  const SDL_FRect to{float(r.x), float(r.y), float(r.w), float(r.h)};
  if (show_game) SDL_RenderTexture(renderer, texture, nullptr, &to);
  if (menu && overlay_texture) SDL_RenderTexture(renderer, overlay_texture, nullptr, nullptr);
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

void GameWindow::close()
{
  if (use_gpu) vk.stop();
  if (overlay_texture) SDL_DestroyTexture(overlay_texture);
  if (texture) SDL_DestroyTexture(texture);
  if (renderer) SDL_DestroyRenderer(renderer);
  if (window) SDL_DestroyWindow(window);
}
