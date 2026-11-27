#include "sound_board.h"
#include <cstdio>
#include <cstring>

extern "C" {
#include "m68k.h"
}
#include "m68k_native.h"
#include "../common/files.h"

static Model2Sound *g_sound = nullptr;                   /* the board whose 68000 Musashi holds */

/* Musashi has one 68000: the board that held it keeps its registers until it runs again */
static void put_away_held_cpu()
{
  if (g_sound) { g_sound->cpu_state.resize(m68k_context_size()); m68k_get_context(g_sound->cpu_state.data()); }
}

/* FNV-1a, as tools/recomp_m68k.py */
static constexpr uint64_t FNV_START = 0xcbf29ce484222325ull;
static inline uint64_t fnv1a(uint64_t h, uint64_t v) { return (h ^ v) * 0x100000001b3ull; }

void Model2Sound::activate()
{
  if (g_sound != this)
  {
    put_away_held_cpu();
    if (!cpu_state.empty()) m68k_set_context(cpu_state.data());
    g_sound = this;
  }
  m68kgen_ram = ram.data(); m68kgen_rom = rom.data();
}

bool Model2Sound::load(const std::string &datadir)
{
  if (!files::read(datadir + "sound_program.bin", rom) || !files::read(datadir + "sound_samples.bin", samples)) return false;
  rom.resize(0x80000);
  samples.resize(0x800000);
  uint64_t h = FNV_START;
  for (uint8_t b : rom) h = fnv1a(h, b);
  native_ok = h == m68kgen_rom_hash;
  return true;
}

void Model2Sound::reset()
{
  if (g_sound != this) put_away_held_cpu();
  g_sound = this;
  cpu_state.clear();
  ram.assign(0x80000, 0);
  memcpy(ram.data(), rom.data(), 16);                    /* MAME reset_model2_scsp: the vectors go to RAM */
  irq_lines = 0; generated = 0; midi_bytes = 0;
  out.clear();
  scsp.set_ram(ram.data(), uint32_t(ram.size()));
  scsp.irq_ctx = this;
  scsp.irq_cb = [](void *ctx, int level, int state) {
    Model2Sound *s = static_cast<Model2Sound *>(ctx);
    if (state) s->irq_lines |= 1u << level; else s->irq_lines &= ~(1u << level);
    int top = 0;
    for (int l = 7; l >= 1; l--) if (s->irq_lines & (1u << l)) { top = l; break; }
    m68k_set_irq(top);
  };
  scsp.start();
  m68kgen_ram = ram.data(); m68kgen_rom = rom.data();
  m68kgen_fallbacks = 0; m68kgen_missing_count = 0;
  m68k_init();
  m68k_set_cpu_type(M68K_CPU_TYPE_68000);
  m68k_pulse_reset();
}

void Model2Sound::run_to(uint64_t total)
{
  activate();
  const bool native = use_native && native_ok;
  while (generated < total)
  {
    if (native) m68kgen_execute(CYCLES_PER_SAMPLE); else m68k_execute(CYCLES_PER_SAMPLE);
    int16_t s[2];
    scsp.generate(s, 1);
    out.push_back(s[0]); out.push_back(s[1]);
    generated++;
  }
}

void Model2Sound::report() const
{
  printf("sound: %llu samples, %llu MIDI bytes received, %llu lost, master volume %d/15\n", (unsigned long long)generated,
         (unsigned long long)midi_bytes, scsp.midi_lost, scsp.master_volume());
  uint64_t h = FNV_START;                                /* RAM and 68000 registers, to compare runs */
  for (uint8_t b : ram) h = fnv1a(h, b);
  for (int r = M68K_REG_D0; r <= M68K_REG_SR; r++) h = fnv1a(h, m68k_get_reg(nullptr, m68k_register_t(r)));
  printf("sound: state %016llx\n", (unsigned long long)h);
  if (!use_native) { printf("sound: 68000 interpreted\n"); return; }
  if (!native_ok) { printf("sound: 68000 interpreted, the recompiled program is not this one\n"); return; }
  printf("sound: 68000 recompiled (%u instructions), %llu instructions handed to the interpreter", m68kgen_instructions,
         m68kgen_fallbacks);
  for (int i = 0; i < m68kgen_missing_count; i++) printf("%s%06x", i ? " " : " at ", m68kgen_missing[i]);
  printf("\n");
}

uint32_t Model2Sound::read(uint32_t a, int bytes)
{
  a &= 0xffffff;
  const std::vector<uint8_t> *area = nullptr;
  uint32_t at = 0;
  if (a < 0x080000) { area = &ram; at = a; }
  else if (a >= 0x100000 && a < 0x101000)
  {
    if (bytes == 1) { const uint16_t w = scsp.read((a & 0xfff) >> 1, (a & 1) ? 0x00ff : 0xff00); return (a & 1) ? (w & 0xff) : (w >> 8); }
    uint32_t v = scsp.read((a & 0xfff) >> 1);
    if (bytes == 4) v = v << 16 | scsp.read(((a + 2) & 0xfff) >> 1);
    return v;
  }
  else if (a >= 0x600000 && a < 0x680000) { area = &rom; at = a - 0x600000; }
  else if (a >= 0x800000) { area = &samples; at = a - 0x800000; }   /* 0x800000, bank4 and bank5 are contiguous */
  if (!area) return 0;
  /* a read that starts in the last bytes of an area wraps inside it, as the writes do, instead
   * of reading past its end (the three sizes are powers of two) */
  const uint32_t mask = uint32_t(area->size()) - 1;
  uint32_t v = 0;
  for (int i = 0; i < bytes; i++) v = v << 8 | (*area)[(at + uint32_t(i)) & mask];
  return v;
}

void Model2Sound::write(uint32_t a, uint32_t v, int bytes)
{
  a &= 0xffffff;
  if (a < 0x080000)
  {
    for (int i = 0; i < bytes; i++) ram[(a + i) & 0x7ffff] = uint8_t(v >> (8 * (bytes - 1 - i)));
    return;
  }
  if (a >= 0x100000 && a < 0x101000)
  {
    if (bytes == 1) scsp.write((a & 0xfff) >> 1, (a & 1) ? uint16_t(v & 0xff) : uint16_t(v << 8), (a & 1) ? 0x00ff : 0xff00);
    else if (bytes == 2) scsp.write((a & 0xfff) >> 1, uint16_t(v));
    else { scsp.write((a & 0xfff) >> 1, uint16_t(v >> 16)); scsp.write(((a + 2) & 0xfff) >> 1, uint16_t(v)); }
  }
  /* 0x400000 (model2snd_ctrl): sample banking, which no game needs */
}

extern "C" {
unsigned int m68k_read_memory_8(unsigned int a) { return g_sound->read(a, 1); }
unsigned int m68k_read_memory_16(unsigned int a) { return g_sound->read(a, 2); }
unsigned int m68k_read_memory_32(unsigned int a) { return g_sound->read(a, 4); }
void m68k_write_memory_8(unsigned int a, unsigned int v) { g_sound->write(a, v, 1); }
void m68k_write_memory_16(unsigned int a, unsigned int v) { g_sound->write(a, v, 2); }
void m68k_write_memory_32(unsigned int a, unsigned int v) { g_sound->write(a, v, 4); }
}
