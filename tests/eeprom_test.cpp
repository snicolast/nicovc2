/* The 93C46 EEPROM model (src/runtime/eeprom93c46.h) driven bit by bit as the board does:
 * writes need the enable command, a read sends a zero and then the word, most significant
 * bit first, and goes on with the next address. */
#include "eeprom93c46.h"
#include <cstdio>

static Eeprom93c46 e;
static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

static void bit(bool di) { e.lines(di, false, true); e.lines(di, true, true); }
static void select() { e.lines(false, false, false); e.lines(false, false, true); }
static void deselect() { e.lines(false, false, false); }

/* start bit, two bits of opcode, six of address */
static void command(int opcode, int address)
{
  select();
  bit(true);
  for (int i = 1; i >= 0; i--) bit((opcode >> i) & 1);
  for (int i = 5; i >= 0; i--) bit((address >> i) & 1);
}

static void write(int address, unsigned value)
{
  command(1, address);
  for (int i = 15; i >= 0; i--) bit((value >> i) & 1);
  deselect();
}

static unsigned read_next()
{
  unsigned v = 0;
  for (int i = 0; i < 16; i++) { bit(false); v = v << 1 | (e.out() ? 1 : 0); }
  return v;
}

int main()
{
  check(e.mem[5] == 0xffff, "erased after power on");
  write(5, 0x1234);
  check(e.mem[5] == 0xffff, "a write before the enable command is ignored");
  command(0, 0x30); deselect();                         /* write enable */
  write(5, 0x1234);
  write(6, 0xbeef);
  check(e.mem[5] == 0x1234 && e.mem[6] == 0xbeef && e.writes == 2, "write");
  command(2, 5);
  check(!e.out(), "a read starts with a zero");
  check(read_next() == 0x1234, "read");
  check(read_next() == 0xbeef, "a read goes on with the next word");
  deselect();
  check(e.out(), "the output is high when idle");
  command(3, 5); deselect();                            /* erase */
  check(e.mem[5] == 0xffff, "erase");
  command(0, 0x10);                                     /* write all */
  for (int i = 15; i >= 0; i--) bit((0x5aa5 >> i) & 1);
  deselect();
  check(e.mem[0] == 0x5aa5 && e.mem[63] == 0x5aa5, "write all");
  command(0, 0x00); deselect();                         /* write disable */
  write(7, 0x1111);
  check(e.mem[7] == 0x5aa5, "a write after the disable command is ignored");
  if (!failures) printf("eeprom: all passed\n");
  return failures ? 1 : 0;
}
