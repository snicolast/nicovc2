"""Finds the reachable i960 code of Virtua Cop 2 and its functions.

Seeds come from the hardware, not from guesses (MAME i960.cpp, device_reset,
take_interrupt and the calls opcode):
  - reset: the initial memory image at address 0 holds SAT (+0), PRCB (+4) and
    the first instruction (+12);
  - interrupts: PRCB+20 points at the interrupt table, vector v at +36+(v-8)*4;
  - system calls: SAT+152 points at the system procedure table, entry n at +48+n*4.
From there every static branch and call is followed (recursive descent).

Writes out/listing.asm, out/functions.txt and out/report.txt.

Usage: python tools/analyze.py [data/program.bin] [out]
"""
import os
import sys
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from i960 import Decoder  # noqa: E402

PROGRAM_SIZE = 0x200000

# Address map (MAME model2.cpp, model2_base_mem and model2a_crx_mem)
REGIONS = [
    (0x00000000, 0x001FFFFF, "program ROM"),
    (0x00200000, 0x0023FFFF, "RAM (2A-CRX)"),
    (0x00500000, 0x005FFFFF, "work RAM"),
    (0x00800000, 0x00803FFF, "geometry (TGP) port"),
    (0x00900000, 0x0097FFFF, "buffer RAM"),
    (0x00980000, 0x0098003F, "copro/video control"),
    (0x00E00000, 0x00E00037, "CPU control"),
    (0x00E80000, 0x00E80007, "IRQ request/enable"),
    (0x00F00000, 0x00F0000F, "timers"),
    (0x01000000, 0x011FFFFF, "tilemaps (System 24)"),
    (0x01800000, 0x0181FFFF, "palette / colour tables"),
    (0x01A00000, 0x01A1FFFF, "comm board"),
    (0x01C00000, 0x01C8FFFF, "I/O, UART"),
    (0x01D00000, 0x01D03FFF, "backup SRAM"),
    (0x02000000, 0x03FFFFFF, "data ROM"),
]


def region_of(a):
    for lo, hi, name in REGIONS:
        if lo <= a <= hi:
            return name
    return None


def seeds(d):
    sat, prcb, start = d.r32(0), d.r32(4), d.r32(12)
    out = {start: "reset"}
    int_tab = d.r32(prcb + 20)
    for v in range(8, 256):
        h = d.r32(int_tab + 36 + (v - 8) * 4)
        if h and h < PROGRAM_SIZE:
            out.setdefault(h, "interrupt %d" % v)
    sysproc = d.r32(sat + 152)
    for n in range(260):
        e = d.r32(sysproc + 48 + n * 4)
        if e and (e & 3) == 0 and e < PROGRAM_SIZE:
            out.setdefault(e, "system call %d" % n)
    return out, dict(sat=sat, prcb=prcb, start=start, int_tab=int_tab, sysproc=sysproc)


# Routines called with `balx X, r14` that read a text string placed right after
# the call and return past it: they skip words until one whose top byte is 0
# (0x43d0: loop at 0x43fc-0x4408, `cmpobl 0xffffff, g0` then `bx (r14)`). Several
# entries (0x4368, 0x436c, ...) convert a number first and then branch into that tail.
INLINE_TEXT_TAIL = 0x43D4
INLINE_TEXT = {0x43D0, 0x43EC}


def is_inline_text(d, target, steps=12):
    if target in INLINE_TEXT:
        return True
    a = target
    for _ in range(steps):
        if a == INLINE_TEXT_TAIL:
            INLINE_TEXT.add(target)
            return True
        i = d.decode(a)
        if i.mnem is None or (i.ends and i.mnem != "b"):
            return False
        a = i.target if i.mnem == "b" else a + i.size
    return False


def is_inline_cstring(d, target, steps=4):
    """Routines reached with `bal X` (link in g14) that read a NUL-terminated byte string
    at g14 and return to the next word boundary (0x79c0, 0x7a70, 0x7adc: `ldob (g14)`, ...,
    then g14 += -g14 & 3; bx (g14))."""
    a = target
    for _ in range(steps):
        i = d.decode(a)
        if i.mnem is None:
            return False
        if i.mnem == "ldob" and i.f.get("mode") == 4 and i.f.get("abase") == 30:
            return True
        if i.mnem == "b":
            a = i.target
            continue
        if i.ends:
            return False
        a += i.size
    return False


