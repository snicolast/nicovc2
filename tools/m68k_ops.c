/* Build-time helper of tools/recomp_m68k.py: asks Musashi itself which handler and how many
 * cycles each of the 65,536 opcodes has on a 68000, so the translator does not have to
 * mirror the way Musashi builds its tables. Prints "opcode table-entry cycles"; the entry
 * is the index into m68k_opcode_handler_table (-1: illegal). Built together with m68kcpu.c. */
#include <stdio.h>
#include "m68kops.c"

unsigned int m68k_read_memory_8(unsigned int a) { return 0; }
unsigned int m68k_read_memory_16(unsigned int a) { return 0; }
unsigned int m68k_read_memory_32(unsigned int a) { return 0; }
void m68k_write_memory_8(unsigned int a, unsigned int v) {}
void m68k_write_memory_16(unsigned int a, unsigned int v) {}
void m68k_write_memory_32(unsigned int a, unsigned int v) {}

int main(void)
{
  m68ki_build_opcode_table();
  int entries = 0;
  while (m68k_opcode_handler_table[entries].opcode_handler) entries++;
  for (int op = 0; op < 0x10000; op++)
  {
    int found = -1;
    for (int e = 0; e < entries; e++)
    {
      const opcode_handler_struct *o = &m68k_opcode_handler_table[e];
      if (o->opcode_handler == m68ki_instruction_jump_table[op] && (op & o->mask) == o->match) found = e;
    }
    printf("%04x %d %d\n", op, found, m68ki_cycles[0][op]);
  }
  return 0;
}
