// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
#include "sys24_tiles.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "../common/workers.h"
#include "hud_pack.h"

bool Sys24Tiles::pixel(int map, int sx, int sy, int tpri, bool opaque, uint32_t &out) const
{
  const uint16_t val = tile(map, sx, sy);
  sx &= 511; sy &= 511;
  const int category = val >> 15;
  if (!opaque && category != tpri) return false;
  const uint32_t tile = val & tile_mask;
  const uint16_t w = char_ram[tile * 16 + (sy & 7) * 2 + ((sx & 7) >> 2)];
  const uint32_t pen = (w >> (12 - 4 * (sx & 3))) & 15;
  if (!opaque && pen == 0) return false;
  out = pens[((((val >> 7) & 0xff) << 4) | pen) & 0xfff];
  return true;
}

namespace {
/* a to b by w / 256, two channels at a time */
inline uint32_t mix(uint32_t a, uint32_t b, uint32_t w)
{
  const uint32_t rb = (((a & 0xff00ffu) * (256 - w) + (b & 0xff00ffu) * w) >> 8) & 0xff00ffu;
  const uint32_t g = (((a & 0x00ff00u) * (256 - w) + (b & 0x00ff00u) * w) >> 8) & 0x00ff00u;
  return rb | g;
}
}

uint32_t Sys24Tiles::sky_sample(int column, int row) const
{
  /* the panorama's top edge fades into the colour above it */
  const float y = sky->horizon - sky->e[row] * sky->c[column];
  if (y <= 0.f) return sky->fill;
  const uint32_t c = sky_texel(column, y);
  if (y >= Sky::FADE) return c;
  return 0xff000000u | mix(sky->fill, c, uint32_t(y * (256.f / Sky::FADE)));
}

uint32_t Sys24Tiles::sky_texel(int column, float y) const
{
  /* in 1/256 of a pixel, kept positive so that truncating floors; the image is the panorama's
   * 1024 px across, its rows clamped to the map */
  constexpr float BIAS = 1048576.f;
  const float x = sky->u[column];
  const float half = sky->smooth ? 128.f : 0.f;
  const int xi = int(x * 256.f - half + BIAS) - int(BIAS), yi = int(y * 256.f - half + BIAS) - int(BIAS);
  const int x0 = (xi >> 8) & 1023, x1 = (x0 + 1) & 1023, y0 = std::clamp(yi >> 8, 0, 511);
  const uint16_t *line = sky->image + size_t(y0) * 1024;
  if (!sky->smooth) return pens[line[x0]];
  const uint16_t *next = sky->image + size_t(std::clamp((yi >> 8) + 1, 0, 511)) * 1024;
  /* bilinear */
  const uint32_t ax = uint32_t(xi & 255), ay = uint32_t(yi & 255);
  return 0xff000000u | mix(mix(pens[line[x0]], pens[line[x1]], ax), mix(pens[next[x0]], pens[next[x1]], ax), ay);
}

void Sys24Tiles::sky_rows(uint32_t *bitmap, int stride, int side, int first, int last, int y_from, int y_to, const int *at) const
{
  /* sky_sample() and sky_texel() with what does not change from pixel to pixel kept at hand */
  constexpr float BIAS = 1048576.f;
  const Sky &s = *sky;
  const float horizon = s.horizon, half = s.smooth ? 128.f : 0.f;
  const float *reach = s.c;
  const uint16_t *image = s.image;
  const uint32_t *pen = pens;
  const uint32_t fill = s.fill;
  const bool smooth = s.smooth;
  for (int row = y_from; row < y_to; row++)
  {
    const float e = s.e[row];
    uint32_t *out = bitmap + ptrdiff_t(row) * stride - side;
    for (int column = first; column < last; column++)
    {
      const float y = horizon - e * reach[column];
      if (y <= 0.f) { out[column] = fill; continue; }
      const int *a = at + 3 * (column - first);
      const int yi = int(y * 256.f - half + BIAS) - int(BIAS);
      const uint16_t *line = image + size_t(std::clamp(yi >> 8, 0, 511)) * 1024;
      uint32_t c;
      if (!smooth) c = pen[line[a[0]]];
      else
      {
        const uint16_t *next = image + size_t(std::clamp((yi >> 8) + 1, 0, 511)) * 1024;
        const uint32_t ax = uint32_t(a[2]), ay = uint32_t(yi & 255);
        c = 0xff000000u | mix(mix(pen[line[a[0]]], pen[line[a[1]]], ax), mix(pen[next[a[0]]], pen[next[a[1]]], ax), ay);
      }
      out[column] = y >= Sky::FADE ? c : 0xff000000u | mix(fill, c, uint32_t(y * (256.f / Sky::FADE)));
    }
  }
}

void Sys24Tiles::put(uint32_t *bitmap, ptrdiff_t at, int map, int sx, int sy, int tpri, bool opaque) const
{
  uint32_t c;
  if ((!ref && !cells) || (sky && map >= 2)) { if (pixel(map, sx, sy, tpri, opaque, c)) bitmap[at] = c; return; }
  sx &= 511; sy &= 511;
  const int cell = ((sy >> 3) << 6) | (sx >> 3);
  const uint16_t val = tile_ram[(map << 12) | cell];
  if (!opaque && (val >> 15) != tpri) return;
  if (cells) cells[at] = uint32_t(map << 12 | cell) + 1;
  const uint32_t tile = val & tile_mask;
  const uint32_t pen = (char_ram[tile * 16 + (sy & 7) * 2 + ((sx & 7) >> 2)] >> (12 - 4 * (sx & 3))) & 15;
  const uint32_t e = ref && tile_ref && map < 2 ? tile_ref[(map << 12) | cell] : 0;
  const uint32_t r = e ? hud_pack::ref_code(e, sx & 7, sy & 7, (val >> 7) & 0xff) : 0;
  if (opaque || pen)
  {
    bitmap[at] = pens[((((val >> 7) & 0xff) << 4) | pen) & 0xfff];
    if (ref) ref[at] = r;
  }
  else if (r) ref[at] = r | (bitmap[at] ? hud_pack::UNDER : 0);
}

