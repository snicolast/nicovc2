"""Intel i960 (KA/KB) instruction decoder for the Virtua Cop 2 recompiler.

The opcode tables come from MAME's src/devices/cpu/i960/i960dis.cpp
(license: BSD-3-Clause, copyright-holders: Farfetch'd, R. Belmont), converted
to Python. The operand rendering follows the same file; the flow
classification (calls, branches, block ends) is ours.

Usage: python tools/i960.py data/program.bin [address] [count]
"""
import struct
import sys
from dataclasses import dataclass, field

# op (bits 31-24) -> (mnemonic, format, operands). format: 1 CTRL, 2 COBR, 3 MEM, 4 REG
PRIMARY = {
    0x08: ('b', 1, 1),
    0x09: ('call', 1, 1),
    0x0A: ('ret', 1, 0),
    0x0B: ('bal', 1, 1),
    0x10: ('bno', 1, 1),
    0x11: ('bg', 1, 1),
    0x12: ('be', 1, 1),
    0x13: ('bge', 1, 1),
    0x14: ('bl', 1, 1),
    0x15: ('bne', 1, 1),
    0x16: ('ble', 1, 1),
    0x17: ('bo', 1, 1),
    0x18: ('faultno', 1, 0),
    0x19: ('faultg', 1, 0),
    0x1A: ('faulte', 1, 0),
    0x1B: ('faultge', 1, 0),
    0x1C: ('faultl', 1, 0),
    0x1D: ('faultne', 1, 0),
    0x1E: ('faultle', 1, 0),
    0x1F: ('faulto', 1, 0),
    0x20: ('testno', 2, 1),
    0x21: ('testg', 2, 1),
    0x22: ('teste', 2, 1),
    0x23: ('testge', 2, 1),
    0x24: ('testl', 2, 1),
    0x25: ('testne', 2, 1),
    0x26: ('testle', 2, 1),
    0x27: ('testo', 2, 1),
    0x30: ('bbc', 2, 3),
    0x31: ('cmpobg', 2, 3),
    0x32: ('cmpobe', 2, 3),
    0x33: ('cmpobge', 2, 3),
    0x34: ('cmpobl', 2, 3),
    0x35: ('cmpobne', 2, 3),
    0x36: ('cmpoble', 2, 3),
    0x37: ('bbs', 2, 3),
    0x38: ('cmpibno', 2, 3),
    0x39: ('cmpibg', 2, 3),
    0x3A: ('cmpibe', 2, 3),
    0x3B: ('cmpibge', 2, 3),
    0x3C: ('cmpibl', 2, 3),
    0x3D: ('cmpibne', 2, 3),
    0x3E: ('cmpible', 2, 3),
    0x3F: ('cmpibo', 2, 3),
    0x80: ('ldob', 3, 2),
    0x82: ('stob', 3, -2),
    0x84: ('bx', 3, 1),
    0x85: ('balx', 3, 2),
    0x86: ('callx', 3, 1),
    0x88: ('ldos', 3, 2),
    0x8A: ('stos', 3, -2),
    0x8C: ('lda', 3, 2),
    0x90: ('ld', 3, 2),
    0x92: ('st', 3, -2),
    0x98: ('ldl', 3, 2),
    0x9A: ('stl', 3, -2),
    0xA0: ('ldt', 3, 2),
    0xA2: ('stt', 3, -2),
    0xAD: ('dcinva', 3, 1),
    0xB0: ('ldq', 3, 2),
    0xB2: ('stq', 3, -2),
    0xC0: ('ldib', 3, 2),
    0xC2: ('stib', 3, -2),
    0xC8: ('ldis', 3, 2),
    0xCA: ('stis', 3, -2),
}
REG_GROUPS = {0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F, 0x60, 0x61, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6C, 0x6D, 0x6E, 0x70, 0x74, 0x78, 0x79, 0x7A, 0x7B, 0x7C, 0x7D, 0x7E, 0x7F}
# REG op ((w >> 20) & 0xFF0 | (w >> 7) & 0xF) -> (mnemonic, operand style)
REG = {
    0x580: ('notbit', -3),
    0x581: ('and', -3),
    0x582: ('andnot', -3),
    0x583: ('setbit', -3),
    0x584: ('notand', -3),
    0x586: ('xor', -3),
    0x587: ('or', -3),
    0x588: ('nor', -3),
    0x589: ('xnor', -3),
    0x58A: ('not', -2),
    0x58B: ('ornot', -3),
    0x58C: ('clrbit', -3),
    0x58D: ('notor', -3),
    0x58E: ('nand', -3),
    0x58F: ('alterbit', -3),
    0x590: ('addo', -3),
    0x591: ('addi', -3),
    0x592: ('subo', -3),
    0x593: ('subi', -3),
    0x594: ('cmpob', 2),
    0x595: ('cmpib', 2),
    0x596: ('cmpos', 2),
    0x597: ('cmpis', 2),
    0x598: ('shro', -3),
    0x59A: ('shrdi', -3),
    0x59B: ('shri', -3),
    0x59C: ('shlo', -3),
    0x59D: ('rotate', -3),
    0x59E: ('shli', -3),
    0x5A0: ('cmpo', 2),
    0x5A1: ('cmpi', 2),
    0x5A2: ('concmpo', 2),
    0x5A3: ('concmpi', 2),
    0x5A4: ('cmpinco', -3),
    0x5A5: ('cmpinci', -3),
    0x5A6: ('cmpdeco', -3),
    0x5A7: ('cmpdeci', -3),
    0x5AC: ('scanbyte', 2),
    0x5AD: ('bswap', -2),
    0x5AE: ('chkbit', 2),
    0x5B0: ('addc', -3),
    0x5B2: ('subc', -3),
    0x5B4: ('intdis', 0),
    0x5B5: ('inten', 0),
    0x5CC: ('mov', -2),
    0x5D8: ('eshro', -3),
    0x5DC: ('movl', -2),
    0x5EC: ('movt', -2),
    0x5FC: ('movq', -2),
    0x600: ('synmov', 2),
    0x601: ('synmovl', 2),
    0x602: ('synmovq', 2),
    0x603: ('cmpstr', 3),
    0x604: ('movqstr', -3),
    0x605: ('movstr', -3),
    0x610: ('atmod', 33),
    0x612: ('atadd', 33),
    0x613: ('inspacc', -2),
    0x614: ('ldphy', -2),
    0x615: ('synld', -2),
    0x617: ('fill', 3),
    0x630: ('sdma', 3),
    0x631: ('udma', 0),
    0x640: ('spanbit', -2),
    0x641: ('scanbit', -2),
    0x642: ('daddc', -3),
    0x643: ('dsubc', -3),
    0x644: ('dmovt', -2),
    0x645: ('modac', 3),
    0x650: ('modify', 33),
    0x651: ('extract', 33),
    0x654: ('modtc', 33),
    0x655: ('modpc', 33),
    0x656: ('receive', -2),
    0x658: ('intctl', -2),
    0x659: ('sysctl', 33),
    0x65B: ('icctl', 33),
    0x65C: ('dcctl', 33),
    0x65D: ('halt', 0),
    0x660: ('calls', 1),
    0x662: ('send', -3),
    0x663: ('sendserv', 1),
    0x664: ('resumprcs', 1),
    0x665: ('schedprcs', 1),
    0x666: ('saveprcs', 0),
    0x668: ('condwait', 1),
    0x669: ('wait', 1),
    0x66A: ('signal', 1),
    0x66B: ('mark', 0),
    0x66C: ('fmark', 0),
    0x66D: ('flushreg', 0),
    0x66F: ('syncf', 0),
    0x670: ('emul', -3),
    0x671: ('ediv', -3),
    0x674: ('cvtir', -20),
    0x675: ('cvtilr', -20),
    0x676: ('scalerl', -30),
    0x677: ('scaler', -30),
    0x680: ('atanr', -30),
    0x681: ('logepr', -30),
    0x682: ('logr', -30),
    0x683: ('remr', -30),
    0x684: ('cmpor', 20),
    0x685: ('cmpr', 20),
    0x688: ('sqrtr', -20),
    0x689: ('expr', -20),
    0x68A: ('logbnr', -20),
    0x68B: ('roundr', -20),
    0x68C: ('sinr', -20),
    0x68D: ('cosr', -20),
    0x68E: ('tanr', -20),
    0x68F: ('classr', 10),
    0x690: ('atanrl', -30),
    0x691: ('logeprl', -30),
    0x692: ('logrl', -30),
    0x693: ('remrl', -30),
    0x694: ('cmporl', 20),
    0x695: ('cmprl', 20),
    0x698: ('sqrtrl', -20),
    0x699: ('exprl', -20),
    0x69A: ('logbnrl', -20),
    0x69B: ('roundrl', -20),
    0x69C: ('sinrl', -20),
    0x69D: ('cosrl', -20),
    0x69E: ('tanrl', -20),
    0x69F: ('classrl', 10),
    0x6C0: ('cvtri', -20),
    0x6C1: ('cvtril', -20),
    0x6C2: ('cvtzri', -20),
    0x6C3: ('cvtzril', -20),
    0x6C9: ('movr', -20),
    0x6D9: ('movrl', -20),
    0x6E1: ('movre', -20),
    0x6E2: ('cpysre', -30),
    0x6E3: ('cpyrsre', -30),
    0x6E9: ('movre', -20),
    0x701: ('mulo', -3),
    0x708: ('remo', -3),
    0x70B: ('divo', -3),
    0x741: ('muli', -3),
    0x748: ('remi', -3),
    0x749: ('modi', -3),
    0x74B: ('divi', -3),
    0x780: ('addono', -3),
    0x781: ('addino', -3),
    0x782: ('subono', -3),
    0x783: ('subino', -3),
    0x784: ('selno', -3),
    0x78B: ('divr', -30),
    0x78C: ('mulr', -30),
    0x78D: ('subr', -30),
    0x78F: ('addr', -30),
    0x790: ('addog', -3),
    0x791: ('addig', -3),
    0x792: ('subog', -3),
    0x793: ('subig', -3),
    0x794: ('selg', -3),
    0x79B: ('divrl', -30),
    0x79C: ('mulrl', -30),
    0x79D: ('subrl', -30),
    0x79F: ('addrl', -30),
    0x7A0: ('addoe', -3),
    0x7A1: ('addie', -3),
    0x7A2: ('suboe', -3),
    0x7A3: ('subie', -3),
    0x7A4: ('sele', -3),
    0x7B0: ('addoge', -3),
    0x7B1: ('addige', -3),
    0x7B2: ('suboge', -3),
    0x7B3: ('subige', -3),
    0x7B4: ('selge', -3),
    0x7C0: ('addol', -3),
    0x7C1: ('addil', -3),
    0x7C2: ('subol', -3),
    0x7C3: ('subil', -3),
    0x7C4: ('sell', -3),
    0x7D0: ('addone', -3),
    0x7D1: ('addine', -3),
    0x7D2: ('subone', -3),
    0x7D3: ('subine', -3),
    0x7D4: ('selne', -3),
    0x7E0: ('addole', -3),
    0x7E1: ('addile', -3),
    0x7E2: ('subole', -3),
    0x7E3: ('subile', -3),
    0x7E4: ('selle', -3),
    0x7F0: ('addoo', -3),
    0x7F1: ('addio', -3),
    0x7F2: ('suboo', -3),
    0x7F3: ('subio', -3),
    0x7F4: ('selo', -3),
}

