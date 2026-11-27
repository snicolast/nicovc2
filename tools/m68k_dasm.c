/* Build-time helper of tools/recomp_m68k.py: disassembles every even address of the sound
 * program with Musashi's disassembler and prints "address length text", so the translator
 * knows instruction lengths without a 68000 decoder of its own.
 *   m68k_dasm sound_program.bin [base address, default 600000] */
#include <stdio.h>
#include <stdlib.h>
#include "m68k.h"

static unsigned char *rom;
static unsigned size, base = 0x600000;

static unsigned rd(unsigned a, int n)
{
  unsigned v = 0;
  for (int i = 0; i < n; i++) { unsigned o = a + i - base; v = v << 8 | (o < size ? rom[o] : 0); }
  return v;
}
unsigned int m68k_read_disassembler_8(unsigned int a) { return rd(a, 1); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return rd(a, 2); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return rd(a, 4); }

int main(int argc, char **argv)
{
  if (argc < 2) return 1;
  FILE *f = fopen(argv[1], "rb");
  if (!f) { perror(argv[1]); return 1; }
  fseek(f, 0, SEEK_END); size = ftell(f); fseek(f, 0, SEEK_SET);
  rom = malloc(size);
  if (fread(rom, 1, size, f) != size) return 1;
  if (argc > 2) base = strtoul(argv[2], 0, 16);
  char text[256];
  for (unsigned a = 0; a + 1 < size; a += 2)
  {
    unsigned r = m68k_disassemble(text, base + a, M68K_CPU_TYPE_68000);
    printf("%06x %u %s\n", base + a, r & 0xff, text);
  }
  return 0;
}
