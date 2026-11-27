/* State dump shared by the reference harness and the program: the 16 global registers, AC,
 * then work RAM, buffer RAM and the 2A-CRX RAM, so the two can be compared byte by byte.
 * Local registers are left out: they depend on where in a loop each run stopped. */
#pragma once
#include "memory.h"
#include <cstdio>
#include <cstdint>

inline void dump_state(const char *path, const uint32_t *r, uint32_t ac)
{
  FILE *f = fopen(path, "wb");
  if (!f) return;
  fwrite(r + 16, 4, 16, f);
  fwrite(&ac, 4, 1, f);
  for (Ram z : {Ram::Work, Ram::Buffer, Ram::GpRegs})
  {
    const std::vector<uint8_t> &v = bus_ram(z);
    fwrite(v.data(), 1, v.size(), f);
  }
  fclose(f);
}
