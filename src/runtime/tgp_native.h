/* A TGP program translated to C++ by tools/recomp_tgp.py (build/gen_tgp/tgp_gen.cpp). Model2Tgp
 * uses it when the program the game uploads is word for word the one that was translated;
 * otherwise, and whenever the translated code gives control back, the interpreter runs. */
#pragma once
#include <cstddef>
#include <cstdint>
#include "mb86233.h"

struct TgpNative
{
  const uint32_t *words;           /* the program it was made from */
  size_t count;
  /* runs from c.m_pc; true when the TGP waits on its input FIFO, false when the interpreter
   * has to go on from c.m_pc (address outside the program, or too long without waiting) */
  bool (*run)(Mb86233 &c);
};

extern const TgpNative tgp_native;