def inline_data_end(d, target, ip):
    """Where execution resumes after a bal/balx to `target` placed at ip - size, or None
    when the callee takes no inline data."""
    if is_inline_text(d, target):
        return skip_inline_text(d, ip)
    if is_inline_cstring(d, target):
        while d.r32(ip & ~3) is not None and (d.r32(ip & ~3) >> (8 * (ip & 3))) & 0xFF:
            ip += 1
        return (ip + 1 + 3) & ~3
    return None


def skip_inline_text(d, ip):
    while True:
        w = d.r32(ip)
        ip += 4
        if w is None or w >> 24 == 0:
            return ip


CONTINUATIONS = set()   # code addresses loaded into g14 by hand (filled by discover)

IAC_PORT = 0xFF000010   # synmovq to this address sends an IAC message (MAME i960.cpp, send_iac)
NO_DEST = {"st", "stob", "stos", "stl", "stt", "stq", "stib", "stis", "cmpo", "cmpi", "cmpob", "cmpib",
           "cmpos", "cmpis", "concmpo", "concmpi", "chkbit", "scanbyte", "synmov", "synmovl", "synmovq",
           "b", "call", "ret", "bx", "callx", "calls", "mark", "fmark", "flushreg", "syncf"}


def discover(d, roots):
    """Recursive descent with constant tracking inside each straight run, so that
    `lda X, gN` followed by `callx (gN)` or an IAC reinit message is followed too.
    Returns {addr: Insn}, the function entry points and the extra seeds found."""
    insns, funcs, extra, tables = {}, set(roots), {}, {}
    work = list(roots)
    while work:
        ip = work.pop()
        consts = {}
        while ip not in insns and 0 <= ip < PROGRAM_SIZE:
            i = d.decode(ip)
            insns[ip] = i
            if i.mnem is None:
                break
            dest = i.f.get("srcdst")
            if i.indirect and i.mnem in ("callx", "balx", "bx") and i.f.get("mode") in (4, 13) \
                    and i.f["abase"] in consts:
                c = consts[i.f["abase"]]
                if isinstance(c, tuple):                 # pointer read from a table: follow every entry
                    entries = table_entries(d, c[1])
                    tables[ip] = (c[1], entries)
                    for e in entries:
                        if i.call:
                            funcs.add(e)
                        work.append(e)
                elif not (i.mnem == "bx" and c in CONTINUATIONS):
                    i.target = (c + i.f.get("disp", 0)) & 0xFFFFFFFF
                    i.indirect = False
                # else `bx (gN)` back to a return address set by hand (lda X, g14): a leaf can also
                # be entered past that lda by a bal (0x535f8, as the test menu is left), so the
                # target stays computed (the generator's switch, else back to the bal caller)
            if i.mnem == "synmovq" and consts.get(i.f["src1"]) == IAC_PORT:
                msg = consts.get(i.f["src2"])
                if msg is not None and (d.r32(msg) or 0) >> 24 == 0x93:      # reinitialise
                    new_ip = d.r32(msg + 12)
                    extra[new_ip] = "IAC reinit (PRCB 0x%x)" % d.r32(msg + 8)
                    funcs.add(new_ip)
                    work.append(new_ip)
            if i.target is not None and i.target < PROGRAM_SIZE:
                if i.call:
                    funcs.add(i.target)
                work.append(i.target)
            if i.call:
                consts = {}                              # the callee may change globals
            elif i.mnem == "lda" and i.f.get("mode") in (0, 5, 12):
                consts[dest] = i.f["disp"] if i.f["mode"] != 5 else (ip + 8 + i.f["disp"]) & 0xFFFFFFFF
                if dest == 30 and consts[dest] < PROGRAM_SIZE and d.decode(consts[dest]).mnem:
                    # a return address set by hand (lda X, g14, then into a bal-style leaf)
                    CONTINUATIONS.add(consts[dest])
                    work.append(consts[dest])
            elif i.mnem == "ld" and i.f.get("mode") == 14 and i.f.get("scale") == 2:
                consts[dest] = ("table", i.f["disp"])     # ld TABLE[gN*4], dest
            elif i.mnem == "mov" and i.f.get("m1") and not i.f.get("s1"):
                consts[dest] = i.f["src1"]
            elif i.mnem == "mov" and not i.f.get("s1") and i.f["src1"] in consts:
                consts[dest] = consts[i.f["src1"]]
            elif dest is not None and i.mnem not in NO_DEST:
                consts.pop(dest, None)
            if i.ends:
                break
            ip += i.size
            if i.mnem in ("bal", "balx") and i.target is not None:
                ip = inline_data_end(d, i.target, ip) or ip
    return insns, funcs, extra, tables


