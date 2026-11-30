/* HD HUD (hud_pack.h) */
#include "hud_pack.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <thread>
#include "../common/screen.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#endif
/* their functions stay in this file (the menu has its own copy of stb_image) */
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace hud_pack {

namespace {

constexpr int W = screen::WIDTH, H = screen::HEIGHT;
constexpr int MAP = 4096;              /* cells in a map: 64 x 64 */
constexpr int PAD = 4;                 /* empty pixels between the atlas's pieces and at its edges */
constexpr int ALIGN = 16;              /* a sheet's size is a multiple of this (levels of detail) */
constexpr int SHEET = 512;             /* the size of a sheet (wider when a piece needs it) */
constexpr uint32_t STABLE = 30;        /* frames: a piece shown this long is a picture of its own */
constexpr int ROW = 2048;              /* the sheets put together: in rows at most this wide */

/* the word of texture RAM holding texel x, y of a texture at base_x, base_y: each word holds 2x2 */
uint32_t texel_word(int base_x, int base_y, int x, int y)
{
  int x2 = base_x + x, y2 = base_y + y;
  if (x2 >= 1024) { x2 -= 1024; y2 ^= 1024; }          /* sheets are mapped as 2048x1024 but stored as 1024x2048 */
  return uint32_t((y2 / 2) * 512 + x2 / 2);
}
uint8_t texel_in(uint32_t word, int x, int y)
{
  if ((y & 1) == 0) word >>= 8;
  if ((x & 1) == 0) word >>= 4;
  return uint8_t(word & 15);
}
uint8_t texel(const uint32_t *sheet, int base_x, int base_y, int x, int y)
{
  const uint32_t offset = texel_word(base_x, base_y, x, y);
  uint32_t t = sheet[offset >> 1];
  if (offset & 1) t >>= 16;
  return texel_in(t, x, y);
}

uint32_t pixel_of(const uint16_t pattern[16], int x, int y) { return (pattern[y * 2 + (x >> 2)] >> (12 - 4 * (x & 3))) & 15; }

uint32_t brightness_of(uint32_t c) { return ((c >> 16) & 255) + ((c >> 8) & 255) + (c & 255); }

/* a tile's or a texture's texels drawn into an RGBA picture at x, y: value `clear` transparent */
template <class Value>
void paint(std::vector<uint8_t> &rgba, int stride, int x0, int y0, int w, int h, const uint32_t colors[16], int clear, Value value)
{
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
    {
      const uint32_t v = value(x, y);
      uint8_t *p = &rgba[(size_t(y0 + y) * size_t(stride) + size_t(x0 + x)) * 4];
      if (int(v) == clear) { p[0] = p[1] = p[2] = p[3] = 0; continue; }
      p[0] = uint8_t(colors[v] >> 16); p[1] = uint8_t(colors[v] >> 8); p[2] = uint8_t(colors[v]); p[3] = 255;
    }
}

int nibble(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

std::string pattern_hex(const uint16_t pattern[16])
{
  char s[65];
  for (int i = 0; i < 16; i++) snprintf(s + i * 4, 5, "%04x", pattern[i]);
  return s;
}
std::string colors_hex(const uint32_t colors[16])
{
  std::string s;
  char c[8];
  for (int i = 0; i < 16; i++) { snprintf(c, sizeof c, "%06x", colors[i] & 0xffffff); s += c; }
  return s;
}
bool read_pattern(const std::string &s, uint16_t pattern[16])
{
  if (s.size() != 64) return false;
  for (int i = 0; i < 16; i++)
  {
    uint16_t w = 0;
    for (int k = 0; k < 4; k++) { const int n = nibble(s[size_t(i * 4 + k)]); if (n < 0) return false; w = uint16_t(w << 4 | n); }
    pattern[i] = w;
  }
  return true;
}
bool read_colors(const std::string &s, uint32_t colors[16])
{
  if (s.size() != 96) return false;
  for (int i = 0; i < 16; i++)
  {
    uint32_t c = 0;
    for (int k = 0; k < 6; k++) { const int n = nibble(s[size_t(i * 6 + k)]); if (n < 0) return false; c = c << 4 | uint32_t(n); }
    colors[i] = 0xff000000u | c;
  }
  return true;
}

/* a tile line's PATTERN: the hash of a pattern in the ROM, or the pattern itself */
bool read_tile(const Rom &rom, const std::string &s, uint16_t pattern[16])
{
  if (s.size() != 16) return read_pattern(s, pattern);
  char *end = nullptr;
  const uint64_t hash = strtoull(s.c_str(), &end, 16);
  return end == s.c_str() + 16 && rom.pattern(hash, pattern);
}
/* a texture line's texels: @BASE:HASH in the ROM, or the texels themselves */
bool read_texture(const Rom &rom, const std::string &s, uint16_t th0, uint16_t th2, std::vector<uint8_t> &texels)
{
  if (!s.empty() && s[0] == '@')
  {
    char *end = nullptr;
    const unsigned long base = strtoul(s.c_str() + 1, &end, 16);
    if (*end != ':' || strlen(end + 1) != 16) return false;
    const uint64_t hash = strtoull(end + 1, &end, 16);
    return *end == 0 && rom.texels(uint32_t(base), th0, th2, texels) && fnv(texels.data(), texels.size()) == hash;
  }
  if (s.size() != size_t(texture_w(th0) * texture_h(th0))) return false;
  texels.resize(s.size());
  for (size_t i = 0; i < s.size(); i++) { const int n = nibble(s[i]); if (n < 0) return false; texels[i] = uint8_t(n); }
  return true;
}

template <class Cells>
uint64_t piece_key(int w, int h, const Cells &cells)
{
  uint64_t key = fnv(&w, sizeof w);
  key = fnv(&h, sizeof h, key);
  for (const auto &c : cells) key = fnv(&c.on, 1, fnv(c.pattern, sizeof c.pattern, key));
  return key;
}

uint32_t texture_place(uint16_t th0, uint16_t th2) { return uint32_t(th2 & 0x17ff) | uint32_t(th0 & 0x3f) << 16; }

}  // namespace

uint64_t fnv(const void *data, size_t bytes, uint64_t h)
{
  const uint8_t *b = static_cast<const uint8_t *>(data);
  for (size_t i = 0; i < bytes; i++) { h ^= b[i]; h *= 0x100000001b3ull; }
  return h;
}

void read_texels(const uint32_t *tex0, const uint32_t *tex1, uint16_t th0, uint16_t th2, std::vector<uint8_t> &out)
{
  const int w = texture_w(th0), h = texture_h(th0);
  const uint32_t *sheet = (th2 & 0x1000) ? tex1 : tex0;
  const int bx = 32 * (th2 & 0x3f), by = 32 * ((th2 >> 6) & 0x1f);
  out.resize(size_t(w) * size_t(h));
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) out[size_t(y) * size_t(w) + size_t(x)] = texel(sheet, bx, by, x, y);
}

/* ---- the data ROM ---- */

bool Rom::pattern(uint64_t hash, uint16_t out[16]) const
{
  if (!data_) return false;
  const std::vector<uint8_t> &d = *data_;
  if (patterns_.empty())
  {
    patterns_.resize(d.size() / 32);
    for (size_t i = 0; i < patterns_.size(); i++)
    {
      uint16_t p[16];
      for (int k = 0; k < 16; k++) p[k] = uint16_t(d[i * 32 + size_t(k) * 2] << 8 | d[i * 32 + size_t(k) * 2 + 1]);
      patterns_[i] = {fnv(p, sizeof p), uint32_t(i * 32)};
    }
    std::sort(patterns_.begin(), patterns_.end());
  }
  const auto it = std::lower_bound(patterns_.begin(), patterns_.end(), std::make_pair(hash, 0u));
  if (it == patterns_.end() || it->first != hash) return false;
  for (int k = 0; k < 16; k++) out[k] = uint16_t(d[it->second + size_t(k) * 2] << 8 | d[it->second + size_t(k) * 2 + 1]);
  return true;
}

bool Rom::texels(uint32_t base, uint16_t th0, uint16_t th2, std::vector<uint8_t> &out) const
{
  if (!data_) return false;
  const std::vector<uint8_t> &d = *data_;
  const int w = texture_w(th0), h = texture_h(th0);
  const int bx = 32 * (th2 & 0x3f), by = 32 * ((th2 >> 6) & 0x1f);
  out.resize(size_t(w) * size_t(h));
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
    {
      const size_t at = size_t(base) + size_t(texel_word(bx, by, x, y)) * 2;
      if (at + 1 >= d.size()) return false;
      out[size_t(y) * size_t(w) + size_t(x)] = texel_in(uint32_t(d[at] | d[at + 1] << 8), x, y);
    }
  return true;
}

bool Rom::find(uint16_t th0, uint16_t th2, const std::vector<uint8_t> &want, uint32_t &base) const
{
  if (!data_) return false;
  const std::vector<uint8_t> &d = *data_;
  std::vector<uint8_t> got;
  auto fits = [&](uint32_t b) { return texels(b, th0, th2, got) && got == want; };
  for (uint32_t b : bases_) if (fits(b)) { base = b; return true; }
  /* a row of words, the one with the most different bytes (fewest places in the ROM); a row
   * runs on in RAM while x stays on one side of the 1024 fold */
  const int w = texture_w(th0), h = texture_h(th0);
  const int bx = 32 * (th2 & 0x3f), by = 32 * ((th2 >> 6) & 0x1f);
  if (want.size() != size_t(w) * size_t(h)) return false;
  int run = 0;
  while (run < w && (bx + run >= 1024) == (bx >= 1024)) run++;
  std::vector<uint8_t> row, best_row;
  int best_y = -1;
  size_t best_kinds = 0;
  for (int y = 0; y < h; y += 2)
  {
    row.clear();
    for (int x = 0; x + 1 < run; x += 2)
    {
      auto t = [&](int dx, int dy) { return uint32_t(want[size_t(y + dy) * size_t(w) + size_t(x + dx)]); };
      const uint32_t word = t(0, 0) << 12 | t(1, 0) << 8 | t(0, 1) << 4 | t(1, 1);
      row.push_back(uint8_t(word)); row.push_back(uint8_t(word >> 8));
    }
    bool kind[256] = {};
    size_t kinds = 0;
    for (uint8_t c : row) if (!kind[c]) { kind[c] = true; kinds++; }
    if (kinds > best_kinds) { best_kinds = kinds; best_y = y; best_row = row; }
  }
  if (best_y < 0 || best_row.empty()) return false;
  const size_t first = size_t(texel_word(bx, by, 0, best_y)) * 2;
  for (auto it = d.begin(); (it = std::search(it, d.end(), best_row.begin(), best_row.end())) != d.end(); ++it)
  {
    const size_t at = size_t(it - d.begin());
    if (at < first || at - first > 0xffffffffu || !fits(uint32_t(at - first))) continue;
    base = uint32_t(at - first);
    bases_.push_back(base);
    return true;
  }
  return false;
}

/* ---- --dump-hud ---- */

void Dumper::tiles(const uint16_t *tile_ram, const uint16_t *char_ram, uint16_t tile_mask, const uint32_t *pens, const uint32_t *cells)
{
  frame_++;
  std::vector<uint8_t> seen(2 * MAP, 0);                /* the front planes: maps 0 and 1 */
  for (int i = 0; i < W * H; i++)
    if (const uint32_t c = cells[i]; c && (c - 1) >> 12 < 2) seen[c - 1] = 1;
  auto pattern = [&](uint16_t val) { return char_ram + size_t(val & tile_mask) * 16; };
  auto blank = [&](uint16_t val) { const uint16_t *p = pattern(val); return std::all_of(p, p + 16, [](uint16_t w) { return w == 0; }); };
  for (int map = 0; map < 2; map++)
  {
    const uint16_t *m = tile_ram + (map << 12);
    std::vector<uint8_t> on(MAP);
    for (int c = 0; c < MAP; c++) on[size_t(c)] = seen[size_t(map * MAP + c)] && !blank(m[c]);
    std::vector<int> group, todo;
    for (int start = 0; start < MAP; start++)
    {
      if (!on[size_t(start)]) continue;
      /* the tiles next to each other (also corner to corner) are one piece */
      group.clear(); todo.assign(1, start); on[size_t(start)] = 0;
      int x0 = 64, y0 = 64, x1 = -1, y1 = -1;
      while (!todo.empty())
      {
        const int c = todo.back(); todo.pop_back();
        group.push_back(c);
        const int cx = c & 63, cy = c >> 6;
        x0 = std::min(x0, cx); x1 = std::max(x1, cx); y0 = std::min(y0, cy); y1 = std::max(y1, cy);
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++)
          {
            const int nx = cx + dx, ny = cy + dy;
            if (nx < 0 || nx > 63 || ny < 0 || ny > 63 || !on[size_t(ny * 64 + nx)]) continue;
            on[size_t(ny * 64 + nx)] = 0;
            todo.push_back(ny * 64 + nx);
          }
      }
      Piece p;
      p.w = x1 - x0 + 1; p.h = y1 - y0 + 1;
      p.cells.resize(size_t(p.w * p.h));
      for (int c : group)
      {
        Cell &cell = p.cells[size_t(((c >> 6) - y0) * p.w + (c & 63) - x0)];
        cell.on = true;
        memcpy(cell.pattern, pattern(m[c]), sizeof cell.pattern);
        const uint32_t bank = (m[c] >> 7) & 0xff;
        cell.bank = uint8_t(bank);
        for (int k = 0; k < 16; k++) cell.pens[k] = pens[((bank << 4) | uint32_t(k)) & 0xfff];
        for (int y = 0; y < 8; y++)
          for (int x = 0; x < 8; x++)
            if (const uint32_t pen = pixel_of(cell.pattern, x, y)) cell.brightness += brightness_of(cell.pens[pen]);
        p.brightness += cell.brightness;
      }
      p.key = piece_key(p.w, p.h, p.cells);
      keep(std::move(p));
    }
  }
}

