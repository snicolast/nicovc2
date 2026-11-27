#include "memory.h"
#include <cstring>
#include <string>
#include "../common/files.h"

static const uint32_t ROM_BASE = 0x00000000, ROM_END = 0x00200000;
static const uint32_t DATA_BASE = 0x02000000, DATA_END = 0x04000000;

struct Region
{
  uint32_t base, end;
  std::vector<uint8_t> *data;
  Ram which;
};

static std::vector<uint8_t> g_rom, g_workram, g_bufferram, g_cpuctrl, g_gpregs, g_tex0, g_tex1;
static std::vector<uint8_t> g_tile, g_char, g_palette, g_colorxlat, g_backup1, g_backup2, g_luma, g_data, g_tgp_tables;
static Model2Board g_board;
Model2Board &bus_board() { return g_board; }

/* in the order of Ram */
static Region REGIONS[] = {
  { 0x00500000, 0x00600000, &g_workram,   Ram::Work      },
  { 0x00900000, 0x00980000, &g_bufferram, Ram::Buffer    },   /* 128 KB mirrored over the range */
  { 0x00e00000, 0x00e00038, &g_cpuctrl,   Ram::CpuCtrl   },
  { 0x00200000, 0x00240000, &g_gpregs,    Ram::GpRegs    },   /* model2a_crx_mem */
  { 0x12000000, 0x12400000, &g_tex0,      Ram::Texture0  },   /* 2 MB each, mirrored */
  { 0x12400000, 0x12800000, &g_tex1,      Ram::Texture1  },
  { 0x01000000, 0x01010000, &g_tile,      Ram::Tile      },
  { 0x01080000, 0x01100000, &g_char,      Ram::Char      },
  { 0x01800000, 0x01804000, &g_palette,   Ram::Palette   },
  { 0x01810000, 0x0181c000, &g_colorxlat, Ram::ColorXlat },
  { 0x01d00000, 0x01d04000, &g_backup1,   Ram::Backup1   },
  { 0x01d80000, 0x01d90000, &g_backup2,   Ram::Backup2   },
  { 0x12800000, 0x12820000, &g_luma,      Ram::Luma      },
};
static_assert(sizeof REGIONS / sizeof REGIONS[0] == size_t(Ram::COUNT), "one region for each Ram");

/* folds the mirrors of the tile and character RAM onto their base */
static inline uint32_t canon(uint32_t a)
{
  uint32_t t = a & ~0x00110000u;
  if (t >= 0x01000000 && t < 0x01010000) return t;
  t = a & ~0x00100000u;
  if (t >= 0x01080000 && t < 0x01100000) return t;
  return a;
}

/* the index wraps at the size of the RAM, which gives the mirrors of buffer and texture RAM */
static inline size_t offset_in(const Region *r, uint32_t a)
{
  return size_t((canon(a) - r->base) % r->data->size());
}

static Region *region_of(uint32_t a)
{
  a = canon(a);
  for (auto &r : REGIONS)
    if (a >= r.base && a < r.end) return &r;
  return nullptr;
}

static bool is_rom(uint32_t a) { return a >= ROM_BASE && a < ROM_END; }

/* The shortcut for the accesses that touch only ROM or RAM, nearly all of them (memory.h):
 * per 64 KB page, its bytes when the whole page is one memory (program or data ROM, or a RAM
 * with its mirrors folded). Pages with a device, a smaller RAM or nothing in them stay
 * empty and go the long way, so what is read or written is the same either way. */
const uint8_t *rt_read_page[0x10000];
uint8_t *rt_write_page[0x10000];

static void map_pages()
{
  for (uint32_t p = 0; p < 0x10000; p++)
  {
    const uint32_t first = p << 16, last = first | 0xffff;
    uint8_t *bytes = nullptr;
    bool ram = false;
    if (is_rom(first) && is_rom(last)) bytes = g_rom.data() + (first - ROM_BASE);
    else if (first >= DATA_BASE && last < DATA_END && last - DATA_BASE < g_data.size())
      bytes = g_data.data() + (first - DATA_BASE);
    else if (Region *r = region_of(first))
    {
      const size_t at = offset_in(r, first);
      if (region_of(last) == r && canon(last) - canon(first) == 0xffff && at + 0x10000 <= r->data->size())
        bytes = r->data->data() + at, ram = true;
    }
    rt_read_page[p] = bytes;
    rt_write_page[p] = ram ? bytes : nullptr;
  }
}

