#!/usr/bin/env python3
"""Static recompiler for the sound board's 68000 program.

  recomp_m68k.py <sound_program.bin> <out dir> <m68k_dasm> <m68k_ops> <m68kops.c>

Writes <out dir>/m68k_gen.c: the program as one C function, m68kgen_execute(), which is a
drop-in replacement for Musashi's m68k_execute(). The 68000 state stays in Musashi's own
structure and each translated instruction is the body of Musashi's handler for that opcode
(taken from the m68kops.c that m68kmake generates), compiled inline with the opcode word as a
constant. So the fetch, the decoding and the dispatch disappear, register numbers and
addressing modes are fixed at compile time, branches to known places are plain gotos, and
anything the translator did not find (or code the program would put in RAM) falls back to
Musashi's interpreter one instruction at a time, with nothing to convert in between.

The code is resumable at every instruction: like the interpreter it stops when the cycle
budget of the call runs out, and the next call continues from the program counter. After
every instruction the program counter is compared with the expected one, because an
interrupt can be taken inside any instruction that touches the sound chip.

Needs two small programs that CMakeLists.txt builds first with Musashi: m68k_dasm
(instruction lengths, from Musashi's disassembler) and m68k_ops (handler and cycles of each
opcode, from Musashi's own tables), and the m68kops.c that Musashi's m68kmake generates.
Extra entry points, one hexadecimal address per line, can be given in tools/seeds_m68k.txt;
the game reports the addresses it had to interpret.
"""
import os
import re
import struct
import subprocess
import sys

BASE = 0x600000                 # where the sound board maps the program
HERE = os.path.dirname(os.path.abspath(__file__))


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def fnv1a(data):
    h = 0xcbf29ce484222325
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


class Program:
    def __init__(self, rom, dasm):
        self.rom = rom
        self.len = {}
        self.text = {}
        out = subprocess.run([dasm, sys.argv[1], '%x' % BASE], check=True,
                             capture_output=True, text=True).stdout
        for line in out.splitlines():
            a, n, t = line.split(' ', 2)
            self.len[int(a, 16)] = int(n)
            self.text[int(a, 16)] = t

    def inside(self, a):
        return BASE <= a < BASE + len(self.rom) - 1 and not a & 1

    def w(self, a):
        return struct.unpack_from('>H', self.rom, a - BASE)[0]

    def l(self, a):
        return struct.unpack_from('>I', self.rom, a - BASE)[0]

    def flow(self, a):
        """(valid, falls through, static targets, ends in a computed jump)"""
        op = self.w(a)
        if self.text[a].startswith('dc.w'):
            return False, False, [], False
        if op & 0xf000 == 0x6000:                       # Bcc, BRA, BSR
            d = op & 0xff
            t = a + 2 + (s16(self.w(a + 2)) if d == 0 else (d - 256 if d & 0x80 else d))
            return True, (op >> 8) & 0xf != 0, [t], False
        if op & 0xf0f8 == 0x50c8:                       # DBcc
            return True, True, [a + 2 + s16(self.w(a + 2))], False
        if op & 0xff80 == 0x4e80:                       # JSR, JMP
            jsr = not op & 0x40
            mode = op & 0x3f
            if mode == 0x38:
                return True, jsr, [s16(self.w(a + 2)) & 0xffffff], False
            if mode == 0x39:
                return True, jsr, [self.l(a + 2) & 0xffffff], False
            if mode == 0x3a:
                return True, jsr, [a + 2 + s16(self.w(a + 2))], False
            return True, jsr, [], True
        if op in (0x4e75, 0x4e73, 0x4e77):              # RTS, RTE, RTR
            return True, False, [], True
        return True, True, [], False

    def discover(self, seeds):
        code = set()
        work = list(seeds)
        while work:
            a = work.pop()
            if a in code or not self.inside(a):
                continue
            valid, falls, targets, _ = self.flow(a)
            if not valid:
                continue
            code.add(a)
            work += targets
            if falls:
                work.append(a + self.len[a])
            op = self.w(a)
            if op & 0xf1ff == 0x41fb:
                # lea (d8,PC,Xn),An: the program's way into its jump tables, rows of
                # "jmp (d16,PC)" that a following "jmp (An)" enters
                t = a + 2 + ((self.w(a + 2) & 0xff) ^ 0x80) - 0x80
                while self.inside(t) and self.w(t) == 0x4efa:
                    work.append(t)
                    t += 4
        return code