void Dumper::texture(const TextureUse &use, const uint32_t *tex0, const uint32_t *tex1)
{
  Piece p;
  p.texture = true;
  p.th0 = use.th0; p.th2 = use.th2;
  p.w = texture_w(use.th0); p.h = texture_h(use.th0);
  memcpy(p.colors, use.colors, sizeof p.colors);
  read_texels(tex0, tex1, use.th0, use.th2, p.texels);
  const bool translucent = use.th0 & 0x2000;
  for (uint8_t t : p.texels) if (!(translucent && t == 15)) p.brightness += brightness_of(p.colors[t]);
  const uint32_t place = texture_place(use.th0, use.th2);
  p.key = fnv(p.texels.data(), p.texels.size(), fnv(&place, sizeof place)) ^ (translucent ? 1 : 0);
  keep(std::move(p));
}

void Dumper::keep(Piece &&p)
{
  if (auto it = by_key_.find(p.key); it != by_key_.end())
  {
    Piece &e = pieces_[it->second];
    if (e.last != frame_) { e.last = frame_; e.frames++; }
    /* its colours are kept from the brightest time (not half way through a fade) */
    if (p.brightness <= e.brightness) return;
    e.brightness = p.brightness;
    if (e.texture) { memcpy(e.colors, p.colors, sizeof e.colors); return; }
    for (size_t i = 0; i < e.cells.size(); i++)
    {
      if (!e.cells[i].on) continue;
      memcpy(e.cells[i].pens, p.cells[i].pens, sizeof e.cells[i].pens);
      e.cells[i].brightness = p.cells[i].brightness;
    }
    return;
  }
  uint32_t frames = 1;
  if (!p.texture)
  {
    /* a piece made only of tiles seen before is kept once a second frame shows it: what passes
     * by for a single frame (a counter going up over something else) would only add mixtures */
    bool fresh = false;
    for (const Cell &c : p.cells) fresh = fresh || (c.on && !known_.count(fnv(c.pattern, sizeof c.pattern)));
    if (!fresh)
    {
      Pending &q = pending_[p.key];
      if (q.last != frame_) { q.last = frame_; q.frames++; }
      if (q.frames < 2) return;
      frames = q.frames;
      pending_.erase(p.key);
    }
    for (const Cell &c : p.cells) if (c.on) known_[fnv(c.pattern, sizeof c.pattern)]++;
  }
  p.frames = frames; p.last = frame_;
  by_key_[p.key] = pieces_.size();
  pieces_.push_back(std::move(p));
}

/* a line of a layout file, split at its spaces; false at the end of the file */
static bool read_line(FILE *f, std::string &line, std::vector<std::string> &words)
{
  line.clear(); words.clear();
  int ch;
  while ((ch = fgetc(f)) != EOF && ch != '\n') if (ch != '\r') line += char(ch);
  if (line.empty() && ch == EOF) return false;
  for (size_t i = 0; i < line.size();)
  {
    while (i < line.size() && line[i] == ' ') i++;
    const size_t j = line.find(' ', i);
    if (i < line.size()) words.push_back(line.substr(i, j == std::string::npos ? std::string::npos : j - i));
    i = j == std::string::npos ? line.size() : j;
  }
  return true;
}

/* the layouts of the sheets in dir (hud_*.txt), in order */
static std::vector<std::string> sheet_names(const std::string &dir)
{
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto &e : std::filesystem::directory_iterator(dir, ec))
  {
    const std::string n = e.path().filename().string();
    if (e.is_regular_file(ec) && n.size() > 8 && n.compare(0, 4, "hud_") == 0 && n.compare(n.size() - 4, 4, ".txt") == 0) names.push_back(n.substr(0, n.size() - 4));
  }
  std::sort(names.begin(), names.end());
  return names;
}

bool Dumper::load(const std::string &dir, const std::vector<uint8_t> &rom)
{
  rom_ = Rom(&rom);
  size_t tiles = 0, textures = 0, sheets = 0;
  for (const std::string &name : sheet_names(dir))
  {
    FILE *f = fopen((dir + "/" + name + ".txt").c_str(), "r");
    if (!f) continue;
    sheets++;
    next_sheet_ = std::max(next_sheet_, atoi(name.c_str() + 4) + 1);
    std::string line;
    std::vector<std::string> words;
    Piece piece;
    int px = 0, py = 0;
    auto finish = [&]() {
      if (piece.w == 0) return;
      piece.key = piece_key(piece.w, piece.h, piece.cells);
      for (const Cell &c : piece.cells)
        if (c.on) { piece.brightness += c.brightness; known_[fnv(c.pattern, sizeof c.pattern)]++; }
      piece.loaded = true;
      by_key_[piece.key] = pieces_.size();
      pieces_.push_back(std::move(piece));
      piece = Piece();
    };
    while (read_line(f, line, words))
    {
      if (words.size() == 6 && words[0] == "#" && words[1] == "piece")
      {
        finish();
        px = atoi(words[2].c_str()); py = atoi(words[3].c_str());
        const int w = atoi(words[4].c_str()) / 8, h = atoi(words[5].c_str()) / 8;
        if (w <= 0 || h <= 0 || w > 64 || h > 64) continue;
        piece.w = w; piece.h = h;
        piece.cells.resize(size_t(w * h));
      }
      else if (words.size() == 5 && (words[0] == "tile" || words[0] == "copy") && piece.w)
      {
        const int cx = (atoi(words[1].c_str()) - px) / 8, cy = (atoi(words[2].c_str()) - py) / 8;
        if (cx < 0 || cy < 0 || cx >= piece.w || cy >= piece.h) continue;
        Cell &c = piece.cells[size_t(cy * piece.w + cx)];
        if (!read_tile(rom_, words[3], c.pattern) || !read_colors(words[4], c.pens)) continue;
        c.on = true;
        for (int y = 0; y < 8; y++)
          for (int x = 0; x < 8; x++)
            if (const uint32_t pen = pixel_of(c.pattern, x, y)) c.brightness += brightness_of(c.pens[pen]);
        tiles += words[0] == "tile";
      }
      else if (words.size() == 10 && words[0] == "texture")
      {
        finish();
        Piece p;
        p.texture = true;
        p.w = atoi(words[3].c_str()); p.h = atoi(words[4].c_str());
        p.th0 = uint16_t(strtoul(words[5].c_str(), nullptr, 16)); p.th2 = uint16_t(strtoul(words[6].c_str(), nullptr, 16));
        if (p.w != texture_w(p.th0) || p.h != texture_h(p.th0) || !read_colors(words[8], p.colors) || !read_texture(rom_, words[9], p.th0, p.th2, p.texels)) continue;
        const bool translucent = p.th0 & 0x2000;
        for (uint8_t t : p.texels) if (!(translucent && t == 15)) p.brightness += brightness_of(p.colors[t]);
        const uint32_t place = texture_place(p.th0, p.th2);
        p.key = fnv(p.texels.data(), p.texels.size(), fnv(&place, sizeof place)) ^ (translucent ? 1 : 0);
        p.loaded = true;
        by_key_[p.key] = pieces_.size();
        pieces_.push_back(std::move(p));
        textures++;
      }
    }
    finish();
    fclose(f);
  }
  if (sheets) printf("hud: %s: %zu sheets with %zu tiles and %zu textures kept\n", dir.c_str(), sheets, tiles, textures);
  return sheets > 0;
}

