/* The players' own crosshair pictures (as Lost World's): crosshair.png (player 1, and player 2
 * when they have none of their own) and crosshair_p2.png beside the program. With CROSSHAIR
 * STYLE CUSTOM they take the place of the drawn sights, centred on the gun, at their own size
 * in pixels of a 1080-line picture (so they scale with it). PLAYER 1 / 2 PICTURE copies a PNG
 * picked with the system's file dialog beside the program. */
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct SDL_Window;

struct Crosshairs
{
  struct Picture
  {
    std::vector<uint32_t> px;   /* 0xAARRGGBB, straight alpha */
    int w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
  };
  Picture pic[2];               /* what each player is drawn with (none: the drawn sight) */
  Picture file[2];              /* what each player would be drawn with in CUSTOM (the menu's preview) */
  bool own[2] = {};             /* crosshair.png / crosshair_p2.png are there */

  /* where player 0 or 1's own picture lives (whether or not it exists) */
  static std::string path(int player);
  /* both read again; custom false (CROSSHAIR STYLE DEFAULT): none used */
  void load(bool custom);
  /* the picture scaled by k (its corners and sides averaged when smaller), colours multiplied
   * by their alpha */
  static Picture scaled(const Picture &p, float k);

  /* The file dialog for player 0 or 1's picture; it answers later, on another thread */
  void pick(SDL_Window *window, int player);
  /* A picture picked since the last call: 1 copied into place (load() again), -1 not a
   * picture that can be used, 0 none */
  int picked();
  int picked_for = -1;          /* the player of the last picked() */

private:
  std::mutex lock;
  std::string chosen;           /* the file the dialog answered with, for chosen_for */
  int chosen_for = -1;
  static void answer(void *self, const char *const *files, int filter);
};