def load_musashi(ops_tool, opsfile):
    """handler name and cycles of each opcode, and the text of every handler"""
    src = open(opsfile).read()
    table = re.findall(r'^\t\{m68k_op_(\w+)\s*, 0x[0-9a-f]{4}, 0x[0-9a-f]{4}, \{', src, re.M)
    bodies = dict(re.findall(r'^static void m68k_op_(\w+)\(void\)\n\{\n(.*?)\n\}\n', src, re.M | re.S))
    ops = {}
    out = subprocess.run([ops_tool], check=True, capture_output=True, text=True).stdout
    for line in out.splitlines():
        op, entry, cycles = line.split()
        if int(entry) >= 0:
            ops[int(op, 16)] = (table[int(entry)], int(cycles))
    return ops, bodies


HEADER = r'''/* Generated by tools/recomp_m68k.py from the sound program: do not edit, do not commit. */
#define M68K_EMULATE_PMMU 0             /* a 68000 has none; only removes tests from the accessors */
#define m68k_read_memory_8 m68kgen_read_8
#define m68k_read_memory_16 m68kgen_read_16
#define m68k_read_memory_32 m68kgen_read_32
#define m68k_write_memory_8 m68kgen_write_8
#define m68k_write_memory_16 m68kgen_write_16
#define m68k_write_memory_32 m68kgen_write_32
#include "m68kcpu.h"
#include "m68kops.h"
#undef m68k_read_memory_8
#undef m68k_read_memory_16
#undef m68k_read_memory_32
#undef m68k_write_memory_8
#undef m68k_write_memory_16
#undef m68k_write_memory_32
/* the board's own functions (sound_board.cpp), for what is neither RAM nor ROM */
unsigned int m68k_read_memory_8(unsigned int address);
unsigned int m68k_read_memory_16(unsigned int address);
unsigned int m68k_read_memory_32(unsigned int address);
void m68k_write_memory_8(unsigned int address, unsigned int value);
void m68k_write_memory_16(unsigned int address, unsigned int value);
void m68k_write_memory_32(unsigned int address, unsigned int value);
#include "m68k_native.h"

extern int m68ki_initial_cycles;

unsigned char *m68kgen_ram, *m68kgen_rom;
unsigned long long m68kgen_fallbacks;
unsigned int m68kgen_missing[M68KGEN_MISSING];
int m68kgen_missing_count;

/* The sound board's memory as the translated code sees it: RAM and program ROM directly,
 * the rest (sound chip, samples) through the board's functions, like the interpreter. */
#define RAM_SIZE 0x80000u
#define ROM_BASE 0x%(base)xu
#define ROM_SIZE 0x80000u
unsigned int m68kgen_read_8(unsigned int a)
{
  if (a < RAM_SIZE) return m68kgen_ram[a];
  if (a - ROM_BASE < ROM_SIZE) return m68kgen_rom[a - ROM_BASE];
  return m68k_read_memory_8(a);
}
unsigned int m68kgen_read_16(unsigned int a)
{
  const unsigned char *p;
  if (a < RAM_SIZE - 1) p = m68kgen_ram + a;
  else if (a - ROM_BASE < ROM_SIZE - 1) p = m68kgen_rom + (a - ROM_BASE);
  else return m68k_read_memory_16(a);
  return p[0] << 8 | p[1];
}
unsigned int m68kgen_read_32(unsigned int a)
{
  const unsigned char *p;
  if (a < RAM_SIZE - 3) p = m68kgen_ram + a;
  else if (a - ROM_BASE < ROM_SIZE - 3) p = m68kgen_rom + (a - ROM_BASE);
  else return m68k_read_memory_32(a);
  return (unsigned int)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}
void m68kgen_write_8(unsigned int a, unsigned int v)
{
  if (a < RAM_SIZE) m68kgen_ram[a] = v;
  else m68k_write_memory_8(a, v);
}
void m68kgen_write_16(unsigned int a, unsigned int v)
{
  if (a < RAM_SIZE - 1) { m68kgen_ram[a] = v >> 8; m68kgen_ram[a + 1] = v; }
  else m68k_write_memory_16(a, v);
}
void m68kgen_write_32(unsigned int a, unsigned int v)
{
  if (a < RAM_SIZE - 3) { m68kgen_ram[a] = v >> 24; m68kgen_ram[a + 1] = v >> 16; m68kgen_ram[a + 2] = v >> 8; m68kgen_ram[a + 3] = v; }
  else m68k_write_memory_32(a, v);
}

const unsigned long long m68kgen_rom_hash = 0x%(hash)016xull;
const unsigned int m68kgen_instructions = %(count)d;

/* Musashi's handlers for the opcodes this program uses, with the opcode word as a parameter */
#undef REG_IR
#define REG_IR ir
#if defined(_MSC_VER) && !defined(__clang__)
/* MSVC: called, not inlined. Thousands of handlers inlined into the one function below
 * took its optimizer many minutes */
#define OP static __declspec(noinline) void
#else
#define OP static inline __attribute__((always_inline)) void
#endif
'''

