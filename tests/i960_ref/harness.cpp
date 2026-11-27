/* The reference the recompiled code is compared with: the program run by MAME's i960
 * interpreter (i960_core.cpp, BSD-3-Clause) on the same memory map and devices
 * (src/runtime/memory.h). tools/check_boot.sh runs both for the same number of instructions
 * and compares registers and RAM.
 *
 *   i960_harness [--image data/program.bin] [--steps N] [--dump FILE] [--regs]
 *
 * --regs prints the registers before every instruction (with a small --steps). */
#include "mame_stub.h"
#include "i960.h"
#include "../../src/runtime/dump_state.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

void i960_fatalerror(const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  printf("\ni960 core: ");
  vprintf(fmt, ap);
  va_end(ap);
  fflush(stdout);
  exit(1);
}

static void print_regs(i960_cpu_device &cpu, long long step)
{
  printf("%6lld  pc=%08x ip=%08x ac=%08x  r0..r3=%08x %08x %08x %08x  sp=%08x fp=%08x\n", step, cpu.harness_pc(),
         cpu.harness_ip(), cpu.harness_ac(), cpu.harness_reg(0), cpu.harness_reg(1), cpu.harness_reg(2), cpu.harness_reg(3),
         cpu.harness_reg(I960_SP), cpu.harness_reg(I960_FP));
}

int main(int argc, char **argv)
{
  long long steps = 100;
  bool regs = false;
  const char *image = "data/program.bin", *dump = nullptr;
  for (int i = 1; i < argc; i++)
  {
    if (!strcmp(argv[i], "--steps") && i + 1 < argc) steps = atoll(argv[++i]);
    else if (!strcmp(argv[i], "--image") && i + 1 < argc) image = argv[++i];
    else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
    else if (!strcmp(argv[i], "--regs")) regs = true;
    else { printf("unknown option: %s\n", argv[i]); return 2; }
  }
  if (!bus_load(image)) { printf("cannot read %s (tools/romtool.py writes it from the ROM set)\n", image); return 1; }

  machine_config mc;
  i80960ka_device cpu(mc, "maincpu", nullptr, 0);
  cpu.harness_start();
  cpu.harness_reset();
  if (regs)
  {
    for (long long i = 0; i < steps; i++) { print_regs(cpu, i); cpu.harness_run(1); }
    return 0;
  }

  /* One instruction at a time. The devices tick at taken backward branches, the points where
   * the recompiled code polls, so both see every interrupt at the same instruction; and the
   * run stops at the first such branch at or after `steps`, as the recompiled one does. */
  Model2Board &b = bus_board();
  b.wiring.clock = &cpu.m_insns;
  /* read once: getenv on every instruction made the boot test several times slower */
  const char *tf = getenv("HTRACE_FROM"), *tt = getenv("HTRACE_TO");
  const long long trace_from = tf ? atoll(tf) : 1, trace_to = tf && tt ? atoll(tt) : 0;
  for (;;)
  {
    const uint64_t before = cpu.harness_insns();
    cpu.harness_run(1);                             /* may only enter an interrupt handler */
    if (cpu.harness_insns() == before) cpu.harness_run(1);
    const long long done = (long long)cpu.harness_insns();
    const uint32_t ip = cpu.harness_pip(), op = bus_peek32(ip) >> 24;
    if (done >= trace_from && done <= trace_to)
      printf("%lld %08x\n", done, ip);              /* debugging aid: the instructions of a range */
    const bool branch = op == 0x08 || (op >= 0x10 && op <= 0x17) || (op >= 0x30 && op <= 0x3f);
    const bool back = branch && cpu.harness_ip() <= ip;
    if (back && done >= steps) { printf("stopped after %lld instructions\n", done); break; }
    if (back && uint64_t(done) >= b.next_event())
    {
      static FILE *ev = getenv("EVENT_LOG") ? fopen(getenv("EVENT_LOG"), "w") : nullptr;
      if (ev) fprintf(ev, "%lld %08x\n", done, cpu.harness_ip());
      b.advance(uint64_t(done));
      for (int l = 0; l < 4; l++)
      {
        if (b.dropped & (1 << l)) cpu.harness_set_input(l, 0);
        cpu.harness_set_input(l, b.line(l));
      }
      b.dropped = 0;
    }
  }
  printf("frames %llu, intena %x\n", (unsigned long long)b.frames, b.intena);
  b.report();
  print_regs(cpu, steps);
  if (dump)
  {
    uint32_t r[32];
    for (int i = 0; i < 32; i++) r[i] = cpu.harness_reg(i);
    dump_state(dump, r, cpu.harness_ac());
  }
  return 0;
}
