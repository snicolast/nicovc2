/* HD HUD: the HUD drawn from pictures of any resolution in place of the board's pixels.
 *
 * The HUD is almost all tiles of the 2D front planes (lives, PUSH START, CREDIT, RELOAD, the
 * messages, the results); the revolvers are polygons. `--dump-hud DIR` collects every tile the
 * front planes show and every texture of the HUD's polygons while the game runs and writes them
 * as sheets to paint or upscale one by one, hud_01.png, hud_02.png... each with its layout,
 * hud_01.txt... (each tile by the hash of its pixels, each texture by where its texels are in
 * the data ROM: that is how they are found again; the pixels themselves are read from the
 * player's data.bin, so the sheets carry nothing of the ROM but the colours). Pieces keep the tiles together as they were on the screen (a word, a heart, a
 * whole message), with empty space around each, so an upscaler sees whole pictures; a picture is
 * written once, as it looked when the screen showed it the longest (not mixed with what passed
 * over it for a moment), and the sheets follow the order the game showed them in.
 *
 * The painted sheets (each at any size with its proportions, with or without transparency) and
 * their layouts go in textures/hud/: any of them, so a pack can be made a sheet at a time.
 * Pack::load decomposes every pixel into the game's own colours: the two pens (or texel values)
 * of the original tile that make it, how far between them, the alpha, and what is left over. At
 * run time the colours come from the palette of that moment (shaders/join.frag) or from the
 * polygon's luma and colour (shaders/poly.frag), so RELOAD's colour cycle, the blinking and the
 * fades go on as the game draws them; with the colours of the moment the picture was taken it
 * shows exactly as painted. Several levels of detail are made (each half the size) so a picture
 * bigger than the window does not shimmer.
 *
 * A tile is found by its pixels: wherever the game puts the same 8x8 pattern, it is replaced,
 * whatever its colours. A texture by its place and size in texture RAM and the hash of its texels. */
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace hud_pack {

/* Sys24Tiles::ref: a pixel of a replaced tile. Bits 0-15: its entry (1-based, in table()),
 * 16-18 / 19-21: the pixel's x / y in the tile, 22-29: the colour bank, UNDER: a transparent
 * pixel of it over something the planes below drew there (join.frag puts the picture over it),
 * WHOLE: the tile is in a whole piece shown as painted (Pack::tile_refs), whose picture the
 * window carries on a little past its edge */
constexpr uint32_t UNDER = 1u << 30;
constexpr uint32_t WHOLE = 1u << 31;
constexpr uint32_t MAX_ENTRIES = 0xffff;
inline uint32_t ref_code(uint32_t entry, int x, int y, uint32_t bank)
{
  return entry | uint32_t(x) << 16 | uint32_t(y) << 19 | (bank & 0xff) << 22;
}

/* Texture RAM as VideoHost packs it (MAME's tex0/tex1, 0x80000 words each). The size and the
 * texels of a texture at level 0 (one value 0-15 per byte, rows top to bottom) */
inline int texture_w(uint16_t th0) { return 32 << (th0 & 7); }
inline int texture_h(uint16_t th0) { return 32 << ((th0 >> 3) & 7); }
void read_texels(const uint32_t *tex0, const uint32_t *tex1, uint16_t th0, uint16_t th2, std::vector<uint8_t> &out);
uint64_t fnv(const void *data, size_t bytes, uint64_t h = 0xcbf29ce484222325ull);

/* The data ROM (data.bin), where the game copies the HUD's tiles and textures from: a sheet's
 * .txt names a tile by fnv() of its pattern and a texture by the place in the ROM of its texture
 * RAM, and they are read from here. Sheets written before this name the pixels themselves. */
class Rom
{
public:
  Rom() = default;
  explicit Rom(const std::vector<uint8_t> *data) : data_(data) {}
  /* the 8x8 pattern whose fnv() is `hash`: 32 bytes at a multiple of 32, big-endian words */
  bool pattern(uint64_t hash, uint16_t out[16]) const;
  /* a texture's texels (read_texels) with texture RAM word i at base + 2 * i (little-endian) */
  bool texels(uint32_t base, uint16_t th0, uint16_t th2, std::vector<uint8_t> &out) const;
  /* where in the ROM texture RAM was when it held these texels (texels(base) gives them back) */
  bool find(uint16_t th0, uint16_t th2, const std::vector<uint8_t> &texels, uint32_t &base) const;

private:
  const std::vector<uint8_t> *data_ = nullptr;
  mutable std::vector<std::pair<uint64_t, uint32_t>> patterns_;   /* (hash, offset) sorted, made when first asked */
  mutable std::vector<uint32_t> bases_;                           /* found before: tried first */
};

/* A textured polygon of the HUD's window, as --dump-hud takes it */
struct TextureUse
{
  uint16_t th0 = 0, th2 = 0;
  uint32_t colors[16] = {};       /* 0xffRRGGBB: how this polygon shows texel values 0-15 */
};

class Dumper
{
public:
  /* after the front planes of a frame (not a shot flash): `cells` as Sys24Tiles::cells, the
   * board's W x H; pens the 0x1000 colours of the frame */
  void tiles(const uint16_t *tile_ram, const uint16_t *char_ram, uint16_t tile_mask, const uint32_t *pens, const uint32_t *cells);
  /* a textured polygon of the HUD's window */
  void texture(const TextureUse &use, const uint32_t *tex0, const uint32_t *tex1);
  /* the sheets already in dir, if any: what they have stays as it is, and what this run adds
   * goes in new sheets after them (the sheets painted before do not change); rom: data.bin */
  bool load(const std::string &dir, const std::vector<uint8_t> &rom);
  /* the new sheets, hud_NN.png and hud_NN.txt, in dir (made if missing); prints what it wrote */
  bool write(const std::string &dir) const;

private:
  struct Cell
  {
    bool on = false;
    uint8_t bank = 0;
    uint16_t pattern[16] = {};
    uint32_t pens[16] = {};
    uint32_t brightness = 0;
  };
  struct Piece
  {
    uint64_t key = 0;
    int w = 0, h = 0;                /* tiles across and down, or a texture's texels */
    bool texture = false;
    std::vector<Cell> cells;         /* tiles */
    uint16_t th0 = 0, th2 = 0;       /* texture */
    uint32_t colors[16] = {};
    std::vector<uint8_t> texels;
    uint32_t brightness = 0;
    uint32_t frames = 0, last = 0;   /* how many frames showed it, the last one */
    bool loaded = false;             /* from a sheet in dir (load()) */
  };
  std::vector<Piece> pieces_;
  std::unordered_map<uint64_t, size_t> by_key_;
  std::unordered_map<uint64_t, uint32_t> known_;      /* tile pattern -> pieces with it */
  struct Pending { uint32_t frames = 0, last = 0; };
  std::unordered_map<uint64_t, Pending> pending_;    /* pieces of tiles all known, seen once */
  uint32_t frame_ = 0;
  int next_sheet_ = 1;
  Rom rom_;
  void keep(Piece &&p);
};

class Pack
{
public:
  /* every dir/hud_*.txt with its .png, put together in one picture; false (saying why, unless
   * there is no sheet) when there is no pack to use; rom: data.bin (the sheets' tiles and textures) */
  bool load(const std::string &dir, const std::vector<uint8_t> &rom);
  bool empty() const { return entries_ == 0; }
  /* the pictures to upload: per level, w x h RGBA8: pens (low nibble the first, high the
   * second), how far between them (0-255), alpha, 0; and what is left over (rgb / 2 + 128) */
  int levels() const { return int(pens_.size()); }
  int width(int level) const { return w_ >> level; }
  int height(int level) const { return h_ >> level; }
  const std::vector<uint32_t> &pens(int level) const { return pens_[size_t(level)]; }
  const std::vector<uint32_t> &rest(int level) const { return rest_[size_t(level)]; }
  /* level 0's pixels per pixel of the atlas as dumped */
  float scale() const { return scale_; }
  /* once they are on the GPU: the pictures are not needed any more */
  void drop_pictures() { pens_.clear(); rest_.clear(); pens_.shrink_to_fit(); rest_.shrink_to_fit(); }
  /* entry -> its place in the sheets put together, as dumped (x | y << 16), entry 0 unused */
  const std::vector<uint32_t> &table() const { return table_; }

  /* the entry (0 none) of each cell of the front planes' maps (map << 12 | cell, 0x2000): where
   * the maps show a whole piece of a sheet (most of its tiles, in their places, or a part of it
   * with nothing drawn where the rest would be: two hearts of three), that piece's own tiles
   * (with WHOLE), so a picture shows as it was painted; elsewhere each tile's copy (Pack::load) */
  void tile_refs(const uint16_t *tile_ram, const uint16_t *char_ram, uint16_t tile_mask, std::vector<uint32_t> &out);
  /* textures: begin() with the frame's texture RAM, then the entry of a polygon's texture */
  void begin_textures(const uint32_t *tex0, const uint32_t *tex1) { tex0_ = tex0; tex1_ = tex1; seen_.clear(); }
  uint32_t texture(uint16_t th0, uint16_t th2) const;

private:
  struct Place { uint32_t entry; bool listed; };   /* a "tile" line (listed) or a "copy" */
  struct Tile { uint16_t pattern[16]; uint32_t entry = 0; std::vector<Place> places; };
  struct Texture { uint64_t hash; uint32_t entry; };
  std::unordered_map<uint64_t, Tile> tiles_;                       /* pattern hash */
  std::unordered_map<uint32_t, std::vector<Texture>> textures_;    /* place and size */
  mutable std::unordered_map<uint32_t, uint32_t> seen_;            /* this frame's answers */
  const uint32_t *tex0_ = nullptr, *tex1_ = nullptr;
  std::vector<uint32_t> table_;
  std::vector<std::vector<uint32_t>> pens_, rest_;
  struct Piece { int w = 0, h = 0, on = 0; std::vector<uint64_t> hash; std::vector<uint32_t> entry; };
  std::vector<Piece> pieces_;
  std::unordered_map<uint64_t, std::vector<std::pair<uint32_t, uint32_t>>> anchors_;   /* first tile -> (piece, cell) */
  std::vector<uint32_t> stamp_, tile_entry_;
  std::vector<uint64_t> tile_hash_;
  std::vector<uint8_t> tile_anchor_, tile_blank_;      /* a tile starting a piece; one of pen 0 only */
  std::vector<uint8_t> tile_unknown_;                  /* a tile no sheet has, not blank (a picture never dumped) */
  std::vector<uint32_t> queue_;
  void drop_beside_unknown(const uint16_t *tile_ram, uint16_t tile_mask, std::vector<uint32_t> &out);
  std::vector<int> score_;
  std::vector<uint32_t> place_;                       /* a whole piece's cell: piece << 12 | its tile */
  uint32_t frame_ = 0;
  int w_ = 0, h_ = 0;
  float scale_ = 1.f;
  uint32_t entries_ = 0;
};

}  // namespace hud_pack
