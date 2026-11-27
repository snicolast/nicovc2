/* Wide screen: the 2D front planes (the HUD, the game's screens) on a picture wider than the
 * board's. They keep the board's size in the middle of a buffer MARGIN pixels wider at each
 * side; in the HUD's two bands (scores on top, lives and credits below) whatever sits on one
 * side of the middle moves `shift` pixels towards that side, so each player's corner follows
 * the picture's edge. Groups of columns that reach out of a band (a whole-screen picture,
 * such as the results) stay where they are, and so does what touches the bottom band's middle
 * (Virtua Cop 2's CREDIT and its number, columns 208 to 279). */
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include "../common/screen.h"

namespace wide_hud {

constexpr int W = screen::WIDTH, H = screen::HEIGHT;
constexpr int MARGIN = screen::WIDE_MARGIN;  /* board pixels at each side: a 32:9 picture's (SdlFront::wide) */
constexpr int WIDTH = W + 2 * MARGIN;
constexpr int TOP_END = 48, BOTTOM = 264;    /* the bands: rows [0, TOP_END) and [BOTTOM, H) */
constexpr int MIDDLE_A = 200, MIDDLE_B = 290; /* the bottom band's middle, which stays */
constexpr int GAP = 6;                       /* empty columns that still keep a group together */

/* front: W x H, 0xAARRGGBB, alpha 0 where nothing is. out: WIDTH x H. flash: the frame is
 * the shot flash, one colour over everything (VideoHost::flash). ref / ref_out (optional, the
 * same layouts): the HD HUD's tiles (VideoHost::front_ref), moved with the pixels they belong to */
inline void spread(const uint32_t *front, uint32_t *out, int shift, bool flash, const uint32_t *ref = nullptr, uint32_t *ref_out = nullptr)
{
  if (ref_out) std::fill(ref_out, ref_out + size_t(WIDTH) * H, 0u);
  if (flash) { std::fill(out, out + size_t(WIDTH) * H, front[0]); return; }
  std::fill(out, out + size_t(WIDTH) * H, 0u);
  for (int y = 0; y < H; y++) std::copy(front + y * W, front + (y + 1) * W, out + size_t(y) * WIDTH + MARGIN);
  if (ref && ref_out)
    for (int y = 0; y < H; y++) std::copy(ref + y * W, ref + (y + 1) * W, ref_out + size_t(y) * WIDTH + MARGIN);
  if (shift <= 0) return;
  shift = std::min(shift, MARGIN);
  struct Group { int y0, y1, a, b, dir; };
  Group groups[64];
  int n = 0;
  auto band = [&](int y0, int y1, int edge_row, int keep_a, int keep_b) {
    bool used[W];
    for (int x = 0; x < W; x++)
    {
      used[x] = false;
      for (int y = y0; y < y1 && !used[x]; y++) used[x] = (front[y * W + x] >> 24) != 0;
    }
    for (int x = 0; x < W && n < 64;)
    {
      if (!used[x]) { x++; continue; }
      int a = x, b = x, gap = 0;
      for (x++; x < W; x++)
        if (used[x]) { b = x; gap = 0; }
        else if (++gap > GAP) break;
      const int dir = b >= keep_a && a <= keep_b ? 0 : b < W / 2 ? -1 : a >= W / 2 ? 1 : 0;
      bool out_of_band = false;
      for (int c = a; c <= b && !out_of_band; c++) out_of_band = (front[edge_row * W + c] >> 24) != 0;
      if (dir && !out_of_band) groups[n++] = {y0, y1, a, b, dir};
    }
  };
  band(0, TOP_END, TOP_END, W, 0);
  band(BOTTOM, H, BOTTOM - 1, MIDDLE_A, MIDDLE_B);
  /* the HD HUD's tiles go with their group as far as they reach: the transparent columns of a
   * group's first and last tiles too (left behind, the picture painted around a word showed as
   * a faint outline where it was) */
  int ra[64], rb[64];
  for (int g = 0; g < n; g++)
  {
    auto any_ref = [&](int x) {
      for (int y = groups[g].y0; y < groups[g].y1; y++) if (ref[y * W + x]) return true;
      return false;
    };
    ra[g] = groups[g].a; rb[g] = groups[g].b;
    if (ref && ref_out)
    {
      while (ra[g] > 0 && groups[g].a - ra[g] < 7 && any_ref(ra[g] - 1)) ra[g]--;
      while (rb[g] < W - 1 && rb[g] - groups[g].b < 7 && any_ref(rb[g] + 1)) rb[g]++;
    }
  }
  /* all taken away first, then all put back moved: a group moved over another's place stays */
  for (int g = 0; g < n; g++)
    for (int y = groups[g].y0; y < groups[g].y1; y++)
    {
      std::fill(out + size_t(y) * WIDTH + MARGIN + groups[g].a, out + size_t(y) * WIDTH + MARGIN + groups[g].b + 1, 0u);
      if (ref && ref_out)
        std::fill(ref_out + size_t(y) * WIDTH + MARGIN + ra[g], ref_out + size_t(y) * WIDTH + MARGIN + rb[g] + 1, 0u);
    }
  for (int g = 0; g < n; g++)
    for (int y = groups[g].y0; y < groups[g].y1; y++)
    {
      const ptrdiff_t to = ptrdiff_t(y) * WIDTH + MARGIN + groups[g].a + groups[g].dir * shift;
      for (int x = groups[g].a; x <= groups[g].b; x++)
        if (const uint32_t p = front[y * W + x]; p >> 24) out[to + x - groups[g].a] = p;
      if (ref && ref_out)
        for (int x = ra[g]; x <= rb[g]; x++)
          if (ref[y * W + x]) ref_out[to + x - groups[g].a] = ref[y * W + x];
    }
}

}  // namespace wide_hud