void Sys24Tiles::draw(uint32_t *bitmap, int layer, bool opaque, int stride, int side, bool stretch) const
{
  uint16_t hscr = tile_ram[0x5000 + (layer >> 1)];
  /* SKY TURN: the back pair's x from the panorama's columns, whatever the game scrolled */
  const int *sky_col = sky && (layer >> 1) >= 2 ? sky->col + side : nullptr;
  /* wide screen: the board's x for each column of the wider picture */
  if (side > 0 && !stretch && !(hscr & 0x8000) && (hscr & 0x1ff) == 0) side = 0;
  const float squeeze = float(WIDTH) / float(WIDTH + 2 * side);
  auto board_x = [&](int x) { return side ? int(std::floor(float(WIDTH) * 0.5f + (float(x) + 0.5f - float(WIDTH) * 0.5f) * squeeze)) : x; };
  uint16_t vscr = tile_ram[0x5004 + (layer >> 1)];
  uint16_t ctrl = tile_ram[0x5004 + ((layer >> 1) & 2)];
  if (sky_col && sky->vscr) { ctrl = sky->vscr; if ((layer >> 1) == 2) vscr = sky->vscr; }
  const uint16_t *mask = tile_ram + ((layer & 4) ? 0x6800 : 0x6000);
  const int tpri = layer & 1;
  layer >>= 1;

  if (vscr & 0x8000) return;                                   /* layer disable */

  if (ctrl & 0x6000)
  {
    /* special window/scroll modes: the pair of maps is split by a line or a column */
    if (layer & 1) return;
    const int mode = (ctrl & 0x6000) >> 13;
    const int sy0 = vscr & 0x1ff;
    const uint16_t *hscrtb = tile_ram + 0x4000 + 0x200 * layer;
    const bool lines = hscr & 0x8000;
    if (sky_col && sky->image)
    {
      /* SKY TURN through the lens: the whole plane is the sky, whatever the pair's split; only
       * the columns the picture shows, their rows shared out among the threads */
      constexpr float BIAS = 1048576.f;
      const int cut = std::clamp(sky_side, 0, side), first = side - cut, last = WIDTH + side + cut;
      const float half = sky->smooth ? 128.f : 0.f;
      std::vector<int> at(size_t(last - first) * 3);
      for (int column = first; column < last; column++)
      {
        const int xi = int(sky->u[column] * 256.f - half + BIAS) - int(BIAS), x0 = (xi >> 8) & 1023;
        int *a = &at[size_t(column - first) * 3];
        a[0] = x0; a[1] = (x0 + 1) & 1023; a[2] = xi & 255;
      }
      Workers::shared().rows(0, HEIGHT, 48, [&](int y_from, int y_to) { sky_rows(bitmap, stride, side, first, last, y_from, y_to, at.data()); });
      return;
    }
    /* (the rows shared out among the threads: each pixel is its own) */
    Workers::shared().rows(0, HEIGHT, 48, [&](int y_from, int y_to) {
      for (int y = y_from; y < y_to; y++)
      {
        const uint16_t hs = lines ? hscrtb[y] : hscr;
        const int h = hs & 0x1ff;
        for (int x = -side; x < WIDTH + side; x++)
        {
          int l1 = layer;
          if (mode == 1)
          {
            const int v = (-vscr) & 0x1ff;
            if (!((-vscr) & 0x200)) l1 ^= 1;
            if (y >= v) l1 ^= 1;
          }
          else
          {
            if (!(hs & 0x200)) l1 ^= 1;
            if (board_x(x) >= h) l1 ^= 1;
          }
          put(bitmap, ptrdiff_t(y) * stride + x, l1, sky_col ? sky_col[x] : board_x(x) - h, y + sy0, tpri, opaque);
        }
      }
    });
    return;
  }

  const int win = layer & 1;
  const bool lines = hscr & 0x8000;
  const uint16_t *hscrtb = tile_ram + 0x4000 + 0x200 * layer;
  Workers::shared().rows(0, HEIGHT, 48, [&](int y_from, int y_to) {
    for (int y = y_from; y < y_to; y++)
    {
      const int sx0 = lines ? ((-hscrtb[y]) & 0x1ff) : ((-hscr) & 0x1ff);
      const int sy = ((vscr & 0x1ff) + y) & 0x1ff;
      for (int x = -side; x < WIDTH + side; x++)
      {
        const int bx = board_x(x), mx = bx < 0 ? 0 : bx >= WIDTH ? WIDTH - 1 : bx;
        uint16_t m = mask[y * 4 + (mx >> 7)];
        if (win) m = ~m;
        if (m & (0x8000 >> ((mx & 127) >> 3))) continue;        /* this part belongs to the other plane */
        if (sky_col && sky->image && layer == 3) bitmap[ptrdiff_t(y) * stride + x] = sky_sample(x + side, y);
        else put(bitmap, ptrdiff_t(y) * stride + x, layer, sky_col ? sky_col[x] : sx0 + bx, sy, tpri, opaque);
      }
    }
  });
}
