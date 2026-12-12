/* The game's window: SDL's window with the Vulkan renderer (vk_renderer.h) or, without Vulkan
 * 1.3 or with --cpu-3d, an SDL renderer showing the CPU rasterizer's picture; where the picture
 * goes in it (4:3, or wider with ASPECT), MODE and RESOLUTION, and the sight as the pointer. */
#pragma once
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdint>
#include <vector>
#include "../video/vk_renderer.h"

struct Frontend;
struct FrontendSettings;

struct GameWindow
{
  static constexpr int W = Model2Video::WIDTH, H = Model2Video::HEIGHT;
  SDL_Window *window = nullptr;
  SDL_Renderer *renderer = nullptr;         /* (CPU path) */
  SDL_Texture *texture = nullptr;           /* (CPU path) the board's picture */
  SDL_Texture *overlay_texture = nullptr;   /* (CPU path) the menu */
  SDL_Texture *toast_texture = nullptr;     /* (CPU path) the achievement notice (toast_motion.h), placed and faded at each picture */
  toast_motion::Box toast_box;
  double toast_from = 0;
  SDL_Texture *backdrop_texture = nullptr;  /* (CPU path) the main menu's background, still */
  SDL_Texture *backdrop_small = nullptr;    /* (CPU path) ... an eighth of its size, for behind OPTIONS */
  int overlay_w = 0, overlay_h = 0;
  VkRenderer vk;                            /* Vulkan: the 3D picture is drawn by the GPU */
  bool use_gpu = false;
  bool cabinet_only = false;                /* the cabinet's 4:3 picture whatever ASPECT says (--gpu-check) */
  const FrontendSettings *settings = nullptr;   /* ASPECT */
  int default_w = 0, default_h = 0;         /* the window when no RESOLUTION is chosen */
  bool open_in_mode = false;                /* open(): the Vulkan window in the saved MODE and RESOLUTION before it is shown (the menu's settings) */
  bool opened_in_mode = false;              /* ... it was, so the owner need not apply them again */

  /* `scale` times the board's height; want_gpu false keeps the CPU rasterizer; aspect >= 0
   * (--aspect wider than 4:3) opens a window of that shape, for the tests */
  bool open(int scale, bool want_gpu, int aspect);
  /* the window's size in pixels */
  void output_size(int &w, int &h) const;
  /* ASPECT: board pixels of scene added at each side of the 4:3 picture (0: the cabinet's).
   * The picture is as wide as the window, up to the aspect chosen */
  int wide() const;
  /* the picture in the window, black bars around it */
  SDL_Rect picture() const;
  /* How far the players' HUD corners move out (board pixels): to the picture's edges, up to a
   * 16:9 picture's (wider, they would be far out of sight) */
  int hud_shift() const { return std::min(wide(), (W * 16 * 3 / (9 * 4) - W + 1) / 2); }
  /* the cabinet's 4:3 screen inside it: where the guns aim and the HUD is */
  SDL_Rect screen() const;
  /* RESOLUTION's list: the monitor's modes, smallest first */
  void list_resolutions(Frontend &fe) const;
  /* MODE and RESOLUTION, on the window */
  void apply_display(const FrontendSettings &s);
  /* (Windows, Vulkan) full screen as a plain window, not a popup, so the graphics driver does not
   * take the monitor for itself and windows on top (the Sinden border) are seen; again after SDL
   * puts the window in full screen by itself (back from Alt+Tab) */
  void keep_composited(bool vulkan = false);   /* (vulkan: the window is for Vulkan, before use_gpu is known) */
  /* (CPU path) the menu's picture, w x h, premultiplied by its alpha; false without it */
  bool set_overlay_cpu(const std::vector<uint32_t> &px, int w, int h);
  /* the achievement notice's picture from the time `from` on (SDL_GetTicksNS seconds); empty: none */
  void set_toast_cpu(const std::vector<uint32_t> &px, const toast_motion::Box &box, double from);
  /* (CPU path) the main menu's background (backdrop.frag's picture, without its movement) */
  bool set_backdrop_cpu(const std::vector<uint32_t> &px, int w, int h);
  /* (CPU path) the board's picture (if show_game) or the main menu's background (backdrop 0, or 1
   * blurred and darker behind OPTIONS, as vk_renderer's backdrop_mode), and the menu over it (if menu) */
  void present_cpu(const uint32_t *frame, bool show_game, bool menu, int backdrop = -1);
  float gun_border = 0.f;   /* WHITE BORDER without Vulkan: a white frame round the window, this share of its height (0: none) */
  /* The pointer as the sight the picture draws for a gun without one (GunInputs::draw_sights):
   * its arms 3 to 9 board pixels from the middle, a board pixel thick with a black edge one board
   * pixel wide, a dot in the middle, in the player's colour; `k` screen pixels to a board pixel.
   * The system's crosshair if it cannot be made */
  static SDL_Cursor *sight_cursor(float k, int player);
  /* The pointer as a crosshair picture (0xAARRGGBB premultiplied, its size on the screen),
   * centred on the mouse; nullptr if it cannot be made */
  static SDL_Cursor *picture_cursor(const uint32_t *px, int w, int h);
  void close();
};
