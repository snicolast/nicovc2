/* Which Model 2A-CRX regions answer multi-word accesses (ldl/ldt/ldq, stl/stt/stq)
 * as a burst: the address advances by 4 per word. Elsewhere (device ports such as
 * the geometry FIFO at 0x00800000) every word goes to the same address.
 * Source: MAME src/mame/sega/model2.cpp, the .flags(i960_cpu_device::BURST) entries
 * of model2_base_mem, model2_tgp_mem and model2a_crx_mem. */
#pragma once
#include <cstdint>

inline bool model2_burst(uint32_t a)
{
  return a < 0x00240000                                  /* program ROM, 2A-CRX RAM */
      || (a >= 0x00500000 && a < 0x00600000)             /* work RAM */
      || (a >= 0x00804000 && a < 0x00808000)             /* geo_prg */
      || (a >= 0x00880000 && a < 0x00884000)             /* copro function port */
      || (a >= 0x00900000 && a < 0x00980000)             /* buffer RAM (+mirrors) */
      || ((a & ~0x00110000u) >= 0x01000000 && (a & ~0x00110000u) < 0x01010000)   /* tile RAM */
      || ((a & ~0x00100000u) >= 0x01020000 && (a & ~0x00100000u) < 0x01020004)   /* ABSEL */
      || ((a & ~0x00100000u) >= 0x01080000 && (a & ~0x00100000u) < 0x01100000)   /* char RAM */
      || (a >= 0x01800000 && a < 0x01804000)             /* palette */
      || (a >= 0x01810000 && a < 0x0181C000)             /* colour translation */
      || ((a & ~0x00010000u) >= 0x01A00000 && (a & ~0x00010000u) < 0x01A04000)   /* comm share */
      || (a >= 0x01D00000 && a < 0x01D04000)             /* backup SRAM */
      || (a >= 0x01D80000 && a < 0x01D90000)
      || (a >= 0x02000000 && a < 0x04000000)             /* data ROM */
      || (a >= 0x06000000 && a < 0x07000000)
      || (a >= 0x11600000 && a < 0x11700000)             /* frame buffer banks */
      || (a >= 0x12000000 && a < 0x12820000);            /* texture RAM, luma RAM */
}