REGNAMES = ["pfp", "sp", "rip", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11",
            "r12", "r13", "r14", "r15", "g0", "g1", "g2", "g3", "g4", "g5", "g6", "g7",
            "g8", "g9", "g10", "g11", "g12", "g13", "g14", "fp"]
FPRNAMES = ["fp0", "fp1", "fp2", "fp3"] + ["?"] * 12 + ["+0.0", "?", "?", "?", "?", "?", "+1.0"] + ["?"] * 9

COND_BRANCH = {"bno", "bg", "be", "bge", "bl", "bne", "ble", "bo"}


@dataclass
class Insn:
    addr: int
    word: int
    mnem: str | None              # None: not a valid instruction
    ops: list = field(default_factory=list)
    f: dict = field(default_factory=dict)   # raw fields for the code generator
    size: int = 4                 # 8 for MEMB forms with a displacement word
    target: int | None = None     # static branch/call destination
    call: bool = False            # call, bal, callx, balx, calls
    cond: bool = False            # conditional branch
    ends: bool = False            # execution does not fall through (b, ret, bx)
    indirect: bool = False        # destination computed at run time

    def text(self):
        if self.mnem is None:
            return ".word 0x%08x" % self.word
        s = "%-9s%s" % (self.mnem, ", ".join(self.ops))
        return s