bool Dumper::write(const std::string &dir) const
{
  /* which pictures go in the new sheets. First the pictures that pass over others are taken out
   * of them: a piece the game showed for a while (RELOAD, a heart, PUSH START) found in a bigger
   * one (most of its tiles, in their places, with a colour bank the rest does not use) is a
   * picture of its own there, so those tiles leave
   * the bigger one, and what stays falls apart into new pieces (RELOAD blinking over the results
   * gives RELOAD, the results). Then the pieces shown the longest go first (a message as it
   * stays, not half typed), each one only if it has a tile none before has */
  const size_t n_pieces = pieces_.size();
  std::vector<std::vector<uint64_t>> hashes(n_pieces);
  std::vector<size_t> on(n_pieces, 0);
  for (size_t i = 0; i < n_pieces; i++)
  {
    const Piece &p = pieces_[i];
    if (p.texture) continue;
    hashes[i].resize(p.cells.size(), 0);
    for (size_t k = 0; k < p.cells.size(); k++)
      if (p.cells[k].on) { hashes[i][k] = fnv(p.cells[k].pattern, sizeof p.cells[k].pattern); on[i]++; }
  }
  std::unordered_map<uint64_t, std::vector<std::pair<size_t, size_t>>> anchors;     /* tile -> (piece, cell) */
  for (size_t i = 0; i < n_pieces; i++)
  {
    if (pieces_[i].texture || pieces_[i].frames < STABLE || on[i] < 4) continue;
    size_t first = SIZE_MAX, last = 0;
    for (size_t k = 0; k < hashes[i].size(); k++) if (pieces_[i].cells[k].on) { first = std::min(first, k); last = k; }
    anchors[hashes[i][first]].push_back({i, first});
    if (last != first) anchors[hashes[i][last]].push_back({i, last});
  }
  struct Chosen { size_t from; uint32_t frames; Piece piece; };
  std::vector<Chosen> parts;
  for (size_t i = 0; i < n_pieces; i++)
  {
    const Piece &p = pieces_[i];
    if (p.loaded) continue;
    if (p.texture) { parts.push_back({i, p.frames, p}); continue; }
    std::vector<uint8_t> out(p.cells.size(), 0);
    std::vector<uint64_t> tried;
    for (size_t k = 0; k < p.cells.size(); k++)
    {
      if (!p.cells[k].on) continue;
      const auto a = anchors.find(hashes[i][k]);
      if (a == anchors.end()) continue;
      for (const auto &[si, sk] : a->second)
      {
        if (si == i || on[si] >= on[i]) continue;
        const Piece &e = pieces_[si];
        const int ox = int(k) % p.w - int(sk) % e.w, oy = int(k) / p.w - int(sk) / e.w;
        if (ox < 0 || oy < 0 || ox + e.w > p.w || oy + e.h > p.h) continue;
        const uint64_t id = uint64_t(si) << 16 | uint64_t(ox) << 8 | uint64_t(oy);
        if (std::find(tried.begin(), tried.end(), id) != tried.end()) continue;
        tried.push_back(id);
        size_t match = 0;
        for (size_t c = 0; c < e.cells.size(); c++)
        {
          if (!e.cells[c].on) continue;
          const size_t at = size_t((oy + int(c) / e.w) * p.w + ox + int(c) % e.w);
          match += p.cells[at].on && hashes[i][at] == hashes[si][c];
        }
        if (match * 4 < on[si] * 3) continue;
        /* and it has colours of its own there (a word of a line of text is not a picture over it) */
        std::vector<uint8_t> mine(p.cells.size(), 0);
        bool bank_in[256] = {}, bank_out[256] = {};
        for (size_t c = 0; c < e.cells.size(); c++)
        {
          const size_t at = size_t((oy + int(c) / e.w) * p.w + ox + int(c) % e.w);
          if (e.cells[c].on && p.cells[at].on && hashes[i][at] == hashes[si][c]) { mine[at] = 1; bank_in[p.cells[at].bank] = true; }
        }
        for (size_t c = 0; c < p.cells.size(); c++) if (p.cells[c].on && !mine[c]) bank_out[p.cells[c].bank] = true;
        bool own = false;
        for (int bk = 0; bk < 256; bk++) own = own || (bank_in[bk] && !bank_out[bk]);
        if (!own) continue;
        for (size_t c = 0; c < p.cells.size(); c++) out[c] |= mine[c];
      }
    }
    /* what is left, as pieces (tiles next to each other, also corner to corner) */
    std::vector<uint8_t> left(p.cells.size(), 0);
    for (size_t k = 0; k < p.cells.size(); k++) left[k] = p.cells[k].on && !out[k];
    for (size_t start = 0; start < left.size(); start++)
    {
      if (!left[start]) continue;
      std::vector<size_t> group, todo(1, start);
      left[start] = 0;
      int x0 = p.w, y0 = p.h, x1 = -1, y1 = -1;
      while (!todo.empty())
      {
        const size_t k = todo.back(); todo.pop_back();
        group.push_back(k);
        const int cx = int(k) % p.w, cy = int(k) / p.w;
        x0 = std::min(x0, cx); x1 = std::max(x1, cx); y0 = std::min(y0, cy); y1 = std::max(y1, cy);
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++)
          {
            const int nx = cx + dx, ny = cy + dy;
            if (nx < 0 || ny < 0 || nx >= p.w || ny >= p.h || !left[size_t(ny * p.w + nx)]) continue;
            left[size_t(ny * p.w + nx)] = 0;
            todo.push_back(size_t(ny * p.w + nx));
          }
      }
      Piece q;
      q.w = x1 - x0 + 1; q.h = y1 - y0 + 1;
      q.cells.resize(size_t(q.w * q.h));
      for (size_t k : group) q.cells[size_t((int(k) / p.w - y0) * q.w + int(k) % p.w - x0)] = p.cells[k];
      parts.push_back({i, p.frames, std::move(q)});
    }
  }
  std::stable_sort(parts.begin(), parts.end(), [](const Chosen &a, const Chosen &b) {
    if (a.frames != b.frames) return a.frames > b.frames;
    return a.piece.cells.size() > b.piece.cells.size();
  });
  std::unordered_map<uint64_t, bool> covered, in_old;             /* tile patterns taken, and in the sheets loaded */
  for (const Piece &p : pieces_)
    if (p.loaded) for (const Cell &c : p.cells) if (c.on) in_old[fnv(c.pattern, sizeof c.pattern)] = covered[fnv(c.pattern, sizeof c.pattern)] = true;
  std::vector<Chosen> chosen;
  for (Chosen &c : parts)
  {
    if (c.piece.texture) { chosen.push_back(std::move(c)); continue; }
    bool fresh = false;
    for (const Cell &cell : c.piece.cells) fresh = fresh || (cell.on && !covered.count(fnv(cell.pattern, sizeof cell.pattern)));
    if (!fresh) continue;
    for (const Cell &cell : c.piece.cells) if (cell.on) covered[fnv(cell.pattern, sizeof cell.pattern)] = true;
    chosen.push_back(std::move(c));
  }
  /* in the order the game showed them, so a sheet holds what goes together (the attract mode,
   * a stage, its results) */
  std::stable_sort(chosen.begin(), chosen.end(), [](const Chosen &a, const Chosen &b) { return a.from < b.from; });
  auto pw = [&](const Piece &p) { return p.texture ? p.w : p.w * 8; };
  auto ph = [&](const Piece &p) { return p.texture ? p.h : p.h * 8; };
  /* shelves, tallest first: the sheet's size, and each piece's place */
  auto shelve = [&](const std::vector<size_t> &items, std::vector<std::pair<int, int>> *at) {
    std::vector<size_t> sorted(items);
    std::stable_sort(sorted.begin(), sorted.end(), [&](size_t a, size_t b) {
      const Piece &pa = chosen[a].piece, &pb = chosen[b].piece;
      return ph(pa) != ph(pb) ? ph(pa) > ph(pb) : pw(pa) > pw(pb);
    });
    int sw = SHEET;
    for (size_t i : items) sw = std::max(sw, pw(chosen[i].piece) + 2 * PAD);
    sw = (sw + ALIGN - 1) / ALIGN * ALIGN;
    int x = PAD, y = PAD, shelf = 0;
    for (size_t i : sorted)
    {
      const Piece &p = chosen[i].piece;
      if (x + pw(p) + PAD > sw) { x = PAD; y += shelf + PAD; shelf = 0; }
      if (at) (*at)[i] = {x, y};
      x += pw(p) + PAD; shelf = std::max(shelf, ph(p));
    }
    return std::make_pair(sw, std::max(ALIGN, (y + shelf + PAD + ALIGN - 1) / ALIGN * ALIGN));
  };
  std::vector<std::vector<size_t>> sheets;
  for (size_t i = 0; i < chosen.size(); i++)
  {
    if (!sheets.empty())
    {
      std::vector<size_t> more(sheets.back());
      more.push_back(i);
      if (shelve(more, nullptr).second <= SHEET) { sheets.back().swap(more); continue; }
    }
    sheets.push_back({i});
  }

  /* the copy of each new tile the game uses when it is not painted differently elsewhere: its
   * brightest (a tile already in an old sheet has its own there) */
  std::unordered_map<uint64_t, std::pair<size_t, size_t>> best;
  for (size_t i = 0; i < chosen.size(); i++)
    for (size_t k = 0; k < chosen[i].piece.cells.size(); k++)
    {
      const Cell &c = chosen[i].piece.cells[k];
      if (!c.on) continue;
      const uint64_t h = fnv(c.pattern, sizeof c.pattern);
      if (in_old.count(h)) continue;
      const auto b = best.find(h);
      if (b == best.end() || c.brightness > chosen[b->second.first].piece.cells[b->second.second].brightness) best[h] = {i, k};
    }

  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  std::vector<std::pair<int, int>> at(chosen.size());
  size_t all_tiles = 0, all_textures = 0;
  for (size_t s = 0; s < sheets.size(); s++)
  {
    const auto [sw, sh] = shelve(sheets[s], &at);
    char name[32];
    snprintf(name, sizeof name, "hud_%02d", next_sheet_ + int(s));
    const std::string txt = dir + "/" + name + ".txt", png = dir + "/" + name + ".png";
    std::vector<uint8_t> rgba(size_t(sw) * size_t(sh) * 4, 0);
    FILE *f = fopen(txt.c_str(), "w");
    if (!f) { printf("hud: cannot write %s\n", txt.c_str()); return false; }
    fprintf(f, "# Virtua Cop 2 HD HUD sheet, written by --dump-hud.\n"
               "# Paint or upscale %s.png (at any size that keeps its proportions, with transparency or\n"
               "# without) and put it with this file in textures/hud/ next to the game. Every piece must\n"
               "# stay where it is. Any sheets can be there: the others show as the game draws them.\n"
               "# tile X Y PATTERN PENS: an 8x8 tile of the 2D planes; PATTERN the hash of its 64 pixels'\n"
               "#   pens, read from data.bin (or the pens themselves, 0 transparent), PENS the colours of\n"
               "#   pens 0-15 when it was taken (they follow the game's)\n"
               "# copy ...: the same tile again elsewhere (a letter in another word). The game uses the place\n"
               "#   painted the most (the most different from the dump), or a tile line when they are alike\n"
               "# texture X Y W H TH0 TH2 TRANSLUCENT COLOURS @ROM:HASH: a texture of the HUD's polygons,\n"
               "#   its texels read from data.bin as texture RAM at ROM (or the texels themselves; value 15\n"
               "#   is transparent when TRANSLUCENT), COLOURS how values 0-15 looked\n",
            name);
    fprintf(f, "atlas %d %d\n", sw, sh);
    size_t tiles = 0, textures = 0;
    std::vector<size_t> items(sheets[s]);
    std::sort(items.begin(), items.end(), [&](size_t a, size_t b) { return at[a].second != at[b].second ? at[a].second < at[b].second : at[a].first < at[b].first; });
    for (size_t i : items)
    {
      const Piece &p = chosen[i].piece;
      const int px = at[i].first, py = at[i].second;
      if (p.texture)
      {
        const bool translucent = p.th0 & 0x2000;
        paint(rgba, sw, px, py, p.w, p.h, p.colors, translucent ? 15 : -1, [&](int tx, int ty) { return p.texels[size_t(ty * p.w + tx)]; });
        std::string texels;
        uint32_t base = 0;
        if (rom_.find(p.th0, p.th2, p.texels, base))
        {
          char where[48];
          snprintf(where, sizeof where, "@%x:%016llx", base, (unsigned long long)fnv(p.texels.data(), p.texels.size()));
          texels = where;
        }
        else                                                     /* not in the ROM: the texels themselves */
        {
          static const char digits[] = "0123456789abcdef";
          for (uint8_t t : p.texels) texels += digits[t & 15];
        }
        fprintf(f, "texture %d %d %d %d %04x %04x %d %s %s\n", px, py, p.w, p.h, p.th0, p.th2, translucent ? 1 : 0,
                colors_hex(p.colors).c_str(), texels.c_str());
        textures++;
        continue;
      }
      fprintf(f, "# piece %d %d %d %d\n", px, py, p.w * 8, p.h * 8);
      for (int cy = 0; cy < p.h; cy++)
        for (int cx = 0; cx < p.w; cx++)
        {
          const size_t k = size_t(cy * p.w + cx);
          const Cell &c = p.cells[k];
          if (!c.on) continue;
          const int tx = px + cx * 8, ty = py + cy * 8;
          paint(rgba, sw, tx, ty, 8, 8, c.pens, 0, [&](int x8, int y8) { return pixel_of(c.pattern, x8, y8); });
          const uint64_t hash = fnv(c.pattern, sizeof c.pattern);
          const auto b = best.find(hash);
          const bool listed = b != best.end() && b->second == std::make_pair(i, k);
          uint16_t in_rom[16];
          char name16[24];
          snprintf(name16, sizeof name16, "%016llx", (unsigned long long)hash);
          const bool by_hash = rom_.pattern(hash, in_rom) && !memcmp(in_rom, c.pattern, sizeof in_rom);
          fprintf(f, "%s %d %d %s %s\n", listed ? "tile" : "copy", tx, ty, by_hash ? name16 : pattern_hex(c.pattern).c_str(), colors_hex(c.pens).c_str());
          tiles += listed;
        }
    }
    const bool ok = fclose(f) == 0;
    if (!ok || !stbi_write_png(png.c_str(), sw, sh, 4, rgba.data(), sw * 4)) { printf("hud: cannot write %s\n", png.c_str()); return false; }
    printf("hud: %s (%dx%d): %zu tiles, %zu textures\n", png.c_str(), sw, sh, tiles, textures);
    all_tiles += tiles; all_textures += textures;
  }
  if (sheets.empty()) printf("hud: nothing new for %s\n", dir.c_str());
  else printf("hud: %zu new sheets in %s: %zu tiles, %zu textures\n", sheets.size(), dir.c_str(), all_tiles, all_textures);
  return true;
}

/* ---- textures/hud ---- */

namespace {

struct Entry
{
  int x = 0, y = 0, w = 8, h = 8;
  uint32_t colors[16] = {};
  int clear = 0;                      /* the transparent value (-1 none) */
  std::vector<uint8_t> values;        /* w x h */
  uint8_t candidates[16] = {};
  int count = 0;
  bool own_alpha = true;              /* its sheet has transparency */
  int piece = -1;                     /* the piece a tile is in (in all the sheets) */
};

/* one level of the pack from its straight RGBA (floats 0-255, alpha 0-1). The top byte says whose
 * a pixel is, for the window drawing a picture past a tile's edge (shaders/join.frag), which
 * takes only what was painted around that tile's row or column, not the next one's (two hearts
 * of three would show a strip of the third): 255 a pixel of the dump's own picture, else
 * 1 + the column and row (each & 7) of the tile nearest it */
void decompose(const std::vector<float> &rgba, int lw, int lh, float k, int aw, int ah, const std::vector<int32_t> &owner,
               const std::vector<float> &ref_alpha, const std::vector<Entry> &entries, std::vector<uint32_t> &pens, std::vector<uint32_t> &rest)
{
  pens.assign(size_t(lw) * size_t(lh), 0);
  rest.assign(size_t(lw) * size_t(lh), 0xff808080u);
  auto rows = [&](int from, int to) {
    for (int y = from; y < to; y++)
      for (int x = 0; x < lw; x++)
      {
        const size_t at = size_t(y) * size_t(lw) + size_t(x);
        const float *c = &rgba[at * 4];
        const int alpha = int(std::lround(std::clamp(c[3], 0.f, 1.f) * 255.f));
        if (alpha == 0) continue;
        const int ox = std::min(aw - 1, int((float(x) + 0.5f) / k)), oy = std::min(ah - 1, int((float(y) + 0.5f) / k));
        const int32_t o = owner[size_t(oy) * size_t(aw) + size_t(ox)];
        if (o < 0 || entries[size_t(o)].count == 0) continue;
        const Entry &e = entries[size_t(o)];
        float ref[16][3];
        for (int i = 0; i < e.count; i++)
        {
          const uint32_t v = e.colors[e.candidates[i]];
          ref[i][0] = float((v >> 16) & 255); ref[i][1] = float((v >> 8) & 255); ref[i][2] = float(v & 255);
        }
        auto dist = [&](const float *p) { const float a = c[0] - p[0], b = c[1] - p[1], d = c[2] - p[2]; return a * a + b * b + d * d; };
        int a = 0;
        for (int i = 1; i < e.count; i++) if (dist(ref[i]) < dist(ref[a])) a = i;
        int b = a;
        float t = 0.f, err = dist(ref[a]);
        for (int i = 0; i < e.count; i++)
        {
          if (i == a) continue;
          const float d[3] = {ref[i][0] - ref[a][0], ref[i][1] - ref[a][1], ref[i][2] - ref[a][2]};
          const float len = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
          if (len <= 0.f) continue;
          const float s = std::clamp(((c[0] - ref[a][0]) * d[0] + (c[1] - ref[a][1]) * d[1] + (c[2] - ref[a][2]) * d[2]) / len, 0.f, 1.f);
          const float m[3] = {ref[a][0] + s * d[0], ref[a][1] + s * d[1], ref[a][2] + s * d[2]};
          const float e2 = dist(m);
          if (e2 < err) { err = e2; b = i; t = s; }
        }
        const int ti = int(std::lround(t * 255.f));
        const float ts = float(ti) / 255.f;
        uint32_t r = 0xff000000u;
        for (int ch = 0; ch < 3; ch++)
        {
          const float m = ref[a][ch] + ts * (ref[b][ch] - ref[a][ch]);
          r |= uint32_t(std::clamp(int(std::lround((c[ch] - m) * 0.5f)) + 128, 0, 255)) << (8 * ch);
        }
        const uint32_t whose = ref_alpha[size_t(oy) * size_t(aw) + size_t(ox)] > 0.f ? 255u : 1u + uint32_t((e.x >> 3) & 7) + uint32_t((e.y >> 3) & 7) * 8u;
        pens[at] = uint32_t(e.candidates[a] | e.candidates[b] << 4) | uint32_t(ti) << 8 | uint32_t(alpha) << 16 | whose << 24;
        rest[at] = r;
      }
  };
  const int n = std::clamp(int(std::thread::hardware_concurrency()), 1, 16);
  std::vector<std::thread> pool;
  for (int i = 0; i < n; i++) pool.emplace_back(rows, lh * i / n, lh * (i + 1) / n);
  for (std::thread &t : pool) t.join();
}

}  // namespace

