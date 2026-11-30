// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
/* Sega System 24 tilemap chip as used by Model 2 (two scroll planes, each with a "window"
 * companion plane), after MAME src/mame/sega/segaic24.cpp (segas24_tile_device, BSD-3-Clause).
 * Rewritten per pixel instead of MAME's cached tilemaps; the rules are the same:
 *  - tile RAM 0x0000-0x3fff: four 64x64 maps (0 scroll, 0 window, 1 scroll, 1 window); a word is
 *    priority (bit 15), colour (bits 7-14) and tile (bits 0-13);
 *  - 0x4000: line scroll tables, 0x5000: h scroll, 0x5004: v scroll and control,
 *    0x6000 / 0x6800: window masks (4 words per line, one bit per 8 pixels);
 *  - char RAM: 8x8 tiles, 4 bits per pixel, 32 bytes each, big-endian words; pen 0 is transparent. */
#pragma once
#include <cstddef>
#include <cstdint>
#include "../common/screen.h"

struct Sys24Tiles
{
  static constexpr int WIDTH = screen::WIDTH, HEIGHT = screen::HEIGHT;
  const uint16_t *tile_ram = nullptr;   /* 0x8000 words */
  const uint16_t *char_ram = nullptr;   /* 0x40000 words */
  const uint32_t *pens = nullptr;       /* 0x1000 colours, 0xffRRGGBB */
  uint16_t tile_mask = 0x3fff;
  /* HD HUD (hud_pack.h), both optional, rows `stride` apart as the bitmap's:
   * - ref: for each pixel of a tile with a replacement (tile_ref[map << 12 | cell] != 0, the
   *   replacement's number), hud_pack::ref_code(); 0 where the pixel shows anything else. A
   *   transparent pixel of such a tile over something already drawn gets hud_pack::UNDER;
   * - cells: for each pixel a tile of the map covers (its priority and window agree, whatever
   *   its pen), (map << 12 | cell in the map) + 1: what --dump-hud collects */
  uint32_t *ref = nullptr;
  const uint32_t *tile_ref = nullptr;
  uint32_t *cells = nullptr;
  /* SKY TURN (VideoHost::sky_world): the back pair of maps (2 and 3) drawn from the stage's whole
   * sky instead of the window of it the game keeps in map 3. pano: the panorama's tile words as
   * in the data ROM (128 tiles across in 4 strips of 32, `rows` rows each, little-endian words);
   * col: for each column of the picture drawn (from -side), the panorama's x there (wraps at 1024;
   * map 3's rows below the panorama and map 2 are read at it too, modulo 512);
   * vscr (0 none): the back pair's v scroll and control word (0x5006) to use instead of the game's;
   * image, u, c, e (optional): map 3 drawn through the camera's lens instead, from `image` (map 3
   * as palette indexes, index(): 1024 x 512, the panorama's x and map 3's rows, the panorama and
   * the game's rows below it) at x u[column] and y horizon - e[row] * c[column] (its zoom: a
   * column's bearing and how far its ray reaches the cylinder, a row's height), filtered when smooth,
   * over the whole of both maps (the game's line between them is where its own sky ends): above the
   * panorama, `fill` (map 2's colour), the panorama's top FADE rows fading into it */
  struct Sky
  {
    const uint8_t *pano = nullptr; int rows = 0; const int *col = nullptr; uint16_t vscr = 0;
    const uint16_t *image = nullptr; const float *u = nullptr, *c = nullptr, *e = nullptr; float horizon = 224.f; bool smooth = false;
    uint32_t fill = 0xff000000u;
    static constexpr float FADE = 32.f;
  };
  const Sky *sky = nullptr;
  /* SKY TURN through the lens: of the `side` columns at each side, only this many are drawn (the
   * picture shows no more of them: VideoHost::sky_reach); the rest are left alone */
  int sky_side = 1 << 20;

  /* MAME draw(): layer = (plane << 1) | priority, plane 0-3. Writes pens into `bitmap`
   * (WIDTH x HEIGHT, rows `stride` pixels apart); pixels it does not cover are left alone.
   * side: wide screen, `side` columns more at each side (bitmap[-side] must be there). A layer
   * that scrolls across, or any with `stretch` (a game in play), is stretched over the wider
   * picture (the sky: the game streams its map, so beyond the screen it holds no more of it);
   * the others keep their size and leave the sides alone (menus) */
  void draw(uint32_t *bitmap, int layer, bool opaque, int stride = WIDTH, int side = 0, bool stretch = false) const;

  /* pixel of a 512x512 map: false when transparent or of the other priority (unless opaque) */
  bool pixel(int map, int sx, int sy, int tpri, bool opaque, uint32_t &out) const;

  /* SKY TURN through the lens (Sky::image): map 3's colour for a column (from -side, as col) and row */
  uint32_t sky_sample(int column, int row) const;
  uint32_t sky_texel(int column, float y) const;   /* the same at map 3's row y, without the top's fade */
  /* sky_sample() for the whole of rows [y_from, y_to), columns [first, last) (from -side, as col):
   * the same colours, each column's part worked out once (`at`: x0, x1 and the blend for each) */
  void sky_rows(uint32_t *bitmap, int stride, int side, int first, int last, int y_from, int y_to, const int *at) const;

  /* the palette index of a map's pixel (pen 0 too), as pixel() reads it */
  uint16_t index(int map, int sx, int sy) const
  {
    const uint16_t val = tile(map, sx, sy);
    const uint16_t w = char_ram[(val & tile_mask) * 16 + (sy & 7) * 2 + ((sx & 7) >> 2)];
    return uint16_t(((((val >> 7) & 0xff) << 4) | ((w >> (12 - 4 * (sx & 3))) & 15)) & 0xfff);
  }

  /* the tile word of map 3 at the panorama's (sx, sy) when `sky` holds that row, else the map's */
  uint16_t tile(int map, int sx, int sy) const
  {
    if (sky && map == 3 && (sy & 511) < sky->rows * 8)
    {
      const int t = (sx & 1023) >> 3, r = (sy & 511) >> 3;
      const uint8_t *w = sky->pano + 2 * (size_t(t >> 5) * sky->rows * 32 + size_t(r) * 32 + (t & 31));
      return uint16_t(w[0] | w[1] << 8);
    }
    return tile_ram[(map << 12) | (((sy & 511) >> 3) << 6) | ((sx & 511) >> 3)];
  }

private:
  /* the same, also writing `ref` and `cells` for pixel `at` (when they are given) */
  void put(uint32_t *bitmap, ptrdiff_t at, int map, int sx, int sy, int tpri, bool opaque) const;
};