FOOTER = r'''
int m68kgen_execute(int num_cycles)
{
  /* the same steps as m68k_execute() */
  if (RESET_CYCLES)
  {
    int rc = RESET_CYCLES;
    RESET_CYCLES = 0;
    num_cycles -= rc;
    if (num_cycles <= 0) return rc;
  }
  SET_CYCLES(num_cycles);
  m68ki_initial_cycles = num_cycles;
  m68ki_check_interrupts();
  if (CPU_STOPPED) { SET_CYCLES(0); return m68ki_initial_cycles; }
  goto dispatch;

%(code)s
dispatch:
  switch (REG_PC)
  {
%(cases)s
  default: break;
  }
  /* not translated: one instruction with the interpreter */
  if (!m68kgen_fallbacks++ || m68kgen_missing_count < M68KGEN_MISSING)
  {
    int i = 0;
    while (i < m68kgen_missing_count && m68kgen_missing[i] != REG_PC) i++;
    if (i == m68kgen_missing_count && i < M68KGEN_MISSING) m68kgen_missing[m68kgen_missing_count++] = REG_PC;
  }
  REG_PPC = REG_PC;
  m68ki_cpu.ir = m68ki_read_imm_16();
  m68ki_instruction_jump_table[m68ki_cpu.ir]();
  USE_CYCLES(CYC_INSTRUCTION[m68ki_cpu.ir]);
  if (GET_CYCLES() > 0) goto dispatch;
out:
  REG_PPC = REG_PC;
  return m68ki_initial_cycles - GET_CYCLES();
}
'''


def main():
    args = sys.argv[1:]
    rom = open(args[0], 'rb').read()
    outdir = args[1]
    prog = Program(rom, args[2])
    ops, bodies = load_musashi(args[3], args[4])

    seeds = {prog.l(BASE + 4)}
    seeds |= {prog.l(BASE + i) for i in range(8, 0x400, 4) if prog.inside(prog.l(BASE + i))}
    seedfile = os.path.join(HERE, 'seeds_m68k.txt')
    if os.path.exists(seedfile):
        seeds |= {int(x.split()[0], 16) for x in open(seedfile) if x.strip() and not x.startswith('#')}
    code = prog.discover(seeds)
    code = {a for a in code if prog.w(a) in ops}

    # the handlers in use, and the ones they call
    used = []
    todo = sorted({ops[prog.w(a)][0] for a in code})
    while todo:
        name = todo.pop()
        if name in used:
            continue
        used.append(name)
        todo += re.findall(r'\bm68k_op_(\w+)\(\)', bodies[name])
    out = [HEADER % {'base': BASE, 'hash': fnv1a(rom), 'count': len(code)}]
    for name in sorted(used):
        out.append('OP g_%s(const uint ir);' % name)
    for name in sorted(used):
        body = re.sub(r'\bm68k_op_(\w+)\(\)', r'g_\1(ir)', bodies[name])
        out.append('OP g_%s(const uint ir)\n{\n%s\n}\n' % (name, body))

    lines = []
    order = sorted(code)
    for i, a in enumerate(order):
        op = prog.w(a)
        name, cycles = ops[op]
        nxt = a + prog.len[a]
        _, falls, targets, _ = prog.flow(a)
        lines.append('L_%06x: /* %s */' % (a, prog.text[a].replace('*/', '* /')))
        lines.append('  REG_PPC = 0x%06x; REG_PC = 0x%06x; m68ki_cpu.ir = 0x%04x;' % (a, a + 2, op))
        lines.append('  g_%s(0x%04x);' % (name, op))
        lines.append('  if ((m68ki_remaining_cycles -= %d) <= 0) goto out;' % cycles)
        for t in targets:
            if t in code and t != nxt:
                lines.append('  if (REG_PC == 0x%06x) goto L_%06x;' % (t, t))
        if falls and nxt in code:
            lines.append('  if (REG_PC != 0x%06x) goto dispatch;' % nxt)
            if i + 1 == len(order) or order[i + 1] != nxt:
                lines.append('  goto L_%06x;' % nxt)
        else:
            lines.append('  goto dispatch;')
    cases = ['  case 0x%06x: goto L_%06x;' % (a, a) for a in order]
    out.append(FOOTER % {'code': '\n'.join(lines), 'cases': '\n'.join(cases)})
    os.makedirs(outdir, exist_ok=True)
    text = '\n'.join(out)
    path = os.path.join(outdir, 'm68k_gen.c')
    with open(path, 'w') as f:
        f.write(text)
    with open(os.path.join(outdir, 'listing.txt'), 'w') as f:
        for a in order:
            f.write('%06x %-14s %s\n' % (a, ops[prog.w(a)][0], prog.text[a]))
    print('68000: %d instructions (%06x-%06x), %d handlers' % (len(code), order[0], order[-1] + prog.len[order[-1]], len(used)))


if __name__ == '__main__':
    main()
