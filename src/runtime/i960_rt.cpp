/* Out-of-line parts of the i960 runtime (see i960_rt.h). */
#include "i960_rt.h"
#include <cstdio>
#include <cstdlib>

void rt_ret(Ctx &c)
{
  switch (c.r[PFP] & 7)
  {
  case 0:
    rt_ret0(c);
    break;
  case 7: {                                   /* return from interrupt: PC and AC were saved below FP */
    uint32_t x = rd32(c.r[FP] - 16), y = rd32(c.r[FP] - 12);
    rt_ret0(c);
    c.ac = y;
    c.pc = x;
    rt_check_pending(c);
    break;
  }
  default:
    fprintf(stderr, "rt_ret: unsupported return type %u at fp %08x\n", c.r[PFP] & 7, c.r[FP]);
    exit(1);
  }
}

void rt_flushreg(Ctx &c)
{
  if (c.rcache_pos > 4) c.rcache_pos = 4;
  for (int t = 0; t < c.rcache_pos; t++)
    for (int i = 0; i < 16; i++) wr32(c.rcache_frame[t] + 4 * i, c.rcache[t][i]);
  c.rcache_pos = 0;
}

void (*rt_missing_hook)(const char *message) = nullptr;
bool rt_gun_wide = false;

/* The game reached code the analysis did not find. The address goes to missing_code.txt (same
 * format as tools/seeds.txt) so that it can be added and the game recompiled. */
[[noreturn]] void rt_missing(Ctx &c, uint32_t target, uint32_t from)
{
  char msg[160];
  snprintf(msg, sizeof msg, "no generated code for 0x%08x (jump from 0x%08x, %llu instructions)",
           target, from, (unsigned long long)c.insns);
  fprintf(stderr, "%s\n", msg);
  if (FILE *f = fopen("missing_code.txt", "a"))
  { fprintf(f, "%08x  # jump from 0x%08x, %llu instructions\n", target, from, (unsigned long long)c.insns); fclose(f); }
  if (rt_missing_hook) rt_missing_hook(msg);
  exit(3);
}

/* Runs an interrupt handler now: c.ip is the interrupted address and is restored after. */
static void take_interrupt(Ctx &c, int vector, int lvl)
{
  uint32_t int_tab = rd32(c.prcb + 20), int_sp = rd32(c.prcb + 24);
  uint32_t irqv = rd32(int_tab + 36 + (vector - 8) * 4);
  uint32_t sp = (c.pc & 0x2000) ? c.r[SP] : int_sp;
  sp = ((sp + 63) & ~63u) + 64;
  uint32_t resume = c.ip;
  rt_call(c, resume, 7, sp);
  wr32(c.r[FP] - 16, c.pc);
  wr32(c.r[FP] - 12, c.ac);
  wr32(c.r[FP] - 8, uint32_t(vector - 8));
  c.pc &= ~0x001f0401u;
  c.pc |= uint32_t(lvl) << 16;
  c.pc |= 0x2002;
  rt_dispatch(c, irqv, resume);
  if (c.ip != resume) rt_missing(c, c.ip, irqv);
}

void rt_check_immediate(Ctx &c)
{
  int cpu_pri = (c.pc >> 16) & 0x1f;
  if (c.immediate_irq && (cpu_pri < c.immediate_pri || c.immediate_pri == 31))
  {
    c.immediate_irq = 0;
    take_interrupt(c, c.immediate_vector, c.immediate_pri);
  }
}

void rt_check_pending(Ctx &c)
{
  uint32_t int_tab = rd32(c.prcb + 20);
  int cpu_pri = (c.pc >> 16) & 0x1f;
  uint32_t pending_pri = rd32(int_tab);
  static const uint32_t lvlmask[4] = {0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000};
  for (int lvl = 31; lvl >= 0; lvl--)
  {
    if (!((pending_pri & (1u << lvl)) && (cpu_pri < lvl || lvl == 31))) continue;
    uint32_t word = (lvl / 4) * 4 + 4;
    int wordl = (lvl % 4) * 8, wordh = wordl + 7, take = -1;
    uint32_t vword = rd32(int_tab + word);
    for (int irq = wordh; irq >= wordl; irq--)
      if (vword & (1u << irq)) { vword &= ~(1u << irq); wr32(int_tab + word, vword); take = irq; break; }
    if (take == -1) { pending_pri &= ~(1u << lvl); wr32(int_tab, pending_pri); return; }
    if (!(vword & lvlmask[lvl % 4])) { pending_pri &= ~(1u << lvl); wr32(int_tab, pending_pri); }
    take += (lvl / 4) * 32;
    take_interrupt(c, take, lvl);
    return;
  }
}

void rt_set_input(Ctx &c, int line, int state)
{
  if (c.irq_line_state[line] == state) return;
  c.irq_line_state[line] = state;
  uint32_t int_tab = rd32(c.prcb + 20);
  int cpu_pri = (c.pc >> 16) & 0x1f;
  int vector = (c.icr >> (8 * line)) & 0xff;
  if (!vector) return;
  int priority = vector / 8;
  if (!state) return;
  if ((cpu_pri < priority || priority == 31) && c.immediate_irq == 0)
  {
    c.immediate_irq = 1; c.immediate_vector = vector; c.immediate_pri = priority;
  }
  else
  {
    wr32(int_tab, rd32(int_tab) | (1u << priority));
    uint32_t word = (vector / 32) * 4 + 4;
    wr32(int_tab + word, rd32(int_tab + word) | (1u << (vector % 32)));
  }
}