def sext(v, bits):
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def _scaled(reg, scale):
    return REGNAMES[reg] + ("" if scale == 0 else "*%d" % (1 << scale))


class Decoder:
    def __init__(self, image, base=0):
        self.img = image
        self.base = base

    def r32(self, a):
        o = a - self.base
        if o < 0 or o + 4 > len(self.img):
            return None
        return struct.unpack_from("<I", self.img, o)[0]

    def decode(self, ip):
        w = self.r32(ip)
        if w is None:
            return Insn(ip, 0, None)
        op = w >> 24
        if op in REG_GROUPS:
            return self._reg(ip, w)
        e = PRIMARY.get(op)
        if e is None:
            return Insn(ip, w, None)
        mnem, fmt, cnt = e
        if fmt == 1:
            return self._ctrl(ip, w, mnem, cnt)
        if fmt == 2:
            return self._cobr(ip, w, mnem, cnt)
        return self._mem(ip, w, mnem, cnt)

    def _ctrl(self, ip, w, mnem, cnt):
        if w & 1:
            return Insn(ip, w, None)
        i = Insn(ip, w, mnem, f={"op": w >> 24})
        if cnt == 1:
            i.target = (ip + sext(w & 0x00FFFFFC, 24)) & 0xFFFFFFFF
            i.ops = ["0x%x" % i.target]
        i.call = mnem in ("call", "bal")
        i.cond = mnem in COND_BRANCH
        i.ends = mnem in ("b", "ret")
        return i

    def _cobr(self, ip, w, mnem, cnt):
        src1, src2, m1, s2 = (w >> 19) & 31, (w >> 14) & 31, (w >> 13) & 1, w & 1
        i = Insn(ip, w, mnem, f={"op": w >> 24, "src1": src1, "src2": src2, "m1": m1, "s2": s2})
        if cnt == 1:                       # test*: sets a register from the condition codes
            i.ops = [REGNAMES[src1]]
            return i
        i.target = (ip + sext(w & 0x1FFC, 13)) & 0xFFFFFFFF
        i.ops = [str(src1) if m1 else REGNAMES[src1], "sf%d" % src2 if s2 else REGNAMES[src2],
                 "0x%x" % i.target]
        i.cond = True
        return i

    def _mem(self, ip, w, mnem, cnt):
        srcdst, abase = (w >> 19) & 31, (w >> 14) & 31
        f = {"op": w >> 24, "srcdst": srcdst, "abase": abase}
        size, static = 4, None
        if not (w >> 12) & 1:              # MEMA
            off, mode = w & 0xFFF, (w >> 13) & 1
            f.update(mema=True, mode=mode, disp=off)
            if mode == 0:
                efa, static = "0x%x" % off, off
            else:
                efa = "0x%x(%s)" % (off, REGNAMES[abase])
        else:                              # MEMB
            mode, scale, index = (w >> 10) & 15, (w >> 7) & 7, w & 31
            if (w & 0x60) or scale > 4:
                return Insn(ip, w, None)
            disp = 0
            if mode == 5 or mode >= 12:
                disp = self.r32(ip + 4)
                if disp is None:
                    return Insn(ip, w, None)
                size = 8
            f.update(mema=False, mode=mode, scale=scale, index=index, disp=disp)
            if mode == 4:
                efa = "(%s)" % REGNAMES[abase]
            elif mode == 5:
                static = (ip + 8 + disp) & 0xFFFFFFFF
                efa = "0x%x(ip)" % static
            elif mode == 7:
                efa = "(%s)[%s]" % (REGNAMES[abase], _scaled(index, scale))
            elif mode == 12:
                efa, static = "0x%x" % disp, disp
            elif mode == 13:
                efa = "0x%x(%s)" % (disp, REGNAMES[abase])
            elif mode == 14:
                efa = "0x%x[%s]" % (disp, _scaled(index, scale))
            elif mode == 15:
                efa = "0x%x(%s)[%s]" % (disp, REGNAMES[abase], _scaled(index, scale))
            else:
                return Insn(ip, w, None)
        if cnt == 1:
            ops = [efa]
        elif cnt == 2:
            ops = [efa, REGNAMES[srcdst]]
        else:
            ops = [REGNAMES[srcdst], efa]
        i = Insn(ip, w, mnem, ops, f, size)
        if mnem in ("bx", "balx", "callx"):
            i.call = mnem != "bx"
            i.ends = mnem == "bx"
            if static is not None:
                i.target = static
            else:
                i.indirect = True
        return i

    def _reg(self, ip, w):
        op = ((w >> 20) & 0xFF0) | ((w >> 7) & 0xF)
        e = REG.get(op)
        if e is None:
            return Insn(ip, w, None)
        mnem, style = e
        srcdst, src2, src1 = (w >> 19) & 31, (w >> 14) & 31, w & 31
        m3, m2, m1, s2, s1 = (w >> 13) & 1, (w >> 12) & 1, (w >> 11) & 1, (w >> 6) & 1, (w >> 5) & 1
        f = {"op": op, "srcdst": srcdst, "src1": src1, "src2": src2,
             "m1": m1, "m2": m2, "m3": m3, "s1": s1, "s2": s2}
        fp = abs(style) in (10, 20, 30)
        if not fp and (s1 and m1 or s2 and m2):
            return Insn(ip, w, None)

        def opnd(r, s, m):
            if fp:
                return FPRNAMES[r] if m else REGNAMES[r]
            return "sf%d" % r if s else (str(r) if m else REGNAMES[r])

        o1, o2 = opnd(src1, s1, m1), opnd(src2, s2, m2)
        dst = REGNAMES[srcdst]
        if fp:
            dst = FPRNAMES[srcdst] if m3 else dst
        elif m3:
            dst = "sf%d" % srcdst
        ops = {0: [], 1: [o1], -1: [dst], 2: [o1, o2], -2: [o1, dst], 3: [o1, o2, dst], -3: [o1, o2, dst],
               33: [o1, o2, dst], 10: [o1], 20: [o1, o2], -20: [o1, dst], -30: [o1, o2, dst]}.get(style)
        if ops is None:
            return Insn(ip, w, None)
        i = Insn(ip, w, mnem, ops, f)
        if mnem == "calls":
            i.call = True
            i.indirect = not m1           # literal: a fixed system procedure
        return i


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    img = open(sys.argv[1], "rb").read()
    ip = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x860
    n = int(sys.argv[3], 0) if len(sys.argv) > 3 else 32
    d = Decoder(img)
    for _ in range(n):
        i = d.decode(ip)
        print("%08x  %08x  %s" % (ip, i.word, i.text()))
        ip += i.size


if __name__ == "__main__":
    main()