def table_entries(d, base, limit=512):
    """Entries of a code pointer table: stops at the first word that is not an
    aligned address inside the program whose first instruction decodes."""
    out = []
    for n in range(limit):
        e = d.r32(base + 4 * n)
        if e is None or e == 0 or e & 3 or e >= CODE_END or d.decode(e).mnem is None:
            break
        out.append(e)
    return out


# The game keeps code pointers in data (object tables in ROM, handlers stored in RAM:
# 0x36bc calls through the task list at 0x510000). Words that point into the code area at
# an address that follows a ret/b/bx and decodes cleanly are taken as function starts.
CODE_END = 0x5D480          # the TGP program and the data tables follow (fn 0x1160 uploads 0x5d480-0x5f048)
SEEDS_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "seeds.txt")


GAPS_AFTER_DATA = False


def plausible_code(d, a, n=24):
    for _ in range(n):
        i = d.decode(a)
        if i.mnem is None:
            return False
        if i.ends:
            return True
        a += i.size
    return True


def after_flow_end(d, a):
    if d.r32(a - 4) == 0x0A000000:                       # ret
        return True
    p = d.decode(a - 4)
    if p.mnem in ("b", "bx") and p.size == 4:
        return True
    p = d.decode(a - 8)
    return p.mnem is not None and p.size == 8 and p.ends


def after_data(d, a):
    """The word before `a` is not an instruction, nor the constant word of one (code that
    follows a table in the code area, like the task handlers at 0xbaa8 and 0xd71c)."""
    if d.decode(a - 4).mnem is not None:
        return False
    p = d.decode(a - 8)
    return not (p.mnem is not None and p.size == 8)


def covered_words(insns):
    out = set()
    for a, i in insns.items():
        if i.mnem:
            out.update(range(a, a + i.size, 4))
    return out


def pointer_seeds(d, insns, roots, banned=()):
    """Pointers are taken from the data area, from `lda` constants of known code and from
    the words of the code area that no known instruction covers (tables between functions,
    such as the one at 0x31498 with the handler 0x2fdcc); not from load addresses."""
    ldas = [a for a, i in insns.items() if i.mnem == "lda" and i.size == 8]
    # `lda HANDLER, rN; st rN, 0xc(task)` sets the next step of a task (0x36bc calls it):
    # HANDLER is code even when the words before it are data: 0x505e0 (the final stage, after a
    # table of small ints) and 0x12260/0x123f4/0x12710 (the ending, after the floats an `ldt`
    # reads), issue #57.
    handlers = set()
    for a in ldas:
        n = d.decode(a + 8)
        if n.mnem == "st" and n.f.get("mema") and n.f.get("disp") == 0xc and \
                n.f.get("srcdst") == insns[a].f.get("srcdst"):
            handlers.add(a + 4)
    sources = [a + 4 for a in ldas]
    sources += range(CODE_END, PROGRAM_SIZE, 4)
    covered = covered_words(insns)
    sources += [a for a in range(0x1000, CODE_END, 4) if a not in covered and a not in banned]
    out = {}
    for off in sources:
        v = d.r32(off)
        if v is None or v & 3 or not 0x1000 <= v < CODE_END or v in out or v in roots:
            continue
        if v in insns:
            # a known instruction inside a function: a resumable state such as
            # `lda 0x52230, r15; st r15, 0xc(g13)` (generated as a second entry, not a split)
            if insns[v].mnem:
                out[v] = "data pointer @0x%x (inside code)" % off
            continue
        if not plausible_code(d, v):
            continue
        if after_flow_end(d, v) or ((off >= CODE_END or GAPS_AFTER_DATA or off in handlers) and after_data(d, v)):
            out[v] = "data pointer @0x%x" % off
    return out