namespace {

/* where a piece (or a shape of one) was found in the picture: its size and how far it was moved */
struct Fit { float s = 1.f, dx = 0.f, dy = 0.f; bool ok = false; };
/* all a sheet's: what align_pieces looks for, a few seconds a sheet; saved beside the sheet
 * (hud_NN.fit) so the next time it is only put back. `key` is the hash of all the search looks at */
struct Fits { uint64_t key = 0; std::vector<Fit> pieces, shapes; };
/* the search changed: the .fit files made before are not used */
constexpr uint64_t FIT_VERSION = 1;

/* an upscaler or a painter may move a piece by a few pixels, or draw it a little bigger or smaller
 * (a picture made again by an AI often does): each piece is looked for near its place and size,
 * against what the dump had there (alpha and colours), and put back. The number of pieces moved,
 * and by how far at most (pixels of the picture, at the piece's edge); -1 (nothing done) when
 * `known` does not fit this sheet. With `known`, it is not looked for again: the pieces and their
 * shapes go where it says; what was found (or known) is in `found` */
int align_pieces(std::vector<uint8_t> &px, int pw, int ph, int aw, int ah, bool own_alpha, const std::vector<Entry> &entries,
                 const std::vector<std::array<int, 4>> &rects, const Fits *known, Fits &found, int &most)
{
  most = 0;
  const float k = float(pw) / float(aw);
  std::vector<uint32_t> ref(size_t(aw) * size_t(ah), 0);
  for (const Entry &e : entries)
    for (int y = 0; y < e.h; y++)
      for (int x = 0; x < e.w; x++)
      {
        const int v = e.values[size_t(y * e.w + x)];
        if (v != e.clear) ref[size_t(e.y + y) * size_t(aw) + size_t(e.x + x)] = e.colors[v] | 0xff000000u;
      }
  const std::vector<uint8_t> src(px);
  /* the whole sheet up to 15% bigger or smaller, then each piece up to 6 pixels of the dump away
   * from there and 20% bigger or smaller: first coarsely, then finer */
  const int coarse = std::max(1, int(k)), reach = int(std::ceil(6.f * k)), margin = int(std::lround(3.f * k));
  if (known && known->pieces.size() != rects.size()) return -1;
  std::vector<Fit> fits(rects.size());
  struct Box { int x0, y0, x1, y1; float cx, cy; };
  std::vector<Box> boxes;
  for (const auto &r : rects)
  {
    Box b;
    b.x0 = int(std::lround(float(r[0]) * k)); b.y0 = int(std::lround(float(r[1]) * k));
    b.x1 = std::min(pw, int(std::lround(float(r[0] + r[2]) * k))); b.y1 = std::min(ph, int(std::lround(float(r[1] + r[3]) * k)));
    b.cx = 0.5f * float(b.x0 + b.x1); b.cy = 0.5f * float(b.y0 + b.y1);
    boxes.push_back(b);
  }
  /* the shape each pixel of the dump is nearest to (see below), -1 none */
  std::vector<int32_t> nearest(size_t(aw) * size_t(ah), -1);
  /* how far piece ri at size s and moved by dx, dy is from the dump (sampling every step pixels),
   * over the picture's pixels x0-x1, y0-y1 and only those nearest to shape `only` when it is not -1 */
  auto score_in = [&](size_t ri, int x0, int y0, int x1, int y1, int32_t only, float s, float dx, float dy, int step) {
    const Box &b = boxes[ri];
    double d = 0;
    for (int y = y0; y < y1; y += step)
      for (int x = x0; x < x1; x += step)
      {
        /* the dump's pixel under this one's centre: the squares broken() checks (a picture put
         * half a pixel off them was set a pixel further off, and its pieces then failed there) */
        const size_t at = size_t(std::min(ah - 1, int((float(y) + 0.5f) / k))) * size_t(aw) + size_t(std::min(aw - 1, int((float(x) + 0.5f) / k)));
        if (only >= 0 && nearest[at] != only) continue;
        const uint32_t c = ref[at];
        const int ra = c >> 24 ? 255 : 0;
        const int sx = int(std::lround(b.cx + (float(x) + 0.5f - b.cx) * s + dx - 0.5f));
        const int sy = int(std::lround(b.cy + (float(y) + 0.5f - b.cy) * s + dy - 0.5f));
        int h[4] = {0, 0, 0, 0};
        if (sx >= 0 && sy >= 0 && sx < pw && sy < ph)
        {
          const uint8_t *q = &src[(size_t(sy) * size_t(pw) + size_t(sx)) * 4];
          h[3] = own_alpha ? q[3] : 255;
          for (int i = 0; i < 3; i++) h[i] = q[i] * h[3] / 255;
        }
        d += std::abs(h[3] - ra);
        if (ra) d += (std::abs(h[0] - int((c >> 16) & 255)) + std::abs(h[1] - int((c >> 8) & 255)) + std::abs(h[2] - int(c & 255))) / 3.0;
        else d += (h[0] + h[1] + h[2]) / 3.0;
      }
    return d * double(step * step);
  };
  auto score = [&](size_t ri, float s, float dx, float dy, int step) {
    const Box &b = boxes[ri];
    return score_in(ri, b.x0, b.y0, b.x1, b.y1, -1, s, dx, dy, step);
  };
  auto run = [&](size_t count, const std::function<void(size_t)> &job) {
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    const int n = std::clamp(int(std::thread::hardware_concurrency()), 1, 16);
    for (int i = 0; i < n; i++)
      pool.emplace_back([&] { for (size_t at; (at = next++) < count;) job(at); });
    for (std::thread &t : pool) t.join();
  };
  /* the whole picture first: a painter (an AI most of all) often draws the sheet a little bigger or
   * smaller than it was, so the pieces far from its corner are far from their places. Its size g and
   * shift ox, oy put a piece's centre at g * c + o */
  float g = 1.f, ox = 0.f, oy = 0.f;
  if (known) fits = known->pieces;
  else
  {
    /* sizes g0 + gstep * (-gn..gn) and shifts o0 + ostep * (-on..on), the whole sheet sampled every
     * `step` pixels: the best is kept in g, ox, oy */
    auto grid = [&](float g0, float gstep, int gn, float ox0, float oy0, float ostep, int on, int step) {
      const size_t sides = size_t(2 * on + 1), sizes = size_t(2 * gn + 1);
      std::vector<double> total(sizes * sides * sides);
      auto at = [&](size_t i, float &gs, float &sx, float &sy) {
        gs = g0 + gstep * float(int(i / (sides * sides)) - gn);
        sx = ox0 + ostep * float(int(i / sides % sides) - on); sy = oy0 + ostep * float(int(i % sides) - on);
      };
      run(total.size(), [&](size_t i) {
        float gs, sx, sy;
        at(i, gs, sx, sy);
        double d = 0;
        for (size_t ri = 0; ri < boxes.size(); ri++)
          d += score(ri, gs, (gs - 1.f) * boxes[ri].cx + sx, (gs - 1.f) * boxes[ri].cy + sy, step);
        total[i] = d;
      });
      at(size_t(std::min_element(total.begin(), total.end()) - total.begin()), g, ox, oy);
    };
    /* up to 15% bigger or smaller and 16 pixels of the dump away, then finer */
    grid(1.f, 0.02f, 8, 0.f, 0.f, 2.f * k, 8, 4 * coarse);
    grid(g, 0.005f, 4, ox, oy, float(coarse), 3, 2 * coarse);
  }
  /* then each piece near there: where, then what size, then finer; a few hundred tries each */
  if (!known) run(rects.size(), [&](size_t ri) {
    const Box &b = boxes[ri];
    const float px0 = (g - 1.f) * b.cx + ox, py0 = (g - 1.f) * b.cy + oy;
    const int wide = 2 * coarse;
    double best = score(ri, g, px0, py0, wide);
    float bs = g, bx = px0, by = py0;
    for (int dy = -reach / coarse * coarse; dy <= reach; dy += coarse)
      for (int dx = -reach / coarse * coarse; dx <= reach; dx += coarse)
        if (const double d = score(ri, g, px0 + float(dx), py0 + float(dy), wide); d < best) { best = d; bx = px0 + float(dx); by = py0 + float(dy); }
    {
      const float tx = bx, ty = by;
      for (int si = -8; si <= 8; si++)
      {
        if (si == 0) continue;
        const float sc = g * (1.f + 0.025f * float(si));
        for (int dy = -2; dy <= 2; dy++)
          for (int dx = -2; dx <= 2; dx++)
            if (const double d = score(ri, sc, tx + float(dx * coarse), ty + float(dy * coarse), wide); d < best)
            { best = d; bs = sc; bx = tx + float(dx * coarse); by = ty + float(dy * coarse); }
      }
    }
    const int fine = std::max(1, coarse / 2);
    const double still = score(ri, 1.f, 0.f, 0.f, fine);
    best = still;
    const float cs = bs, cx2 = bx, cy2 = by;
    bs = 1.f; bx = by = 0.f;
    for (int si = -5; si <= 5; si++)
      for (int dy = -coarse; dy <= coarse; dy++)
        for (int dx = -coarse; dx <= coarse; dx++)
        {
          const float sc = cs + 0.005f * float(si);
          if (const double d = score(ri, sc, cx2 + float(dx), cy2 + float(dy), fine); d < best) { best = d; bs = sc; bx = cx2 + float(dx); by = cy2 + float(dy); }
        }
    if ((bs == 1.f && bx == 0.f && by == 0.f) || best > still * 0.9) return;
    fits[ri] = {bs, bx, by, true};
  });
  /* a picture drawn again moves its parts a little against each other too (the letters of a logo
   * set a pixel or two apart): each shape of a piece (its pixels that touch in the dump), with the
   * empty pixels nearest to it, is looked for up to 3 pixels of the dump around where its piece put
   * it, and a little bigger or smaller */
  struct Shape { size_t ri; int x0, y0, x1, y1, area; Fit fit; };
  std::vector<Shape> shapes;
  {
    const int reach_shape = 6;                          /* pixels of the dump the empty ones go to their shape */
    std::vector<std::pair<int, int>> queue;
    for (size_t ri = 0; ri < rects.size(); ri++)
    {
      const auto &r = rects[ri];
      const int rx0 = std::max(0, r[0]), ry0 = std::max(0, r[1]), rx1 = std::min(aw, r[0] + r[2]), ry1 = std::min(ah, r[1] + r[3]);
      const size_t first = shapes.size();
      for (int y = ry0; y < ry1; y++)
        for (int x = rx0; x < rx1; x++)
        {
          if (!(ref[size_t(y) * size_t(aw) + size_t(x)] >> 24) || nearest[size_t(y) * size_t(aw) + size_t(x)] >= 0) continue;
          Shape sh{ri, x, y, x + 1, y + 1, 0, fits[ri].ok ? fits[ri] : Fit{}};
          const int32_t id = int32_t(shapes.size());
          queue.assign(1, {x, y});
          nearest[size_t(y) * size_t(aw) + size_t(x)] = id;
          for (size_t q = 0; q < queue.size(); q++)
          {
            const auto [qx, qy] = queue[q];
            sh.area++;
            sh.x0 = std::min(sh.x0, qx); sh.y0 = std::min(sh.y0, qy); sh.x1 = std::max(sh.x1, qx + 1); sh.y1 = std::max(sh.y1, qy + 1);
            for (int ny = qy - 1; ny <= qy + 1; ny++)
              for (int nx = qx - 1; nx <= qx + 1; nx++)
              {
                if (nx < rx0 || ny < ry0 || nx >= rx1 || ny >= ry1) continue;
                const size_t at = size_t(ny) * size_t(aw) + size_t(nx);
                if (!(ref[at] >> 24) || nearest[at] >= 0) continue;
                nearest[at] = id;
                queue.push_back({nx, ny});
              }
          }
          shapes.push_back(sh);
        }
      /* the empty pixels around: to the nearest shape, out to the piece's margin */
      queue.clear();
      for (int y = ry0; y < ry1; y++)
        for (int x = rx0; x < rx1; x++)
          if (const int32_t id = nearest[size_t(y) * size_t(aw) + size_t(x)]; id >= 0 && size_t(id) >= first) queue.push_back({x, y});
      for (size_t q = 0; q < queue.size(); q++)
      {
        const auto [qx, qy] = queue[q];
        const int32_t id = nearest[size_t(qy) * size_t(aw) + size_t(qx)];
        for (int i = 0; i < 4; i++)
        {
          const int nx = qx + (i == 0) - (i == 1), ny = qy + (i == 2) - (i == 3);
          if (nx < std::max(0, rx0 - 2) || ny < std::max(0, ry0 - 2) || nx >= std::min(aw, rx1 + 2) || ny >= std::min(ah, ry1 + 2)) continue;
          const size_t at = size_t(ny) * size_t(aw) + size_t(nx);
          if (nearest[at] >= 0) continue;
          const Shape &sh = shapes[size_t(id)];
          if (nx < sh.x0 - reach_shape || nx >= sh.x1 + reach_shape || ny < sh.y0 - reach_shape || ny >= sh.y1 + reach_shape) continue;
          nearest[at] = id;
          queue.push_back({nx, ny});
        }
      }
    }
    if (known)
    {
      if (known->shapes.size() != shapes.size()) return -1;
      for (size_t si = 0; si < shapes.size(); si++) shapes[si].fit = known->shapes[si];
    }
    else run(shapes.size(), [&](size_t si) {
      Shape &sh = shapes[si];
      if (sh.area < 24) return;                         /* a dot: its piece's place is good enough */
      const int x0 = std::max(0, int(float(sh.x0 - reach_shape) * k)), y0 = std::max(0, int(float(sh.y0 - reach_shape) * k));
      const int x1 = std::min(pw, int(float(sh.x1 + reach_shape) * k)), y1 = std::min(ph, int(float(sh.y1 + reach_shape) * k));
      const int fine = std::max(1, coarse / 2);
      const Fit base = sh.fit;
      const double still = score_in(sh.ri, x0, y0, x1, y1, int32_t(si), base.s, base.dx, base.dy, fine);
      double best = still;
      Fit f = base;
      const int far = int(std::ceil(3.f * k));
      for (int dy = -far; dy <= far; dy += coarse)
        for (int dx = -far; dx <= far; dx += coarse)
          for (int gi = -2; gi <= 2; gi++)
          {
            const float sc = base.s * (1.f + 0.015f * float(gi));
            if (const double d = score_in(sh.ri, x0, y0, x1, y1, int32_t(si), sc, base.dx + float(dx), base.dy + float(dy), 2 * fine); d < best)
            { best = d; f = {sc, base.dx + float(dx), base.dy + float(dy), true}; }
          }
      best = score_in(sh.ri, x0, y0, x1, y1, int32_t(si), f.s, f.dx, f.dy, fine);
      const Fit mid = f;
      for (int dy = -coarse; dy <= coarse; dy++)
        for (int dx = -coarse; dx <= coarse; dx++)
          for (int gi = -2; gi <= 2; gi++)
          {
            const float sc = mid.s * (1.f + 0.005f * float(gi));
            if (const double d = score_in(sh.ri, x0, y0, x1, y1, int32_t(si), sc, mid.dx + float(dx), mid.dy + float(dy), fine); d < best)
            { best = d; f = {sc, mid.dx + float(dx), mid.dy + float(dy), true}; }
          }
      if (best < still * 0.95) sh.fit = f;
    });
  }
  found.pieces = fits;
  found.shapes.resize(shapes.size());
  for (size_t si = 0; si < shapes.size(); si++) found.shapes[si] = shapes[si].fit;
  /* where each shape's pixels came from in the picture (with a pixel of the dump around them): an
   * empty pixel of the dump next to a shape takes that shape's place, but not what the picture has
   * of another shape there (two letters moved apart would show the other's edge twice) */
  std::vector<int32_t> came(size_t(pw) * size_t(ph), -1);
  for (size_t si = 0; si < shapes.size(); si++)
  {
    const Shape &sh = shapes[si];
    const Fit f = sh.fit.ok ? sh.fit : fits[sh.ri].ok ? fits[sh.ri] : Fit{};
    const Box &b = boxes[sh.ri];
    for (int y = std::max(0, sh.y0 - 1); y < std::min(ah, sh.y1 + 1); y++)
      for (int x = std::max(0, sh.x0 - 1); x < std::min(aw, sh.x1 + 1); x++)
      {
        bool mine = false;
        for (int ny = std::max(0, y - 1); ny <= std::min(ah - 1, y + 1) && !mine; ny++)
          for (int nx = std::max(0, x - 1); nx <= std::min(aw - 1, x + 1) && !mine; nx++)
            mine = nearest[size_t(ny) * size_t(aw) + size_t(nx)] == int32_t(si) && (ref[size_t(ny) * size_t(aw) + size_t(nx)] >> 24);
        if (!mine) continue;
        const int sx0 = std::max(0, int(std::floor(b.cx + (float(x) * k - b.cx) * f.s + f.dx))), sy0 = std::max(0, int(std::floor(b.cy + (float(y) * k - b.cy) * f.s + f.dy)));
        const int sx1 = std::min(pw, int(std::ceil(b.cx + (float(x + 1) * k - b.cx) * f.s + f.dx))), sy1 = std::min(ph, int(std::ceil(b.cy + (float(y + 1) * k - b.cy) * f.s + f.dy)));
        for (int yy = sy0; yy < sy1; yy++)
          for (int xx = sx0; xx < sx1; xx++)
          {
            int32_t &c = came[size_t(yy) * size_t(pw) + size_t(xx)];
            c = c == -1 || c == int32_t(si) ? int32_t(si) : -2;   /* -2: two shapes' */
          }
      }
  }
  /* nothing is left outside the pieces' places (and their margins): what a moved piece or shape
   * left behind would show next to it as a copy of its edge */
  {
    std::vector<uint8_t> placed(size_t(pw) * size_t(ph), 0);
    for (const Box &b : boxes)
      for (int y = std::max(0, b.y0 - margin); y < std::min(ph, b.y1 + margin); y++)
        std::fill_n(placed.begin() + ptrdiff_t(size_t(y) * size_t(pw) + size_t(std::max(0, b.x0 - margin))),
                    std::min(pw, b.x1 + margin) - std::max(0, b.x0 - margin), uint8_t(1));
    for (size_t at = 0; at < placed.size(); at++)
      if (!placed[at]) { uint8_t *o = &px[at * 4]; o[0] = o[1] = o[2] = 0; o[3] = own_alpha ? 0 : 255; }
  }
  int moved = 0;
  for (size_t ri = 0; ri < rects.size(); ri++)
  {
    bool any = fits[ri].ok;
    for (const Shape &sh : shapes) any |= sh.ri == ri && sh.fit.ok;
    if (!any) continue;
    const auto &r = rects[ri];
    const int x0 = int(std::lround(float(r[0]) * k)), y0 = int(std::lround(float(r[1]) * k));
    const int x1 = std::min(pw, int(std::lround(float(r[0] + r[2]) * k))), y1 = std::min(ph, int(std::lround(float(r[1] + r[3]) * k)));
    const float cx = 0.5f * float(x0 + x1), cy = 0.5f * float(y0 + y1);
    const float bs = fits[ri].s, bx = fits[ri].dx, by = fits[ri].dy;
    auto from = [&](float s, float dx, float dy, int x, int y, float &sx, float &sy) {
      sx = cx + (float(x) + 0.5f - cx) * s + dx - 0.5f; sy = cy + (float(y) + 0.5f - cy) * s + dy - 0.5f;
    };
    moved++;
    most = std::max(most, int(std::ceil(std::max(std::fabs(bx), std::fabs(by)) + std::fabs(bs - 1.f) * 0.5f * float(std::max(x1 - x0, y1 - y0)))));
    for (int y = std::max(0, y0 - margin); y < std::min(ph, y1 + margin); y++)
      for (int x = std::max(0, x0 - margin); x < std::min(pw, x1 + margin); x++)
      {
        uint8_t *o = &px[(size_t(y) * size_t(pw) + size_t(x)) * 4];
        float fx, fy;
        const size_t at = size_t(std::min(ah - 1, int((float(y) + 0.5f) / k))) * size_t(aw) + size_t(std::min(aw - 1, int((float(x) + 0.5f) / k)));
        const int32_t id = nearest[at];
        const bool shaped = id >= 0 && shapes[size_t(id)].ri == ri && shapes[size_t(id)].fit.ok;
        if (shaped) from(shapes[size_t(id)].fit.s, shapes[size_t(id)].fit.dx, shapes[size_t(id)].fit.dy, x, y, fx, fy);
        else from(bs, bx, by, x, y, fx, fy);
        if (id >= 0 && !(ref[at] >> 24) && fx >= 0.f && fy >= 0.f && fx < float(pw) && fy < float(ph))
          if (const int32_t c = came[size_t(fy) * size_t(pw) + size_t(fx)]; c >= 0 && c != id)
          { o[0] = o[1] = o[2] = 0; o[3] = own_alpha ? 0 : 255; continue; }
        if (fx < 0.f || fy < 0.f || fx > float(pw - 1) || fy > float(ph - 1)) { o[0] = o[1] = o[2] = 0; o[3] = own_alpha ? 0 : 255; continue; }
        /* bilinear, weighted by alpha */
        const int ix = std::min(pw - 2, int(fx)), iy = std::min(ph - 2, int(fy));
        const float ax = fx - float(ix), ay = fy - float(iy);
        float sum[4] = {0, 0, 0, 0};
        for (int d = 0; d < 4; d++)
        {
          const uint8_t *q = &src[(size_t(iy + (d >> 1)) * size_t(pw) + size_t(ix + (d & 1))) * 4];
          const float w = ((d & 1) ? ax : 1.f - ax) * ((d >> 1) ? ay : 1.f - ay) * (own_alpha ? float(q[3]) : 255.f);
          for (int c = 0; c < 3; c++) sum[c] += float(q[c]) * w;
          sum[3] += w;
        }
        for (int c = 0; c < 3; c++) o[c] = uint8_t(std::clamp(sum[3] > 0.f ? sum[c] / sum[3] : 0.f, 0.f, 255.f) + 0.5f);
        o[3] = own_alpha ? uint8_t(std::clamp(sum[3], 0.f, 255.f) + 0.5f) : 255;
      }
  }
  return moved;
}

/* all align_pieces looks at: the picture, the dump's tiles and textures and the pieces' places */
uint64_t fit_key(const std::vector<uint8_t> &px, int pw, int ph, int aw, int ah, bool own_alpha, const std::vector<Entry> &entries,
                 const std::vector<std::array<int, 4>> &rects)
{
  const int32_t head[6] = {int32_t(FIT_VERSION), pw, ph, aw, ah, own_alpha ? 1 : 0};
  uint64_t h = fnv(head, sizeof head);
  h = fnv(px.data(), px.size(), h);
  for (const auto &r : rects) h = fnv(r.data(), sizeof(int) * 4, h);
  for (const Entry &e : entries)
  {
    const int32_t at[5] = {e.x, e.y, e.w, e.h, e.clear};
    h = fnv(at, sizeof at, h);
    h = fnv(e.colors, sizeof e.colors, h);
    h = fnv(e.values.data(), e.values.size(), h);
  }
  return h;
}

/* hud_NN.fit: "key" and the hash, then a line for each piece and shape that was found moved:
 * "piece" or "shape", its number, and its size and move as the bits of the floats (exact) */
bool read_fits(const std::string &path, uint64_t key, Fits &out)
{
  FILE *f = fopen(path.c_str(), "r");
  if (!f) return false;
  out = Fits();
  char line[256];
  bool good = false;
  size_t np = 0, ns = 0;
  while (fgets(line, sizeof line, f))
  {
    char what[16] = {};
    unsigned long long k = 0;
    unsigned long i = 0, bits[3] = {};
    if (line[0] == '#') continue;
    if (sscanf(line, "key %llx", &k) == 1) { good = k == key; out.key = k; }
    else if (sscanf(line, "count %lu %lu", &bits[0], &bits[1]) == 2) { np = bits[0]; ns = bits[1]; out.pieces.assign(np, Fit()); out.shapes.assign(ns, Fit()); }
    else if (sscanf(line, "%15s %lu %lx %lx %lx", what, &i, &bits[0], &bits[1], &bits[2]) == 5)
    {
      std::vector<Fit> &list = strcmp(what, "piece") == 0 ? out.pieces : out.shapes;
      if (i >= list.size()) { good = false; break; }
      Fit &fit = list[i];
      uint32_t b[3] = {uint32_t(bits[0]), uint32_t(bits[1]), uint32_t(bits[2])};
      memcpy(&fit.s, &b[0], 4); memcpy(&fit.dx, &b[1], 4); memcpy(&fit.dy, &b[2], 4);
      fit.ok = true;
    }
  }
  fclose(f);
  return good && out.pieces.size() == np;
}

void write_fits(const std::string &path, const std::string &png, const Fits &fits)
{
  FILE *f = fopen(path.c_str(), "w");
  if (!f) return;                                       /* a folder the game cannot write: searched again next time */
  fprintf(f, "# where the pieces of %s were found (the game makes this file again when the picture or its .txt changes)\n",
          std::filesystem::path(png).filename().string().c_str());
  fprintf(f, "key %016llx\ncount %zu %zu\n", static_cast<unsigned long long>(fits.key), fits.pieces.size(), fits.shapes.size());
  auto put = [&](const char *what, const std::vector<Fit> &list) {
    for (size_t i = 0; i < list.size(); i++)
    {
      if (!list[i].ok) continue;
      uint32_t b[3];
      memcpy(&b[0], &list[i].s, 4); memcpy(&b[1], &list[i].dx, 4); memcpy(&b[2], &list[i].dy, 4);
      fprintf(f, "%s %zu %08x %08x %08x\n", what, i, b[0], b[1], b[2]);
    }
  };
  put("piece", fits.pieces);
  put("shape", fits.shapes);
  fclose(f);
}

}  // namespace