bool bus_load(const char *program)
{
  const bool ok = files::read(program, g_rom) && !g_rom.empty();
  g_rom.resize(ROM_END - ROM_BASE, 0);
  const std::string dir = files::dir_of(program);
  files::read(dir + "data.bin", g_data);               /* the data ROM at 0x02000000 */
  files::read(dir + "tgp_tables.bin", g_tgp_tables);   /* TGP lookup tables (opr-14742a/14743a) */
  if (g_tgp_tables.size() < 0x40000) g_tgp_tables.resize(0x40000, 0);
  bus_reset_ram();
  return ok;
}

void bus_reset_ram()
{
  g_workram.assign(0x00100000, 0);
  g_bufferram.assign(0x00020000, 0);
  g_cpuctrl.assign(0x38, 0);
  g_gpregs.assign(0x00040000, 0);
  g_tex0.assign(0x00200000, 0);
  g_tex1.assign(0x00200000, 0);
  g_tile.assign(0x10000, 0); g_char.assign(0x80000, 0); g_palette.assign(0x4000, 0);
  g_colorxlat.assign(0xc000, 0);
  g_backup1.assign(0x4000, 0xff);                      /* battery RAM, MAME's default: all ones */
  g_backup2.assign(0x10000, 0);
  g_luma.assign(0x20000, 0);
  g_board.power_on();                                  /* the board too, its wiring kept */
  g_board.wiring.bufferram = g_bufferram.data(); g_board.wiring.tgp_tables = g_tgp_tables.data();
  g_board.connect();
  map_pages();
}

std::vector<uint8_t> &bus_ram(Ram which) { return *REGIONS[size_t(which)].data; }
const std::vector<uint8_t> &bus_data() { return g_data; }

uint32_t bus_read(uint32_t a, int bytes)
{
  if (const uint8_t *page = rt_read_page[a >> 16]; page && (a & 0xffff) + uint32_t(bytes) <= 0x10000)
  {
    const uint8_t *b = page + (a & 0xffff);
    switch (bytes)
    {
      case 1: return b[0];
      case 2: return uint32_t(b[0]) | uint32_t(b[1]) << 8;
      case 4: return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
    }
  }
  uint32_t v = 0;
  if (!is_rom(a) && !region_of(a) && g_board.read(a, bytes, v)) return v;
  for (int i = 0; i < bytes; i++)
  {
    const uint32_t d = a + i;
    uint8_t b = 0;
    if (is_rom(d)) b = g_rom[d - ROM_BASE];
    else if (Region *r = region_of(d)) b = (*r->data)[offset_in(r, d)];
    else if (d >= DATA_BASE && d < DATA_END) b = (d - DATA_BASE) < g_data.size() ? g_data[d - DATA_BASE] : 0;
    v |= uint32_t(b) << (8 * i);
  }
  return v;
}

uint32_t bus_peek32(uint32_t a)
{
  uint32_t v = 0;
  for (int i = 0; i < 4; i++)
  {
    const uint32_t d = a + i;
    uint8_t b = 0;
    if (is_rom(d)) b = g_rom[d - ROM_BASE];
    else if (Region *r = region_of(d)) b = (*r->data)[offset_in(r, d)];
    v |= uint32_t(b) << (8 * i);
  }
  return v;
}

void bus_write(uint32_t a, uint32_t data, int bytes)
{
  if (uint8_t *page = rt_write_page[a >> 16]; page && (a & 0xffff) + uint32_t(bytes) <= 0x10000)
  {
    uint8_t *b = page + (a & 0xffff);
    for (int i = 0; i < bytes; i++) b[i] = uint8_t(data >> (8 * i));
    return;
  }
  if (!is_rom(a) && !region_of(a) && g_board.write(a, data, bytes)) return;
  for (int i = 0; i < bytes; i++)
    if (Region *r = region_of(a + i)) (*r->data)[offset_in(r, a + i)] = uint8_t(data >> (8 * i));
}
