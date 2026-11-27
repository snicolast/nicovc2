/* 93C46 serial EEPROM, 64 words of 16 bits (Microwire): the board keeps the game settings and
 * the bookkeeping here. Behaviour after MAME's eepromser.cpp (standard 93Cx6 family): data in is
 * sampled and data out changes on the rising edge of the clock while chip select is high, a
 * read sends a 0 before the 16 bits and goes on with the next word, and writes and erases
 * need the write-enable command first and happen when chip select falls. */
#pragma once
#include <cstdint>

struct Eeprom93c46
{
  uint16_t mem[64];
  uint64_t reads = 0, writes = 0;        /* commands, for the report */

  Eeprom93c46() { for (uint16_t &w : mem) w = 0xffff; }

  /* the three input lines, in the order MAME's driver drives them: DI, CLK, CS */
  void lines(bool di_, bool clk_, bool cs_)
  {
    di = di_;
    if (clk_ && !clk && cs) clock();
    clk = clk_;
    if (cs_ != cs)
    {
      if (!cs_ && state == COMPLETE) execute();
      cs = cs_;
      state = cs ? START : RESET;
      dout = true;
    }
  }
  bool out() const { return dout; }

private:
  enum State { RESET, START, COMMAND, READING, DATA, COMPLETE } state = RESET;
  bool di = false, clk = false, cs = false, dout = true, enabled = false;
  uint32_t shift = 0;
  int bits = 0;
  uint8_t command = 0, address = 0;

  void clock()
  {
    switch (state)
    {
    case START:
      if (di) { state = COMMAND; shift = 0; bits = 0; }
      break;
    case COMMAND:
      shift = shift << 1 | (di ? 1 : 0);
      if (++bits < 8) break;
      command = uint8_t(shift >> 6); address = shift & 0x3f;
      if (command == 2) { state = READING; reads++; shift = mem[address]; bits = 0; dout = false; }
      else if (command == 1 || (command == 0 && (address >> 4) == 1)) { state = DATA; shift = 0; bits = 0; }
      else state = COMPLETE;
      break;
    case READING:
      dout = (shift >> 15) & 1;
      shift <<= 1;
      if (++bits == 16) { address = (address + 1) & 0x3f; shift = mem[address]; bits = 0; }
      break;
    case DATA:
      shift = shift << 1 | (di ? 1 : 0);
      if (++bits == 16) state = COMPLETE;
      break;
    default: break;
    }
  }

  void execute()
  {
    if (command == 0)
    {
      switch (address >> 4)
      {
      case 0: enabled = false; return;                                   /* write disable */
      case 3: enabled = true; return;                                    /* write enable */
      case 1: if (enabled) { for (uint16_t &w : mem) w = uint16_t(shift); writes++; } return;   /* write all */
      case 2: if (enabled) { for (uint16_t &w : mem) w = 0xffff; writes++; } return;            /* erase all */
      }
    }
    if (!enabled) return;
    if (command == 1) mem[address] = uint16_t(shift);                    /* write */
    else if (command == 3) mem[address] = 0xffff;                        /* erase */
    else return;
    writes++;
  }
};
