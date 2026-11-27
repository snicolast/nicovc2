#!/usr/bin/env python3
"""Static recompiler for the TGP (Fujitsu MB86234) program of a Model 2A game.

The i960 uploads the TGP program from its own ROM at boot (Virtua Cop 2: 1,778 words at
0x5D480 of the program ROM). This tool translates every word of it into C++ with the fields of
each instruction (ALU operation, addressing modes, registers, branch targets) resolved, as one
function with a label per address:

    python3 tools/recomp_tgp.py data/program.bin build/gen_tgp [offset] [words]

The semantics, case by case, are those of src/runtime/mb86233.cpp (MAME's interpreter), which
stays as the reference and as the fallback for a program that is not this one.
"""
import os
import struct
import sys

TGP_OFFSET, TGP_WORDS = 0x5D480, 1778

ST_MASK = "0x8aau"           # F_ZRD|F_SGD|F_CPD|F_OVD|F_DVZD
SZ_INT = "st = r1 ? (r1 & 0x80000000u ? 0x8u : 0u) : 0x2u;"
SZ_FP = "st = (r1 & 0x7fffffffu) ? (r1 & 0x80000000u ? 0x8u : 0u) : 0x2u;"
UPD = "c.m_st = (c.m_st & ~%s) | st;" % ST_MASK

