/* Stand-in for the sound program's 68000 code recompiled from the ROM (gen_m68k, written by
 * tools/recomp_m68k.py during the build): nothing translated, and a hash no program has, so
 * Model2Sound keeps Musashi's interpreter. Only for building without the ROM
 * (tests/no_rom/files.cmake). */
#include "m68k.h"
#include "m68k_native.h"

unsigned char *m68kgen_ram, *m68kgen_rom;
const unsigned long long m68kgen_rom_hash = 0;
const unsigned int m68kgen_instructions = 0;
unsigned long long m68kgen_fallbacks;
unsigned int m68kgen_missing[M68KGEN_MISSING];
int m68kgen_missing_count;

int m68kgen_execute(int num_cycles) { return m68k_execute(num_cycles); }
