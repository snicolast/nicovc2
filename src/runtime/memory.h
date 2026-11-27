/* The main CPU's memory map: program ROM, the RAMs and, through Model2Board, the devices.
 * There is one map for everything that runs the program: the recompiled code and the
 * reference interpreter of the tests (tests/i960_ref) must see the same machine, or
 * comparing them would mean nothing.
 *
 * After MAME's model2.cpp (model2_base_mem, model2_tgp_mem, model2a_crx_mem):
 *   00000000-001fffff  program ROM               00200000-0023ffff  RAM of the 2A-CRX board
 *   00500000-005fffff  work RAM                  00900000-0097ffff  buffer RAM (128 KB, mirrored)
 *   00e00000-00e00037  CPU control               01000000, 01080000 tile and character RAM
 *   01800000           palette                   01810000           colour translation
 *   01d00000-01d03fff  battery RAM               02000000-03ffffff  data ROM
 *   12000000, 12400000 texture RAM               12800000           luma RAM
 * Everything else is a device (Model2Board) or is ignored. */
#pragma once
#include <cstdint>
#include <vector>
#include "model2_board.h"

/* program.bin of tools/romtool.py; data.bin and tgp_tables.bin are read from the same directory.
 * Leaves the RAM and the board as after power on. */
bool bus_load(const char *program);
void bus_reset_ram();
uint32_t bus_read(uint32_t a, int bytes);
void bus_write(uint32_t a, uint32_t data, int bytes);
/* Per 64 KB page, its bytes when the whole page is plain ROM or RAM (written to only if RAM),
 * nullptr when reading or writing there needs the map above. Set by bus_reset_ram; the
 * recompiled program's reads and writes look here first (i960_rt.h) */
extern const uint8_t *rt_read_page[0x10000];
extern uint8_t *rt_write_page[0x10000];
/* a 32-bit read of ROM or RAM that touches no device */
uint32_t bus_peek32(uint32_t a);
/* the RAMs: work RAM, buffer RAM, CPU control, the 2A-CRX board's, texture RAM 0 and 1, tile and
 * character RAM, palette, colour translation, battery RAM (Backup1) and its neighbour, luma RAM */
enum class Ram { Work, Buffer, CpuCtrl, GpRegs, Texture0, Texture1, Tile, Char, Palette, ColorXlat, Backup1, Backup2, Luma, COUNT };
std::vector<uint8_t> &bus_ram(Ram which);
/* data.bin, the data ROM */
const std::vector<uint8_t> &bus_data();
/* the devices around the CPU */
Model2Board &bus_board();