# alu -> (pre, post_1, post_2); r1, r2 and st are locals of the instruction
ALU = {
    0x01: ("r1 = c.m_d & c.m_a; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x02: ("r1 = c.m_d | c.m_a; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x03: ("r1 = c.m_d ^ c.m_a; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x04: ("r1 = ~c.m_d; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x05: ("r1 = f2u(u2f(c.m_d) - u2f(c.m_a)); " + SZ_FP, "", UPD),
    0x06: ("r1 = f2u(u2f(c.m_d) + u2f(c.m_a)); " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x07: ("r1 = f2u(u2f(c.m_d) - u2f(c.m_a)); " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x08: ("r1 = f2u(u2f(c.m_a) * u2f(c.m_b));", "", "c.m_p = r1;"),
    0x09: ("r1 = f2u(u2f(c.m_d) + u2f(c.m_p)); r2 = f2u(u2f(c.m_a) * u2f(c.m_b)); " + SZ_FP, "", "c.m_d = r1; c.m_p = r2; " + UPD),
    0x0a: ("r1 = f2u(u2f(c.m_d) - u2f(c.m_p)); r2 = f2u(u2f(c.m_a) * u2f(c.m_b)); " + SZ_FP, "", "c.m_d = r1; c.m_p = r2; " + UPD),
    0x0b: ("r1 = c.m_d & 0x7fffffffu; " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x0c: ("r1 = f2u(u2f(c.m_d) + u2f(c.m_p)); " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x0d: ("r1 = c.m_p; r2 = f2u(u2f(c.m_a) * u2f(c.m_b)); " + SZ_FP, "", "c.m_d = r1; c.m_p = r2; " + UPD),
    0x0e: ("r1 = f2u(float(s32(c.m_d))); " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x0f: ("r1 = cfx(c.m_m, c.m_d); " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x10: ("r1 = f2u(u2f(c.m_d) / u2f(c.m_a)); " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x11: ("r1 = c.m_d ? c.m_d ^ 0x80000000u : 0u; " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x13: ("r1 = f2u(u2f(c.m_b) + u2f(c.m_a)); " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x14: ("r1 = f2u(u2f(c.m_b) - u2f(c.m_a)); " + SZ_FP, "", "c.m_d = r1; " + UPD),
    0x16: ("r1 = c.m_d >> c.m_sft; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x17: ("r1 = c.m_d << c.m_sft; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x18: ("r1 = u32(s32(c.m_d) >> c.m_sft); " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x19: ("r1 = u32(s32(c.m_d) << c.m_sft); " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x1a: ("r1 = c.m_d + c.m_a; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
    0x1b: ("r1 = c.m_d - c.m_a; " + SZ_INT, "c.m_d = r1; " + UPD, ""),
}


def sext(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def alu_parts(alu):
    if alu == 0:
        return "", "", ""
    if alu not in ALU:
        return "c.unimpl++;", "", ""
    return ALU[alu]


def ea_pre(n, r):
    b, x = "c.m_b%d" % n, "c.m_x%d" % n
    m = r & 0x180
    if m == 0x000:
        return "u16(0x%x)" % (r & 0x7f)
    if m in (0x080, 0x100):
        return "u16(0x%x + %s + %s)" % (r & 0x7f, b, x)
    return {0x00: "u16(%s + %s)" % (b, x), 0x20: x, 0x40: "u16(%s + (%s & c.m_vsmr))" % (b, x),
            0x60: "u16(%s & c.m_vsmr)" % x}[r & 0x60]


def ea_post(n, r):
    if not r & 0x100:
        return ""
    if not r & 0x080:
        return "c.m_x%d += c.m_i%d;" % (n, n)
    return "c.m_x%d += %d;" % (n, sext(r, 5))


READ_REG = {0x00: "c.m_b0", 0x01: "c.m_b1", 0x02: "c.m_x0", 0x03: "c.m_x1", 0x0c: "c.m_c0", 0x0d: "c.m_c1",
            0x10: "c.m_a", 0x11: "Mb86233::get_exp(c.m_a)", 0x12: "Mb86233::get_mant(c.m_a)",
            0x13: "c.m_b", 0x14: "Mb86233::get_exp(c.m_b)", 0x15: "Mb86233::get_mant(c.m_b)",
            0x19: "c.m_d", 0x1a: "Mb86233::get_exp(c.m_d)", 0x1b: "Mb86233::get_mant(c.m_d)",
            0x1c: "c.m_p", 0x1d: "Mb86233::get_exp(c.m_p)", 0x1e: "Mb86233::get_mant(c.m_p)",
            0x1f: "c.m_sft", 0x34: "c.m_rpc"}


class Gen:
    def __init__(self, words):
        self.words = words
        self.n = len(words)

    def stall(self, a):
        return "if (c.m_stall) { c.m_stall = false; c.m_pc = 0x%x; return true; }" % a

    def read_reg(self, a, r, dst):
        """statements that leave the register in `dst` (u32), with the stall check of a FIFO read"""
        r &= 0x3f
        if 0x20 <= r < 0x30:
            return "%s = c.bus->rf_r(0x%x); %s" % (dst, r & 0x1f, self.stall(a))
        if r in READ_REG:
            return "%s = %s;" % (dst, READ_REG[r])
        return "c.unimpl++; %s = 0;" % dst

    def write_reg(self, r, v):
        r &= 0x3f
        if 0x20 <= r < 0x30:
            return "c.bus->rf_w(0x%x, %s);" % (r & 0x1f, v)
        simple = {0x00: "c.m_b0", 0x01: "c.m_b1", 0x02: "c.m_x0", 0x03: "c.m_x1", 0x05: "c.m_i0", 0x06: "c.m_i1",
                  0x08: "c.m_sp", 0x10: "c.m_a", 0x13: "c.m_b", 0x19: "c.m_d", 0x1c: "c.m_p", 0x1f: "c.m_sft",
                  0x34: "c.m_rpc", 0x3c: "c.m_mask"}
        if r in simple:
            return "%s = %s;" % (simple[r], v)
        if r == 0x0a:
            return "c.m_vsm = (%s) & 7; c.m_vsmr = u16((8 << c.m_vsm) - 1);" % v
        if r in (0x0c, 0x0d):
            n, f = r - 0x0c, ("0x40000000u", "0x80000000u")[r - 0x0c]
            return "c.m_c%d = %s; if (c.m_c%d == 1) c.m_st |= %s; else c.m_st &= ~%s;" % (n, v, n, f, f)
        if r == 0x0f:
            return ""
        parts = {0x11: ("m_a", "set_exp"), 0x12: ("m_a", "set_mant"), 0x14: ("m_b", "set_exp"), 0x15: ("m_b", "set_mant"),
                 0x1a: ("m_d", "set_exp"), 0x1b: ("m_d", "set_mant"), 0x1d: ("m_p", "set_exp"), 0x1e: ("m_p", "set_mant")}
        if r in parts:
            reg, fn = parts[r]
            return "c.%s = Mb86233::%s(c.%s, %s);" % (reg, fn, reg, v)
        return "c.unimpl++;"

    def jump(self, a, target):
        """direct jump; backward ones spend the budget so a program that spins gives control back"""
        if target >= self.n:
            return "c.m_pc = 0x%x; return false;" % target
        if target <= a:
            return "if (--budget < 0) { c.m_pc = 0x%x; return false; } goto L_%03x;" % (target, target)
        return "goto L_%03x;" % target

    def insn(self, a):
        op = self.words[a]
        top = (op >> 26) & 0x3f
        o = []                       # statements
        post2 = ""
        repeats = True               # falls into the repeat check
        if top == 0x00:              # lab
            r1, r2, alu, sub = op & 0x1ff, (op >> 9) & 0x1ff, (op >> 21) & 0x1f, (op >> 18) & 7
            pre, post1, post2 = alu_parts(alu)
            o.append(pre)
            if sub in (0, 1):
                o.append("v = c.data_r(%s); w = c.bus->io_r(%s); %s" % (ea_pre(0, r1), ea_pre(1, r2), self.stall(a)))
            elif sub == 3:
                o.append("v = c.data_r(%s); w = c.data_r(u16(%s + 0x200));" % (ea_pre(0, r1), ea_pre(1, r2)))
            elif sub == 4:
                o.append("v = c.data_r(u16(%s + 0x200)); w = c.data_r(%s);" % (ea_pre(0, r1), ea_pre(1, r2)))
            if sub in (0, 1, 3, 4):
                o += [ea_post(0, r1), ea_post(1, r2), "c.m_a = v; c.m_b = w;"]
            else:
                o.append("c.unimpl += 2;")
            o.append(post1)
        elif top == 0x07:            # ld / mov
            r1, r2, alu, sub = op & 0x1ff, (op >> 9) & 0x1ff, (op >> 21) & 0x1f, (op >> 18) & 7
            pre, post1, post2 = alu_parts(alu)
            o.append(pre)
            mem1 = "{ const u16 ea = u16(%s%s); c.data_w(ea, v); } %s"
            io1 = "{ const u16 ea = %s; c.bus->io_w(ea, v); } %s"
            if sub in (0, 1):        # mov mem, mem (e)
                o += ["v = c.data_r(%s);" % ea_pre(0, r1), ea_post(0, r1), post1, io1 % (ea_pre(1, r2), ea_post(1, r2))]
            elif sub == 2:           # mov mem (e), mem
                o += ["v = c.bus->io_r(%s); %s" % (ea_pre(0, r1), self.stall(a)), ea_post(0, r1), post1,
                      mem1 % (ea_pre(1, r2), "", ea_post(1, r2))]
            elif sub == 3:           # mov mem, mem + 0x200
                o += ["v = c.data_r(%s);" % ea_pre(0, r1), ea_post(0, r1), post1, mem1 % (ea_pre(1, r2), " + 0x200", ea_post(1, r2))]
            elif sub == 4:           # mov mem + 0x200, mem
                o += ["v = c.data_r(u16(%s + 0x200));" % ea_pre(0, r1), ea_post(0, r1), post1, mem1 % (ea_pre(1, r2), "", ea_post(1, r2))]
            elif sub == 5:           # mov mem (o), mem
                o += ["v = c.prog_r(%s);" % ea_pre(0, r1), ea_post(0, r1), post1, mem1 % (ea_pre(1, r2), "", ea_post(1, r2))]
            elif sub == 7:
                k = r2 >> 6
                if k == 0:           # mov reg, mem
                    o += [self.read_reg(a, r2, "v"), post1, mem1 % (ea_pre(1, r1), "", ea_post(1, r1))]
                elif k == 1:         # mov reg, mem (e)
                    o += [self.read_reg(a, r2, "v"), post1, io1 % (ea_pre(1, r1), ea_post(1, r1))]
                elif k == 2:         # mov mem + 0x200, reg
                    o += ["v = c.data_r(u16(%s + 0x200));" % ea_pre(1, r1), ea_post(1, r1), post1, self.write_reg(r2, "v")]
                elif k == 3:         # mov mem, reg
                    o += ["v = c.data_r(%s);" % ea_pre(1, r1), ea_post(1, r1), post1, self.write_reg(r2, "v")]
                elif k == 4:         # mov mem (e), reg
                    o += ["v = c.bus->io_r(%s); %s" % (ea_pre(1, r1), self.stall(a)), ea_post(1, r1), post1, self.write_reg(r2, "v")]
                elif k == 5:         # mov mem (o), reg
                    o += ["v = c.prog_r(%s);" % ea_pre(0, r1), ea_post(0, r1), post1, self.write_reg(r2, "v")]
                elif k == 6:         # mov reg, reg
                    o += [self.read_reg(a, r1, "v"), post1, self.write_reg(r2, "v")]
                else:
                    o += [post1, "c.unimpl++;"]
            else:
                o += [post1, "c.unimpl++;"]
        elif top == 0x0d:            # stm / clm
            o.append("c.m_m = u16(0x%xu);" % (op & 0xffff) if (op >> 17) & 7 == 5 else "c.unimpl++;")
        elif top == 0x0e:            # lipl / lia / lib / lid
            k = (op >> 24) & 3
            if k == 0:
                o.append("c.m_p = (c.m_p & 0xff000000u) | 0x%xu;" % (op & 0xffffff))
            else:
                o.append("c.m_%s = u32(%d);" % ("?abd"[k], sext(op, 24)))
        elif top == 0x0f:            # rep / clr0 / clr1 / set
            alu, sub = (op >> 20) & 0x1f, (op >> 17) & 7
            pre, post1, _ = alu_parts(alu)
            o.append(pre)
            if sub == 0:
                o += [s for bit, s in ((4, "c.m_a = 0;"), (8, "c.m_b = 0;"), (16, "c.m_d = 0;")) if op & bit]
                o.append(post1)
            elif sub == 2:           # rep: the next instruction runs that many times
                if op & 0x8000:
                    o += [self.read_reg(a, op, "v"), "c.m_r = u8(v);"]
                else:
                    o.append("c.m_r = 0x%x;" % (op & 0xff))
                repeats = False
            elif sub in (1, 3):
                o.append(post1)
            else:
                o += ["c.unimpl++;", post1]
        elif 0x10 <= top <= 0x1f:    # ldi
            o.append(self.write_reg(op >> 24, "u32(%d)" % sext(op, 24)))
        elif top in (0x2f, 0x3f):    # conditional branches of every kind
            cond, sub, data = (op >> 20) & 0x1f, (op >> 17) & 7, op & 0xffff
            conds = {0x00: "(c.m_st & 0x2u) != 0", 0x01: "!(c.m_st & 0x8u)", 0x02: "(c.m_st & 0xau) != 0",
                     0x0a: "c.m_gpio0", 0x0b: "c.m_gpio1", 0x0c: "c.m_gpio2",
                     0x10: "!(c.m_st & 0x40000000u)", 0x11: "!(c.m_st & 0x80000000u)", 0x12: "c.m_gpio3", 0x16: "true"}
            if cond in conds:
                o.append("t = %s;" % conds[cond])
            else:
                o.append("c.unimpl++; t = false;")
            if op & 0x40000000:
                o.append("t = !t;")
            count = ""
            if sub < 2 and cond in (0x10, 0x11):
                n, f = cond - 0x10, ("0x40000000u", "0x80000000u")[cond - 0x10]
                count = "if (c.m_c%d != 1) { c.m_c%d--; if (c.m_c%d == 1) c.m_st |= %s; }" % (n, n, n, f)
            mem = "v = c.data_r(%s); %s" % (ea_pre(0, op & 0x1ff), ea_post(0, op & 0x1ff))
            if sub == 0:             # brif #adr
                o += [count, "if (t) { %s }" % self.jump(a, data)]
            elif sub == 1:           # brul reg / adr
                get = self.read_reg(a, op, "v") if op & 0x4000 else mem
                o += ["if (t) { %s }" % get, count, "if (t) { c.m_pc = u16(v); goto dispatch; }"]
            elif sub == 2:           # bsif #adr
                o.append("if (t) { c.m_pc = 0x%x; c.pcs_push(); %s }" % (a + 1, self.jump(a, data)))
            elif sub == 3:           # bsul reg / adr
                get = self.read_reg(a, op, "v") if op & 0x4000 else mem
                o.append("if (t) { %s c.m_pc = 0x%x; c.pcs_push(); c.m_pc = u16(v); goto dispatch; }" % (get, a + 1))
            elif sub == 5:           # rtif
                o.append("if (t) { c.pcs_pop(); goto dispatch; }")
            elif sub == 6:           # ldif adr, rn
                o.append("if (t) { %s %s }" % (mem, self.write_reg(op >> 9, "v")))
            else:
                o.append("if (t) c.unimpl++;")
            if a > 0 and self.is_rep(a - 1) and sub != 6:
                raise SystemExit("0x%03x: a branch under rep is not supported" % a)
        else:
            o.append("c.unimpl++;")
        o.append(post2)
        if a > 0 and self.is_rep(a - 1) and repeats:
            o.append("if (c.m_r != 1) { c.m_r--; goto L_%03x; }" % a)
        return " ".join(s for s in o if s)

    def is_rep(self, a):
        op = self.words[a]
        return (op >> 26) & 0x3f == 0x0f and (op >> 17) & 7 == 2


def main():
    src, outdir = sys.argv[1], sys.argv[2]
    offset = int(sys.argv[3], 0) if len(sys.argv) > 3 else TGP_OFFSET
    count = int(sys.argv[4], 0) if len(sys.argv) > 4 else TGP_WORDS
    rom = open(src, "rb").read()
    words = list(struct.unpack_from("<%dI" % count, rom, offset))
    g = Gen(words)
    out = ["// Generated by tools/recomp_tgp.py from the TGP program in the game's ROM. Do not edit.",
           '#include "tgp_native.h"', "#include <cmath>", "#include <cstring>", "",
           "using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using s32 = int32_t;",
           "static inline float u2f(u32 v) { float f; std::memcpy(&f, &v, 4); return f; }",
           "static inline u32 f2u(float f) { u32 v; std::memcpy(&v, &f, 4); return v; }",
           "static inline u32 cfx(u16 m, u32 d)",
           "{",
           "  switch ((m >> 1) & 3)",
           "  {",
           "  case 0: return u32(s32(roundf(u2f(d))));",
           "  case 1: return u32(s32(ceilf(u2f(d))));",
           "  case 2: return u32(s32(floorf(u2f(d))));",
           "  default: return u32(s32(u2f(d)));",
           "  }",
           "}", "",
           "static const uint32_t tgp_words[%d] = {" % count]
    for i in range(0, count, 8):
        out.append("  " + " ".join("0x%08x," % w for w in words[i:i + 8]))
    out += ["};", "",
            "// true: waiting on the input FIFO. false: left the translated program or used up its budget",
            "// of backward jumps; c.m_pc says where the interpreter must go on.",
            "static bool tgp_run(Mb86233 &c)",
            "{",
            "  u32 v = 0, w = 0, r1 = 0, r2 = 0, st = 0;",
            "  bool t = false;",
            "  int budget = 1 << 20;",
            "  (void)w; (void)r2;",
            "dispatch:",
            "  switch (c.m_pc)",
            "  {"]
    for a in range(count):
        out.append("  case 0x%03x: goto L_%03x;" % (a, a))
    out += ["  default: return false;", "  }"]
    for a in range(count):
        out.append("L_%03x: c.executed++; %s  // %08x" % (a, g.insn(a), words[a]))
    out += ["  c.m_pc = 0x%x;" % count, "  return false;", "}", "",
            "const TgpNative tgp_native = {tgp_words, %d, tgp_run};" % count, ""]
    os.makedirs(outdir, exist_ok=True)
    path = os.path.join(outdir, "tgp_gen.cpp")
    text = "\n".join(out)
    if not os.path.exists(path) or open(path).read() != text:
        open(path, "w").write(text)
    print("TGP: %d instructions translated to %s" % (count, path))


if __name__ == "__main__":
    main()