def file_seeds():
    """tools/seeds.txt: entry points found by running the game (one hex address per line)."""
    out = {}
    if os.path.exists(SEEDS_FILE):
        for line in open(SEEDS_FILE):
            line = line.split("#")[0].strip()
            if line:
                out[int(line, 16)] = "seen at run time"
    return out


def full_discovery(d):
    """Hardware seeds, then the run-time seeds file, then data pointers until nothing new."""
    roots, hdr = seeds(d)
    for a, why in file_seeds().items():
        roots.setdefault(a, why)
    # A word of the code area taken as a pointer can turn out to be part of an instruction found
    # later (the constant of `ldt 0x4f91c, g4`): those are banned and the search starts again.
    base, banned = dict(roots), set()
    while True:
        roots = dict(base)
        while True:
            insns, funcs, extra, tables = discover(d, roots)
            more = pointer_seeds(d, insns, roots, banned)
            if not more:
                break
            for a, why in more.items():
                roots.setdefault(a, why)
        covered = covered_words(insns)
        wrong = {int(why.split("@")[1].split()[0], 16) for why in roots.values() if why.startswith("data pointer @")}
        wrong = {off for off in wrong if off < CODE_END and off in covered and
                 not (insns.get(off - 4) and insns[off - 4].mnem == "lda" and insns[off - 4].size == 8)}
        if not wrong:
            break
        banned |= wrong
    roots.update(extra)
    return roots, hdr, insns, funcs, extra, tables


def main():
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "data", "program.bin")
    outdir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, "out")
    d = Decoder(open(path, "rb").read())
    roots, hdr, insns, funcs, extra, tables = full_discovery(d)
    os.makedirs(outdir, exist_ok=True)

    valid = [i for i in insns.values() if i.mnem]
    bad = sorted(a for a, i in insns.items() if i.mnem is None)
    indirect = sorted(a for a, i in insns.items() if i.indirect)
    by_kind = Counter("%s %s" % (insns[a].mnem, insns[a].ops[0]) for a in indirect)
    mnems = Counter(i.mnem for i in valid)
    hw = Counter()
    for i in valid:
        if i.mnem == "lda" and i.f.get("mode") in (0, 12):
            name = region_of(i.f["disp"])
            if name and name != "program ROM":
                hw[name] += 1

    with open(os.path.join(outdir, "listing.asm"), "w") as f:
        for a in sorted(insns):
            if a in funcs:
                f.write("\n; ---- fn_%08x %s\n" % (a, roots.get(a, "")))
            i = insns[a]
            f.write("%08x  %08x  %s\n" % (a, i.word, i.text()))
    with open(os.path.join(outdir, "functions.txt"), "w") as f:
        for a in sorted(funcs):
            f.write("%08x %s\n" % (a, roots.get(a, "")))

    lines = [
        "SAT 0x%(sat)08x  PRCB 0x%(prcb)08x  start 0x%(start)08x  "
        "interrupt table 0x%(int_tab)08x  system procedures 0x%(sysproc)08x" % hdr,
        "seeds: %d (%s; %d data pointers, %d seen at run time)" % (
            len(roots), ", ".join("0x%x %s" % kv for kv in sorted(roots.items())
                                  if not kv[1].startswith(("data pointer", "seen at"))),
            sum(1 for w in roots.values() if w.startswith("data pointer")),
            sum(1 for w in roots.values() if w.startswith("seen at"))),
        "reachable instructions: %d (%d bytes), functions: %d" % (
            len(valid), sum(i.size for i in valid), len(funcs)),
        "invalid words reached: %d %s" % (len(bad), " ".join("0x%x" % a for a in bad[:20])),
        "indirect jumps/calls (to resolve): %d: %s" % (
            len(indirect), ", ".join("%s x%d" % kv for kv in by_kind.most_common(12))),
        "pointer tables followed: %d (%d entries): %s" % (
            len(tables), sum(len(e) for _, e in tables.values()),
            ", ".join("0x%x@0x%x x%d" % (b, a, len(e)) for a, (b, e) in sorted(tables.items())[:12])),
        "hardware regions referenced by lda constants: " +
        ", ".join("%s %d" % kv for kv in hw.most_common()),
        "top mnemonics: " + ", ".join("%s %d" % kv for kv in mnems.most_common(25)),
    ]
    with open(os.path.join(outdir, "report.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