bool Pack::load(const std::string &dir, const std::vector<uint8_t> &rom_data)
{
  *this = Pack();
  const Rom rom(&rom_data);
  /* each sheet: its layout, then its picture; one that cannot be used is left out */
  struct Sheet { std::string png; int aw = 0, ah = 0, ox = 0, oy = 0, pw = 0, ph = 0; bool own_alpha = false; std::vector<uint8_t> px; size_t first = 0, count = 0; };
  std::vector<Sheet> sheets;
  std::vector<Entry> entries;
  int pieces = 0;
  const std::vector<std::string> names = sheet_names(dir);
  for (const std::string &name : names)
  {
    FILE *f = fopen((dir + "/" + name + ".txt").c_str(), "r");
    if (!f) continue;
    Sheet sh;
    std::vector<Entry> mine;
    struct TileLine { uint16_t pattern[16]; bool listed; };
    std::vector<TileLine> tile_lines;
    std::vector<std::pair<uint32_t, uint64_t>> texture_lines;
    std::vector<std::array<int, 4>> rects;               /* the pieces: x, y, w, h */
    std::vector<Piece> local;                            /* the pieces of tiles, entries counted in this sheet */
    int piece_x = 0, piece_y = 0;
    std::vector<std::string> words;
    std::string line;
    bool bad = false;
    while (!bad && read_line(f, line, words))
    {
      if (words.size() == 6 && words[0] == "#" && words[1] == "piece")
      {
        rects.push_back({atoi(words[2].c_str()), atoi(words[3].c_str()), atoi(words[4].c_str()), atoi(words[5].c_str())});
        Piece lp;
        piece_x = rects.back()[0]; piece_y = rects.back()[1];
        lp.w = std::clamp(rects.back()[2] / 8, 0, 64); lp.h = std::clamp(rects.back()[3] / 8, 0, 64);
        lp.hash.assign(size_t(lp.w * lp.h), 0); lp.entry.assign(size_t(lp.w * lp.h), 0);
        local.push_back(std::move(lp));
      }
      if (words.empty() || words[0][0] == '#') continue;
      if (words[0] == "atlas" && words.size() == 3) { sh.aw = atoi(words[1].c_str()); sh.ah = atoi(words[2].c_str()); continue; }
      Entry e;
      if ((words[0] == "tile" || words[0] == "copy") && words.size() == 5)
      {
        TileLine t;
        e.x = atoi(words[1].c_str()); e.y = atoi(words[2].c_str());
        bad = !read_tile(rom, words[3], t.pattern) || !read_colors(words[4], e.colors);
        if (bad) break;
        e.values.resize(64);
        for (int y = 0; y < 8; y++)
          for (int x = 0; x < 8; x++) e.values[size_t(y * 8 + x)] = uint8_t(pixel_of(t.pattern, x, y));
        t.listed = words[0] == "tile";
        tile_lines.push_back(t);
        e.piece = int(rects.size()) - 1;
        if (!local.empty())
        {
          Piece &lp = local.back();
          const int cx = (e.x - piece_x) / 8, cy = (e.y - piece_y) / 8;
          if (cx >= 0 && cy >= 0 && cx < lp.w && cy < lp.h && !lp.entry[size_t(cy * lp.w + cx)])
          {
            lp.hash[size_t(cy * lp.w + cx)] = fnv(t.pattern, sizeof t.pattern);
            lp.entry[size_t(cy * lp.w + cx)] = uint32_t(mine.size() + 1);
            lp.on++;
          }
        }
      }
      else if (words[0] == "texture" && words.size() == 10)
      {
        e.x = atoi(words[1].c_str()); e.y = atoi(words[2].c_str()); e.w = atoi(words[3].c_str()); e.h = atoi(words[4].c_str());
        const uint16_t th0 = uint16_t(strtoul(words[5].c_str(), nullptr, 16)), th2 = uint16_t(strtoul(words[6].c_str(), nullptr, 16));
        e.clear = words[7] == "1" ? 15 : -1;
        bad = e.w != texture_w(th0) || e.h != texture_h(th0) || !read_colors(words[8], e.colors) || !read_texture(rom, words[9], th0, th2, e.values);
        if (bad) break;
        texture_lines.push_back({texture_place(th0, th2), fnv(e.values.data(), e.values.size())});
        rects.push_back({e.x, e.y, e.w, e.h});
        tile_lines.push_back({{}, false});               /* keeps tile_lines one per entry */
        e.count = -1;                                    /* a texture: see below */
      }
      else { bad = true; break; }
      bad = e.x < 0 || e.y < 0 || e.x + e.w > sh.aw || e.y + e.h > sh.ah;
      mine.push_back(std::move(e));
    }
    fclose(f);
    const std::string txt = dir + "/" + name + ".txt";
    if (bad || sh.aw <= 0 || sh.ah <= 0 || mine.empty())
    {
      /* a tile or a texture named by hash that this data.bin does not have */
      const bool from_rom = words.size() >= 5 && ((words[0] != "texture" && words[3].size() == 16) || words.back()[0] == '@');
      printf("hud: %s: %s%s\n", txt.c_str(), !bad ? "nothing in it" : from_rom ? "not in data.bin (another version of the game?): " : "cannot read this line: ",
             bad ? line.substr(0, 60).c_str() : "");
      continue;
    }
    if (entries.size() + mine.size() > MAX_ENTRIES) { printf("hud: %s: too many tiles, left out\n", txt.c_str()); continue; }
    sh.png = dir + "/" + name + ".png";
    if (std::error_code ec; !std::filesystem::exists(sh.png, ec)) { printf("hud: %s: no %s.png, left out\n", txt.c_str(), name.c_str()); continue; }
    int channels = 0;
    stbi_uc *px = stbi_load(sh.png.c_str(), &sh.pw, &sh.ph, &channels, 4);
    const float k = px ? float(sh.pw) / float(sh.aw) : 0.f;
    if (!px || sh.pw < sh.aw || std::fabs(float(sh.ph) / float(sh.ah) - k) > k * 0.01f)
    {
      if (!px) printf("hud: cannot read %s\n", sh.png.c_str());
      else printf("hud: %s is %dx%d: it must keep the proportions of %dx%d (or a multiple of it)\n", sh.png.c_str(), sh.pw, sh.ph, sh.aw, sh.ah);
      if (px) stbi_image_free(px);
      continue;
    }
    sh.px.assign(px, px + size_t(sh.pw) * size_t(sh.ph) * 4);
    stbi_image_free(px);
    if (channels == 2 || channels == 4)
      for (size_t i = 0; i < size_t(sh.pw) * size_t(sh.ph) && !sh.own_alpha; i++) sh.own_alpha = sh.px[i * 4 + 3] != 255;
    if (!sh.own_alpha) printf("hud: %s has no transparency: the game's is used\n", sh.png.c_str());
    {
      /* where the pieces are: from the .fit beside the sheet when it was made for this very picture
       * and layout, else looked for (and the .fit written for the next time) */
      const std::string fit_path = dir + "/" + name + ".fit";
      Fits known, found;
      const uint64_t key = fit_key(sh.px, sh.pw, sh.ph, sh.aw, sh.ah, sh.own_alpha, mine, rects);
      const bool have = read_fits(fit_path, key, known);
      int most = 0, moved = have ? align_pieces(sh.px, sh.pw, sh.ph, sh.aw, sh.ah, sh.own_alpha, mine, rects, &known, found, most) : -1;
      if (moved < 0)
      {
        moved = align_pieces(sh.px, sh.pw, sh.ph, sh.aw, sh.ah, sh.own_alpha, mine, rects, nullptr, found, most);
        found.key = key;
        write_fits(fit_path, sh.png, found);
      }
      if (moved)
        printf("hud: %s: %d pieces put back in their places (moved by up to %d pixels)\n", sh.png.c_str(), moved, most);
      if (!have) printf("hud: %s: looked for where its pieces are (%s.fit keeps it for the next time)\n", sh.png.c_str(), name.c_str());
    }
    /* the sheet is good: its tiles and textures join the pack */
    sh.first = entries.size(); sh.count = mine.size();
    size_t t = 0;
    for (size_t i = 0; i < mine.size(); i++)
    {
      const uint32_t entry = uint32_t(entries.size() + 1);
      Entry &e = mine[i];
      if (e.count < 0) { e.count = 0; textures_[texture_lines[t].first].push_back({texture_lines[t].second, entry}); t++; }
      else
      {
        Tile &tile = tiles_[fnv(tile_lines[i].pattern, sizeof tile_lines[i].pattern)];
        memcpy(tile.pattern, tile_lines[i].pattern, sizeof tile.pattern);
        tile.places.push_back({entry, tile_lines[i].listed});
      }
      bool have[16] = {};
      for (uint8_t v : e.values) have[v] = true;
      for (int v = 0; v < 16; v++) if (have[v] && v != e.clear) e.candidates[e.count++] = uint8_t(v);
      e.own_alpha = sh.own_alpha;
      if (e.piece >= 0) e.piece += pieces;
      entries.push_back(std::move(e));
    }
    for (Piece &lp : local)
    {
      if (lp.on == 0) continue;
      for (uint32_t &en : lp.entry) if (en) en += uint32_t(sh.first);
      size_t first = 0;
      while (!lp.entry[first]) first++;
      anchors_[lp.hash[first]].push_back({uint32_t(pieces_.size()), uint32_t(first)});
      pieces_.push_back(std::move(lp));
    }
    sheets.push_back(std::move(sh));
    pieces += int(rects.size());
  }
  if (sheets.empty()) { *this = Pack(); return false; }

  /* the sheets put together in rows, as dumped, and at the scale of the biggest */
  int aw = 0, ah = 0, row_h = 0, x = 0;
  float k = 0.f;
  for (const Sheet &sh : sheets) aw = std::max(aw, sh.aw);
  aw = std::max(aw, std::min(ROW, aw * int(std::ceil(std::sqrt(double(sheets.size()))))));     /* about square */
  for (Sheet &sh : sheets)
  {
    if (x + sh.aw > aw) { x = 0; ah += row_h; row_h = 0; }
    sh.ox = x; sh.oy = ah;
    x += sh.aw; row_h = std::max(row_h, sh.ah);
    k = std::max(k, float(sh.pw) / float(sh.aw));
  }
  ah += row_h;
  aw = (aw + ALIGN - 1) / ALIGN * ALIGN; ah = (ah + ALIGN - 1) / ALIGN * ALIGN;
  const int pw = int(std::lround(float(aw) * k)), ph = int(std::lround(float(ah) * k));
  k = float(pw) / float(aw);
  for (const Sheet &sh : sheets)
    for (size_t i = sh.first; i < sh.first + sh.count; i++) { entries[i].x += sh.ox; entries[i].y += sh.oy; }

  /* the sheets as they were dumped (their alpha stands in for a picture saved without
   * transparency) and which entry owns each of their pixels */
  std::vector<int32_t> owner(size_t(aw) * size_t(ah), -1);
  std::vector<float> ref_alpha(size_t(aw) * size_t(ah), 0.f);
  std::vector<uint8_t> game_alpha(size_t(aw) * size_t(ah), 0);
  table_.assign(entries.size() + 1, 0);
  for (size_t i = 0; i < entries.size(); i++)
  {
    const Entry &e = entries[i];
    table_[i + 1] = uint32_t(e.x) | uint32_t(e.y) << 16;
    for (int y = 0; y < e.h; y++)
      for (int x2 = 0; x2 < e.w; x2++)
      {
        const size_t at = size_t(e.y + y) * size_t(aw) + size_t(e.x + x2);
        owner[at] = int32_t(i);
        ref_alpha[at] = e.values[size_t(y * e.w + x2)] == e.clear ? 0.f : 1.f;
      }
  }
  /* the pens a tile's painted pixels may take: its own and those of the tiles around it in the
   * same piece, in the same colours. With its own alone, a picture painted over tiles that use
   * different pens of one ramp (a heart's right column has only the two darkest reds) took a
   * different pen in each, and the game's colours of the moment (the hearts darker in a stage
   * than in the attract's tutorial, where they were dumped) showed them as stripes */
  {
    std::vector<std::array<uint8_t, 16>> own(entries.size());
    std::vector<int> own_count(entries.size());
    for (size_t i = 0; i < entries.size(); i++) { std::copy_n(entries[i].candidates, 16, own[i].begin()); own_count[i] = entries[i].count; }
    for (size_t i = 0; i < entries.size(); i++)
    {
      Entry &e = entries[i];
      if (e.count == 0 || e.piece < 0 || e.w != 8 || e.h != 8) continue;
      bool have[16] = {};
      for (int dy = -8; dy <= 8; dy += 8)
        for (int dx = -8; dx <= 8; dx += 8)
        {
          const int nx = e.x + dx, ny = e.y + dy;
          if (nx < 0 || ny < 0 || nx >= aw || ny >= ah) continue;
          const int32_t o = owner[size_t(ny) * size_t(aw) + size_t(nx)];
          if (o < 0) continue;
          const Entry &n = entries[size_t(o)];
          if (n.piece != e.piece || n.clear != e.clear || memcmp(n.colors, e.colors, sizeof e.colors) != 0) continue;
          for (int c = 0; c < own_count[size_t(o)]; c++) have[own[size_t(o)][size_t(c)]] = true;
        }
      e.count = 0;
      for (int v = 0; v < 16; v++) if (have[v]) e.candidates[e.count++] = uint8_t(v);
    }
  }
  /* level 0: each sheet's picture at its place, resized to the common scale when it is smaller */
  std::vector<float> level(size_t(pw) * size_t(ph) * 4, 0.f);
  for (const Sheet &sh : sheets)
  {
    if (!sh.own_alpha)
      for (int y = sh.oy; y < sh.oy + sh.ah; y++) std::fill_n(game_alpha.begin() + std::ptrdiff_t(size_t(y) * size_t(aw) + size_t(sh.ox)), sh.aw, uint8_t(1));
    const int x0 = int(std::lround(float(sh.ox) * k)), y0 = int(std::lround(float(sh.oy) * k));
    const int tw = std::min(pw - x0, int(std::lround(float(sh.aw) * k))), th = std::min(ph - y0, int(std::lround(float(sh.ah) * k)));
    const float sx = float(sh.pw) / float(tw), sy = float(sh.ph) / float(th);
    for (int y = 0; y < th; y++)
      for (int x2 = 0; x2 < tw; x2++)
      {
        float c[4] = {0, 0, 0, 0};
        if (sh.pw == tw && sh.ph == th)
        {
          const uint8_t *p = &sh.px[(size_t(y) * size_t(sh.pw) + size_t(x2)) * 4];
          for (int ch = 0; ch < 4; ch++) c[ch] = float(p[ch]);
        }
        else
        {
          /* bilinear, weighted by alpha */
          const float fx = (float(x2) + 0.5f) * sx - 0.5f, fy = (float(y) + 0.5f) * sy - 0.5f;
          const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
          const float ax = fx - float(ix), ay = fy - float(iy);
          float sum[4] = {0, 0, 0, 0};
          for (int d = 0; d < 4; d++)
          {
            const int qx = std::clamp(ix + (d & 1), 0, sh.pw - 1), qy = std::clamp(iy + (d >> 1), 0, sh.ph - 1);
            const float wgt = ((d & 1) ? ax : 1.f - ax) * ((d >> 1) ? ay : 1.f - ay);
            const uint8_t *p = &sh.px[(size_t(qy) * size_t(sh.pw) + size_t(qx)) * 4];
            const float a = float(p[3]) * wgt;
            for (int ch = 0; ch < 3; ch++) sum[ch] += float(p[ch]) * a;
            sum[3] += a;
          }
          for (int ch = 0; ch < 3; ch++) c[ch] = sum[3] > 0.f ? sum[ch] / sum[3] : 0.f;
          c[3] = sum[3];
        }
        float *o = &level[(size_t(y0 + y) * size_t(pw) + size_t(x0 + x2)) * 4];
        for (int ch = 0; ch < 3; ch++) o[ch] = c[ch];
        o[3] = sh.own_alpha ? c[3] / 255.f : 1.f;
      }
  }
  /* nothing is drawn far from what the dump has (more than three pixels of it away; the window
   * draws up to two past a tile's edge, shaders/join.frag): a picture made
   * again by an AI may add things in the empty space, which a tile's or a texture's transparent
   * texels would show */
  {
    std::vector<uint8_t> near(size_t(aw) * size_t(ah), 0);
    for (int y = 0; y < ah; y++)
      for (int x2 = 0; x2 < aw; x2++)
      {
        if (ref_alpha[size_t(y) * size_t(aw) + size_t(x2)] == 0.f) continue;
        for (int dy = -3; dy <= 3; dy++)
          for (int dx = -3; dx <= 3; dx++)
            if (x2 + dx >= 0 && y + dy >= 0 && x2 + dx < aw && y + dy < ah) near[size_t(y + dy) * size_t(aw) + size_t(x2 + dx)] = 1;
      }
    for (int y = 0; y < ph; y++)
      for (int x2 = 0; x2 < pw; x2++)
      {
        const int gx = std::min(aw - 1, int((float(x2) + 0.5f) / k)), gy = std::min(ah - 1, int((float(y) + 0.5f) / k));
        if (!near[size_t(gy) * size_t(aw) + size_t(gx)]) level[(size_t(y) * size_t(pw) + size_t(x2)) * 4 + 3] = 0.f;
      }
  }
  /* and, of what is painted around the dump's pictures, only what touches them: a mark an AI left
   * apart in the empty space (a thin line beside the first heart) showed past a tile's edge,
   * where the window carries the picture on (shaders/join.frag) */
  {
    std::vector<uint8_t> keep(size_t(pw) * size_t(ph), 0);
    std::vector<uint32_t> queue;
    auto painted_at = [&](size_t at) { return level[at * 4 + 3] > 0.f; };
    for (int y = 0; y < ph; y++)
      for (int x2 = 0; x2 < pw; x2++)
      {
        const size_t at = size_t(y) * size_t(pw) + size_t(x2);
        const int gx = std::min(aw - 1, int((float(x2) + 0.5f) / k)), gy = std::min(ah - 1, int((float(y) + 0.5f) / k));
        if (painted_at(at) && ref_alpha[size_t(gy) * size_t(aw) + size_t(gx)] > 0.f) { keep[at] = 1; queue.push_back(uint32_t(at)); }
      }
    for (size_t q = 0; q < queue.size(); q++)
    {
      const int qx = int(queue[q] % uint32_t(pw)), qy = int(queue[q] / uint32_t(pw));
      for (int ny = std::max(0, qy - 1); ny <= std::min(ph - 1, qy + 1); ny++)
        for (int nx = std::max(0, qx - 1); nx <= std::min(pw - 1, qx + 1); nx++)
        {
          const size_t at = size_t(ny) * size_t(pw) + size_t(nx);
          if (!keep[at] && painted_at(at)) { keep[at] = 1; queue.push_back(uint32_t(at)); }
        }
    }
    size_t dropped_px = 0;
    for (size_t at = 0; at < keep.size(); at++)
      if (!keep[at] && painted_at(at)) { level[at * 4 + 3] = 0.f; dropped_px++; }
    if (dropped_px) printf("hud: %s: %zu pixels painted apart from the pictures left out\n", dir.c_str(), dropped_px);
  }
  /* a tile in several places: the one painted the most, that is, the most different from what
   * was dumped there (a tile line when they are about the same) */
  auto changed = [&](const Entry &e) {
    double sum = 0;
    const int x0 = int(std::lround(float(e.x) * k)), y0 = int(std::lround(float(e.y) * k));
    const int x1 = int(std::lround(float(e.x + e.w) * k)), y1 = int(std::lround(float(e.y + e.h) * k));
    for (int y = y0; y < y1 && y < ph; y++)
      for (int x2 = x0; x2 < x1 && x2 < pw; x2++)
      {
        const float *c = &level[(size_t(y) * size_t(pw) + size_t(x2)) * 4];
        const int ox = std::min(e.w - 1, int((float(x2 - x0) + 0.5f) / k)), oy = std::min(e.h - 1, int((float(y - y0) + 0.5f) / k));
        const int v = e.values[size_t(oy * e.w + ox)];
        const float a = e.own_alpha ? c[3] : 1.f;
        if (v == e.clear) { sum += e.own_alpha ? 255.0 * a : 0.0; continue; }
        const uint32_t r = e.colors[v];
        sum += a * (std::fabs(c[0] - float((r >> 16) & 255)) + std::fabs(c[1] - float((r >> 8) & 255)) + std::fabs(c[2] - float(r & 255))) / 3.0 +
               (1.0 - a) * 255.0;
      }
    return sum / double(std::max(1, (x1 - x0) * (y1 - y0)));
  };
  /* a copy whose painted shape is not the tile's (its alpha, or how light its pixels are, brought
   * down to the dump's pixels, far from the tile's own): a picture redrawn with the letters
   * moved, say. It is not used, and
   * a tile without any good copy keeps the board's pixels, as in a sheet that is not there. In a
   * big picture (a logo), painting a pixel of the dump past its outline counts half: an AI draws
   * it bolder all around, and it is still the same picture (in a word or a badge a pixel is a
   * letter's worth) */
  auto dump_at = [&](int ax, int ay) { return ax >= 0 && ay >= 0 && ax < aw && ay < ah && ref_alpha[size_t(ay) * size_t(aw) + size_t(ax)] > 0.f; };
  auto broken = [&](const Entry &e, bool big) -> int {
    double off = 0, sh = 0, so = 0, shh = 0, soo = 0, sho = 0, n = 0, paint[3] = {0, 0, 0}, dump[3] = {0, 0, 0};
    for (int y = 0; y < e.h; y++)
      for (int x2 = 0; x2 < e.w; x2++)
      {
        const int bx0 = int(std::lround(float(e.x + x2) * k)), by0 = int(std::lround(float(e.y + y) * k));
        const int bx1 = std::max(bx0 + 1, int(std::lround(float(e.x + x2 + 1) * k))), by1 = std::max(by0 + 1, int(std::lround(float(e.y + y + 1) * k)));
        float a = 0, l = 0, rgb[3] = {0, 0, 0};
        int cnt = 0;
        for (int yy = by0; yy < by1 && yy < ph; yy++)
          for (int xx = bx0; xx < bx1 && xx < pw; xx++, cnt++)
          {
            const float *c = &level[(size_t(yy) * size_t(pw) + size_t(xx)) * 4];
            a += c[3]; l += (c[0] * 0.3f + c[1] * 0.59f + c[2] * 0.11f) * c[3];
            for (int i = 0; i < 3; i++) rgb[i] += c[i] * c[3];
          }
        a /= float(std::max(1, cnt)); l /= float(std::max(1, cnt));
        const int v = e.values[size_t(y * e.w + x2)];
        if (v != e.clear) off += 1.f - a;
        else
        {
          bool ring = false;
          for (int ny = e.y + y - 1; ny <= e.y + y + 1 && big && !ring; ny++)
            for (int nx = e.x + x2 - 1; nx <= e.x + x2 + 1 && !ring; nx++) ring = dump_at(nx, ny);
          off += ring ? 0.5f * a : a;
        }
        if (v == e.clear) continue;
        /* how light each pixel is, against the dump's (its shape inside, for a picture saved
         * without transparency too) */
        const uint32_t r = e.colors[v];
        const double o = ((r >> 16) & 255) * 0.3 + ((r >> 8) & 255) * 0.59 + (r & 255) * 0.11;
        for (int i = 0; i < 3; i++) { paint[i] += rgb[i] / float(std::max(1, cnt)); dump[i] += double((r >> (16 - 8 * i)) & 255) * a; }
        sh += l; so += o; shh += double(l) * l; soo += o * o; sho += double(l) * o; n++;
      }
    if (e.own_alpha && off / double(e.w * e.h) > 0.12) return 2;     /* its outline */
    if (n < 8) return 0;
    /* its colours: another picture painted over it (a letter of the next word, white where the
     * dump's was orange) */
    for (int i = 0; i < 3; i++)
      if (std::fabs(paint[i] - dump[i]) / n > 100.0) return 2;
    const double vh = shh - sh * sh / n, vo = soo - so * so / n;
    if (vo < n * 100.0 || vh <= 0) return 0;                /* a tile of about one colour: nothing to compare */
    return (sho - sh * so / n) / std::sqrt(vh * vo) < 0.5 ? 1 : 0;
  };
  /* a piece with many tiles of the wrong outline was redrawn (text set again in another font,
   * letters moved): none of it is used */
  std::vector<uint8_t> bad(entries.size(), 0);
  std::vector<int> piece_tiles(size_t(pieces), 0), piece_bad(size_t(pieces), 0);
  for (const Entry &e : entries)
    if (e.piece >= 0) piece_tiles[size_t(e.piece)]++;
  for (size_t i = 0; i < entries.size(); i++)
  {
    if (entries[i].piece < 0) continue;
    const int b = broken(entries[i], piece_tiles[size_t(entries[i].piece)] > 64);
    bad[i] = b != 0;
    piece_bad[size_t(entries[i].piece)] += b == 2;
  }
  /* more than a fifth of its tiles bad (a quarter in a big picture, whose edge tiles hold little of it) */
  auto rejected = [&](int pc) { return pc >= 0 && piece_bad[size_t(pc)] * (piece_tiles[size_t(pc)] > 64 ? 4 : 5) > piece_tiles[size_t(pc)]; };
  for (size_t i = 0; i < entries.size(); i++)
    if (rejected(entries[i].piece)) bad[i] = 1;
  /* and it is not drawn as a whole either */
  for (auto &kv : anchors_)
    kv.second.erase(std::remove_if(kv.second.begin(), kv.second.end(), [&](const std::pair<uint32_t, uint32_t> &a) {
                      const int pc = entries[pieces_[a.first].entry[a.second] - 1].piece;
                      return rejected(pc);
                    }),
                    kv.second.end());
  for (auto it = anchors_.begin(); it != anchors_.end();) it = it->second.empty() ? anchors_.erase(it) : std::next(it);
  /* of the good copies: the tile line when it was painted (so the tiles of one picture come from
   * the same place), else the one painted the most */
  size_t dropped = 0;
  for (auto &kv : tiles_)
  {
    Tile &t = kv.second;
    std::vector<double> d;
    for (const Place &p : t.places) d.push_back(bad[p.entry - 1] ? -1.0 : changed(entries[p.entry - 1]));
    const double most = *std::max_element(d.begin(), d.end());
    t.entry = 0;
    for (size_t i = 0; i < d.size() && !t.entry; i++)
      if (t.places[i].listed && d[i] > 8.0) t.entry = t.places[i].entry;
    if (!t.entry && most >= 0)
      for (size_t i = 0; i < d.size(); i++)
        if (d[i] > most - 1.0 && (t.entry == 0 || t.places[i].listed)) t.entry = t.places[i].entry;
    dropped += t.entry == 0;
    t.places.clear(); t.places.shrink_to_fit();
  }
  if (dropped) printf("hud: %s: %zu tiles left as the board draws them (their painted shape does not match)\n", dir.c_str(), dropped);

  w_ = pw; h_ = ph; scale_ = k;
  /* the pixels painted just past a piece's tiles (up to three of the dump's, which the window
   * draws, shaders/join.frag): in the colours of the nearest tile */
  std::vector<int32_t> painted(owner);
  for (int pass = 0; pass < 3; pass++)
  {
    const std::vector<int32_t> was(painted);
    for (int y = 0; y < ah; y++)
      for (int x2 = 0; x2 < aw; x2++)
      {
        int32_t &o = painted[size_t(y) * size_t(aw) + size_t(x2)];
        for (int n = 0; n < 8 && o < 0; n++)
        {
          static const int dx[8] = {1, -1, 0, 0, 1, -1, 1, -1}, dy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
          const int nx = x2 + dx[n], ny = y + dy[n];
          if (nx >= 0 && ny >= 0 && nx < aw && ny < ah) o = was[size_t(ny) * size_t(aw) + size_t(nx)];
        }
      }
  }
  for (int l = 0;; l++)
  {
    const int lw = pw >> l, lh = ph >> l;
    const float kl = float(lw) / float(aw);
    for (int y = 0; y < lh; y++)
      for (int x2 = 0; x2 < lw; x2++)
      {
        /* in a sheet without transparency, the dumped one's alpha, smooth, with edges about two
         * of these pixels wide */
        const float sx = (float(x2) + 0.5f) / kl - 0.5f, sy = (float(y) + 0.5f) / kl - 0.5f;
        const int gx = std::min(aw - 1, int((float(x2) + 0.5f) / kl)), gy = std::min(ah - 1, int((float(y) + 0.5f) / kl));
        if (!game_alpha[size_t(gy) * size_t(aw) + size_t(gx)]) continue;
        const int ix = int(std::floor(sx)), iy = int(std::floor(sy));
        const float fx = sx - float(ix), fy = sy - float(iy);
        auto at = [&](int ax, int ay) { return ax < 0 || ay < 0 || ax >= aw || ay >= ah ? 0.f : ref_alpha[size_t(ay) * size_t(aw) + size_t(ax)]; };
        const float a = (at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) + (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy;
        level[(size_t(y) * size_t(lw) + size_t(x2)) * 4 + 3] = std::clamp((a - 0.5f) * std::max(1.f, kl * 0.5f) + 0.5f, 0.f, 1.f);
      }
    pens_.emplace_back(); rest_.emplace_back();
    decompose(level, lw, lh, kl, aw, ah, painted, ref_alpha, entries, pens_.back(), rest_.back());
    const int nw = lw >> 1, nh = lh >> 1;
    if (nw < aw || nh < ah || l >= 6) break;
    /* the next level: each pixel the average of four, weighted by their alpha */
    std::vector<float> next(size_t(nw) * size_t(nh) * 4, 0.f);
    for (int y = 0; y < nh; y++)
      for (int x2 = 0; x2 < nw; x2++)
      {
        float s4[4] = {0, 0, 0, 0};
        for (int d = 0; d < 4; d++)
        {
          const float *p = &level[(size_t(2 * y + (d >> 1)) * size_t(lw) + size_t(2 * x2 + (d & 1))) * 4];
          for (int c = 0; c < 3; c++) s4[c] += p[c] * p[3];
          s4[3] += p[3];
        }
        float *o = &next[(size_t(y) * size_t(nw) + size_t(x2)) * 4];
        for (int c = 0; c < 3; c++) o[c] = s4[3] > 0.f ? s4[c] / s4[3] : 0.f;
        o[3] = s4[3] * 0.25f;
      }
    level.swap(next);
  }
  entries_ = uint32_t(entries.size());
  size_t textures = 0;
  for (const auto &kv : textures_) textures += kv.second.size();
  printf("hud: %s: %zu of %zu sheets, %dx%d together (%.2gx), %zu tiles and %zu textures, %d levels\n", dir.c_str(), sheets.size(), names.size(), pw, ph,
         double(k), tiles_.size(), textures, levels());
  return true;
}

void Pack::tile_refs(const uint16_t *tile_ram, const uint16_t *char_ram, uint16_t tile_mask, std::vector<uint32_t> &out)
{
  out.assign(2 * MAP, 0);                               /* the front planes: maps 0 and 1 */
  if (empty()) return;
  const size_t n = size_t(tile_mask) + 1;
  if (stamp_.size() != n) { stamp_.assign(n, 0); tile_entry_.assign(n, 0); tile_hash_.assign(n, 0); tile_anchor_.assign(n, 0); tile_blank_.assign(n, 0); tile_unknown_.assign(n, 0); }
  if (++frame_ == 0) { std::fill(stamp_.begin(), stamp_.end(), 0); frame_ = 1; }
  bool any = false;
  for (int i = 0; i < 2 * MAP; i++)
  {
    const uint16_t tile = tile_ram[i] & tile_mask;
    if (stamp_[tile] != frame_)
    {
      stamp_[tile] = frame_;
      const uint16_t *p = char_ram + size_t(tile) * 16;
      const uint64_t h = fnv(p, 32);
      tile_hash_[tile] = h;
      const auto it = tiles_.find(h);
      tile_entry_[tile] = it != tiles_.end() && !memcmp(it->second.pattern, p, 32) ? it->second.entry : 0;
      tile_anchor_[tile] = anchors_.count(h) ? 1 : 0;
      tile_blank_[tile] = std::all_of(p, p + 16, [](uint16_t w) { return w == 0; });
      tile_unknown_[tile] = it == tiles_.end() && !tile_blank_[tile];
    }
    out[size_t(i)] = tile_entry_[tile];
    any = any || tile_anchor_[tile];
  }
  if (!any) { drop_beside_unknown(tile_ram, tile_mask, out); return; }
  /* the pieces on the maps: each found from its first tile, taken where most of its tiles are in
   * their places (or a third of them, the rest of its place blank); a cell in two takes the one
   * with more tiles there */
  score_.assign(2 * MAP, 0);
  place_.assign(2 * MAP, 0);
  for (int i = 0; i < 2 * MAP; i++)
  {
    const uint16_t tile = tile_ram[i] & tile_mask;
    if (!tile_anchor_[tile]) continue;
    const int map = i >> 12, cx = i & 63, cy = (i >> 6) & 63;
    for (const auto &[pi, first] : anchors_.find(tile_hash_[tile])->second)
    {
      const Piece &pc = pieces_[pi];
      const int ox = cx - int(first) % pc.w, oy = cy - int(first) / pc.w;
      int match = 0, blank = 0;
      for (size_t k = 0; k < pc.entry.size(); k++)
      {
        if (!pc.entry[k]) continue;
        const int mx = ox + int(k) % pc.w, my = oy + int(k) / pc.w;
        if (mx < 0 || my < 0 || mx > 63 || my > 63) continue;
        const uint16_t t = tile_ram[(map << 12) | (my << 6) | mx] & tile_mask;
        match += tile_hash_[t] == pc.hash[k];
        blank += tile_hash_[t] != pc.hash[k] && tile_blank_[t];
      }
      if (match * 4 < pc.on * 3 && (match * 3 < pc.on || (match + blank) * 4 < pc.on * 3)) continue;
      for (size_t k = 0; k < pc.entry.size(); k++)
      {
        if (!pc.entry[k]) continue;
        const int mx = ox + int(k) % pc.w, my = oy + int(k) / pc.w;
        if (mx < 0 || my < 0 || mx > 63 || my > 63) continue;
        const size_t at = size_t((map << 12) | (my << 6) | mx);
        if (tile_hash_[tile_ram[at] & tile_mask] != pc.hash[k] || score_[at] >= match) continue;
        out[at] = pc.entry[k] | WHOLE; score_[at] = match; place_[at] = pi << 12 | uint32_t(k);
      }
    }
  }
  /* a row of a piece shown in part, or more than once (one to four hearts, a sheet of three): each
   * cell takes the copy in the piece as far from the piece's end as the cell is from the row's
   * nearer end, so the ends show the ends painted (two hearts: the first one and the last one of
   * the sheet). A change is kept only where a whole copy changes (no seams inside a heart) */
  std::vector<int> want(2 * MAP, 0);             /* the change of the cell's copy, in tiles across */
  for (int i = 0; i < 2 * MAP; i++)
  {
    if (!(out[size_t(i)] & WHOLE)) continue;
    const uint32_t pi = place_[size_t(i)] >> 12, k = place_[size_t(i)] & 0xfff;
    const Piece &pc = pieces_[pi];
    const int kx = int(k) % pc.w, ky = int(k) / pc.w, cx = i & 63;
    auto same = [&](int x) { const size_t at = size_t((i & ~63) | x); return x >= 0 && x < 64 && (out[at] & WHOLE) && place_[at] >> 12 == pi; };
    int dl = 0, dr = 0;
    while (same(cx - dl - 1)) dl++;
    while (same(cx + dr + 1)) dr++;
    const uint64_t h = tile_hash_[tile_ram[i] & tile_mask];
    int best = kx, cost = dl <= dr ? std::abs(kx - dl) : std::abs(pc.w - 1 - kx - dr);
    for (int x = 0; x < pc.w; x++)
    {
      const size_t c = size_t(ky * pc.w + x);
      if (!pc.entry[c] || pc.hash[c] != h) continue;
      const int d = dl <= dr ? std::abs(x - dl) : std::abs(pc.w - 1 - x - dr);
      if (d < cost) { cost = d; best = x; }
    }
    want[size_t(i)] = best - kx;
  }
  for (int i = 0; i < 2 * MAP; i++)
  {
    if (!want[size_t(i)]) continue;
    if (i % 64 && want[size_t(i - 1)] == want[size_t(i)] && (out[size_t(i - 1)] & WHOLE)) continue;   /* not a run's first cell */
    int len = 0;
    while (i + len < 2 * MAP && (i + len) / 64 == i / 64 && want[size_t(i + len)] == want[size_t(i)] && (out[size_t(i + len)] & WHOLE) &&
           place_[size_t(i + len)] >> 12 == place_[size_t(i)] >> 12)
      len++;
    if (len < std::abs(want[size_t(i)])) continue;
    for (int j = i; j < i + len; j++)
    {
      const Piece &pc = pieces_[place_[size_t(j)] >> 12];
      out[size_t(j)] = pc.entry[(place_[size_t(j)] & 0xfff) + size_t(want[size_t(j)])] | WHOLE;
    }
  }
  drop_beside_unknown(tile_ram, tile_mask, out);
}

/* A tile's copy alone (not in a whole piece) touching, through other such copies, a tile no sheet
 * has keeps the board's pixels: the same letter painted in another word would show as a square
 * in a word never dumped (a text of the other language, a rank never reached), the rest of the
 * word the board's. Whole pieces keep theirs */
void Pack::drop_beside_unknown(const uint16_t *tile_ram, uint16_t tile_mask, std::vector<uint32_t> &out)
{
  queue_.clear();
  for (int i = 0; i < 2 * MAP; i++)
    if (tile_unknown_[tile_ram[i] & tile_mask]) queue_.push_back(uint32_t(i));
  for (size_t q = 0; q < queue_.size(); q++)
  {
    const int i = int(queue_[q]), base = i & ~(MAP - 1), cx = i & 63, cy = (i >> 6) & 63;
    for (int dy = -1; dy <= 1; dy++)
      for (int dx = -1; dx <= 1; dx++)
      {
        const int x = cx + dx, y = cy + dy;
        if ((!dx && !dy) || x < 0 || y < 0 || x > 63 || y > 63) continue;
        const size_t at = size_t(base | (y << 6) | x);
        if (!out[at] || (out[at] & WHOLE)) continue;
        out[at] = 0;
        queue_.push_back(uint32_t(at));
      }
  }
}

uint32_t Pack::texture(uint16_t th0, uint16_t th2) const
{
  if (!tex0_ || textures_.empty()) return 0;
  const uint32_t place = texture_place(th0, th2);
  const auto it = textures_.find(place);
  if (it == textures_.end()) return 0;
  if (const auto s = seen_.find(place); s != seen_.end()) return s->second;
  std::vector<uint8_t> texels;
  read_texels(tex0_, tex1_, th0, th2, texels);
  const uint64_t h = fnv(texels.data(), texels.size());
  uint32_t entry = 0;
  for (const Texture &t : it->second) if (t.hash == h) entry = t.entry;
  seen_[place] = entry;
  return entry;
}

}  // namespace hud_pack
