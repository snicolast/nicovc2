#include "model2_tgp.h"
#include "tgp_native.h"
#include <cstring>
#include <algorithm>

uint32_t Model2Tgp::table(uint32_t i) const
{
  if (!tables) return 0;
  const uint8_t *p = tables + (i & 0xffff) * 4;
  return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24;
}

uint32_t Model2Tgp::buf_r(uint32_t i) const
{
  const uint8_t *p = bufferram + (i & 0x7fff) * 4;
  return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24;
}

void Model2Tgp::buf_w(uint32_t i, uint32_t v)
{
  uint8_t *p = bufferram + (i & 0x7fff) * 4;
  p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
}

void Model2Tgp::ctl_write(uint32_t old_ctl, uint32_t ctl)             /* copro_ctl1_w */
{
  if ((ctl ^ old_ctl) != 0x80000000) return;
  if (ctl & 0x80000000) { coprocnt = 0; halted = true; }              /* copro_halt */
  else                                                                /* copro_boot */
  {
    halted = false; cpu.reset(); boots++;
    native_ok = native && coprocnt == native->count && !memcmp(cpu.prog, native->words, native->count * 4);
    run();
  }
}

void Model2Tgp::fifo_write(uint32_t ctl, uint32_t v)                  /* copro_fifo_w */
{
  if (ctl & 0x80000000) { cpu.prog[coprocnt & 0xfff] = v; coprocnt++; return; }
  fifo_in.push_back(v);
  run();
}

void Model2Tgp::function_port_write(uint32_t offset, uint32_t v)       /* copro_function_port_w */
{
  uint32_t d = v & 0x800fffff;
  uint32_t a = (offset >> 2) & 0xff;
  d |= a << 23;
  fifo_in.push_back(d);
  run();
}

uint32_t Model2Tgp::fifo_read()                                       /* copro_fifo_r */
{
  if (fifo_out.empty()) { run(); }
  if (fifo_out.empty()) { empty_pops++; return 0; }
  uint32_t v = fifo_out.front();
  fifo_out.pop_front();
  return v;
}

void Model2Tgp::run()
{
  /* until it waits on the input FIFO; the cap only guards against a runaway program */
  for (int slice = 0; !halted && slice < 4096; slice++)
  {
    if (native_ok)
    {
      native_runs++;
      if (native->run(cpu)) break;
      native_yields++;                               /* the interpreter goes on from where it left */
    }
    if (!cpu.run(1024)) break;
  }
}

/* ---- TGP side ---- */
uint32_t Model2Tgp::rf_r(uint8_t a)
{
  if (a == 1)                                                          /* input FIFO */
  {
    if (fifo_in.empty()) { cpu.stall(); return 0; }
    uint32_t v = fifo_in.front();
    fifo_in.pop_front();
    return v;
  }
  return 0;
}

void Model2Tgp::rf_w(uint8_t a, uint32_t v)
{
  if (a == 2) fifo_out.push_back(v);                                   /* output FIFO */
  else if (a == 3) bank_reg = v;                                       /* copro_tgp_bank_w */
}

uint32_t Model2Tgp::io_r(uint16_t offset)
{
  if (bank_reg & 0xc00000)                                             /* copro_tgp_memory_r */
  {
    uint32_t adr = (bank_reg & 0xff0000) | offset;
    if (adr & 0x800000) return 0;                                      /* copro_data: empty on vcop2 */
    if (adr & 0x400000) return buf_r(adr & 0x7fff);
    return 0;
  }
  if (offset >= 0x20 && offset < 0x24)                                 /* copro_sincos_r */
  {
    uint32_t ang = sincos_base + (offset - 0x20) * 0x4000;
    uint32_t index = ang & 0x3fff;
    if (ang & 0x4000) index = std::min(0x4000 - int(index), 0x3fff);
    uint32_t result = table(index);
    if (ang & 0x8000) result ^= 0x80000000;
    return result;
  }
  if (offset >= 0x24 && offset < 0x28)                                 /* copro_atan_r */
  {
    uint8_t ie = uint8_t(0x88 - (atan_base[3] >> 23));
    bool s0 = atan_base[0] & 0x80000000;
    bool s1 = atan_base[1] & 0x80000000;
    bool s2 = (atan_base[0] & 0x7fffffff) <= (atan_base[1] & 0x7fffffff);
    uint32_t im = atan_base[3] & 0x7fffff;
    uint32_t index = ie <= 0x17 ? (im | 0x800000) >> ie : 0;
    if (index == 0x4000) index = 0x3fff;
    uint32_t result = table(index | 0x4000);
    if (s0 ^ s1 ^ s2) result >>= 16;
    if (s2) result += 0x4000;
    if ((s0 && !s2) || (s1 && s2)) result += 0x8000;
    return result & 0xffff;
  }
  if (offset >= 0x28 && offset < 0x2a)                                 /* copro_inv_r */
  {
    uint32_t o = offset - 0x28;
    uint32_t index = ((inv_base >> 9) & 0x3ffe) | (o & 1);
    uint32_t result = table(index | 0x8000);
    uint8_t bexp = (inv_base >> 23) & 0xff;
    uint8_t exp = uint8_t((result >> 23) + (0x7f - bexp));
    result = (result & 0x007fffff) | (uint32_t(exp) << 23);
    if ((inv_base & 0x80000000) && o) result |= 0x80000000;
    return result;
  }
  if (offset >= 0x2a && offset < 0x2c)                                 /* copro_isqrt_r */
  {
    uint32_t o = offset - 0x2a;
    uint32_t index = 0x2000 ^ (((isqrt_base >> 10) & 0x3ffe) | (o & 1));
    uint32_t result = table(index | 0xc000);
    uint8_t bexp = (isqrt_base >> 24) & 0x7f;
    uint8_t exp = uint8_t((result >> 23) + (0x3f - bexp));
    result = (result & 0x807fffff) | (uint32_t(exp) << 23);
    if (!(o & 1)) result &= 0x7fffffff;
    return result;
  }
  return 0;
}

void Model2Tgp::io_w(uint16_t offset, uint32_t v)
{
  if (bank_reg & 0xc00000)                                             /* copro_tgp_memory_w */
  {
    uint32_t adr = (bank_reg & 0xff0000) | offset;
    if (adr & 0x400000) buf_w(adr & 0x7fff, v);
    return;
  }
  if (offset >= 0x20 && offset < 0x24) sincos_base = v;
  else if (offset >= 0x24 && offset < 0x28)                            /* copro_atan_w */
  {
    atan_base[offset - 0x24] = v;
    cpu.gpio0_w((atan_base[0] & 0x7fffffff) <= (atan_base[1] & 0x7fffffff));
  }
  else if (offset >= 0x28 && offset < 0x2a) inv_base = v;
  else if (offset >= 0x2a && offset < 0x2c) isqrt_base = v;
}
