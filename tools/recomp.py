"""Static i960 -> C++ recompiler for Virtua Cop 2.

Generates one C++ function per i960 function found by analyze.py:
`void fn_XXXXXXXX(Ctx& c)`. Registers live in Ctx; memory goes through
rd8/16/32 and wr8/16/32 (src/runtime/i960_rt.h). Every generated function
leaves in c.ip the address execution continues at (the return address after
`ret`, or the computed target of an unresolved `bx`), and every call site
checks it.

Semantics follow MAME's i960 core (src/devices/cpu/i960/i960.cpp, BSD-3).

Usage: python tools/recomp.py [data/program.bin] [build/gen]
"""
import contextlib
import hashlib
import io
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from analyze import full_discovery, inline_data_end, PROGRAM_SIZE, CONTINUATIONS  # noqa: E402
from i960 import Decoder  # noqa: E402

# Host code run before the instruction at an address (src/runtime/i960_rt.h):
#  where the game has clamped a gun's x to its calibrated range, before it turns it into a screen
#  x, a wide picture gives the gun its sides back. 0x1939c / 0x19458: the sight of player 1 / 2;
#  0x19590 / 0x19680: a shot (the raw x in g1)
HOOKS = {0x1939c: "rt_gun_x(c, 0);", 0x19458: "rt_gun_x(c, 1);",
         0x19590: "rt_gun_shot_x(c);", 0x19680: "rt_gun_shot_x(c);",
         # wide picture: scenery beyond the 4:3 screen (src/runtime/wide_scenery.cpp)
         0x1d7a8: "rt_wide_scenery(c);", 0x1e5a8: "rt_wide_prop_view(c);", 0x1eb3c: "rt_wide_prop_hit(c);",
         0x27a40: "rt_wide_screen_box(c);",
         0x30eb0: "rt_wide_intro_begin(c);", 0x30f5c: "rt_wide_intro_scenery(c);",
         # a vehicle on a route: its heading and lean through a stretch change (src/runtime/steady_turns.cpp)
         0x44cd4: "rt_turn_heading(c);", 0x44cec: "rt_turn_lean(c);",
         # a vehicle on a path of points (the van into the docks): its heading every frame, its lean steady
         0x257d0: "rt_turn_path(c);", 0x25bd0: "rt_turn_path(c);", 0x3f19c: "rt_turn_path(c);",
         # ROM bug (FILE 2 right-hand route objects, issue #39): "lda 0xa011xx, g0" then "addo r3, r7, g0" with r7
         # never set, so a garbage word went to the sound queue and silenced both sound boards; the same code
         # elsewhere (0x42cc0, 0x48ea0) adds to g0, so r7 = g0 sends the sound the game meant
         0x46bb4: "c.r[7] = c.r[16];", 0x47514: "c.r[7] = c.r[16];", 0x47c68: "c.r[7] = c.r[16];",
         # ROM bug (issue #66): a tumbling shot object whose touching corners' weights add up to 0 divided by
         # that 0 (0x3b6c4) and turned NaN, then took every shot; the corners weigh the same then (i960_rt.h)
         0x3b6ac: "rt_contacts_even(c);"}
FILE_SHIFT = 13            # generated files group functions by address >> FILE_SHIFT

COND_MASK = {"g": 1, "e": 2, "ge": 3, "l": 4, "ne": 5, "le": 6, "o": 7, "no": 0}


def cond_expr(suffix):
    m = COND_MASK[suffix]
    return "!(c.ac & 7)" if m == 0 else "(c.ac & %d)" % m


def ea_expr(i):
    f = i.f
    if f["mema"]:
        return "0x%xu" % f["disp"] if f["mode"] == 0 else "(c.r[%d] + 0x%xu)" % (f["abase"], f["disp"])
    m, a, x, s, d = f["mode"], f["abase"], f["index"], f["scale"], f["disp"]
    if m == 4:
        return "c.r[%d]" % a
    if m == 5:
        return "0x%xu" % ((i.addr + 8 + d) & 0xFFFFFFFF)
    if m == 7:
        return "(c.r[%d] + (c.r[%d] << %d))" % (a, x, s)
    if m == 12:
        return "0x%xu" % d
    if m == 13:
        return "(c.r[%d] + 0x%xu)" % (a, d)
    if m == 14:
        return "(0x%xu + (c.r[%d] << %d))" % (d, x, s)
    return "(0x%xu + c.r[%d] + (c.r[%d] << %d))" % (d, a, x, s)


class Gen:
    def __init__(self, d, insns, funcs, tables, stop=None):
        self.d, self.insns, self.funcs, self.tables = d, insns, funcs, tables
        self.stop = funcs if stop is None else stop
        self.problems = []

    # ---- function bodies ------------------------------------------------------------
    def body(self, entry):
        """Addresses of one function: everything reachable from the entry without
        entering a call; a plain branch into another function is a tail call."""
        seen, work, labels = set(), [entry], {entry}
        conts = self.conts = set()
        while work:
            ip = work.pop()
            while ip not in seen:
                i = self.insns.get(ip)
                if i is None or i.mnem is None:
                    break
                seen.add(ip)
                if i.mnem == "lda" and i.f.get("srcdst") == 30 and i.f.get("mode") in (0, 12) \
                        and i.f["disp"] in CONTINUATIONS and i.f["disp"] not in self.stop:
                    labels.add(i.f["disp"])
                    conts.add(i.f["disp"])
                    work.append(i.f["disp"])
                if i.target is not None and not i.call and i.target not in self.stop:
                    labels.add(i.target)
                    work.append(i.target)
                if ip in self.tables:
                    for e in self.tables[ip][1]:
                        if not i.call and e not in self.stop:
                            labels.add(e)
                            work.append(e)
                if i.ends:
                    break
                nxt = ip + i.size
                if i.mnem in ("bal", "balx") and i.target is not None:
                    nxt = inline_data_end(self.d, i.target, nxt) or nxt
                    labels.add(nxt)
                ip = nxt
                if i.cond:
                    labels.add(ip)
        return sorted(seen), labels

    # ---- one instruction ---------------------------------------------------------------
    def src1(self, i):
        f = i.f
        if f["s1"]:
            self.problems.append((i.addr, "special function register"))
        return "%du" % f["src1"] if f["m1"] else "c.r[%d]" % f["src1"]

    def src2(self, i):
        f = i.f
        if f["s2"]:
            self.problems.append((i.addr, "special function register"))
        return "%du" % f["src2"] if f["m2"] else "c.r[%d]" % f["src2"]

    def dst(self, i):
        if i.f["m3"]:
            self.problems.append((i.addr, "literal destination"))
        return "c.r[%d]" % i.f["srcdst"]

    def goto(self, i, target, labels, fn_entry):
        back = "POLL(c, 0x%xu); " % target if target <= i.addr else ""
        if target in self.stop and target != fn_entry:
            return "{ %sfn_%08x(c); return; }" % (back, target)
        if target not in self.cur_body:
            self.problems.append((i.addr, "branch to unknown 0x%x" % target))
            return "rt_missing(c, 0x%xu, 0x%xu);" % (target, i.addr)
        return "{ %sgoto L_%08x; }" % (back, target)

    def emit(self, i, labels, fn_entry, nxt):
        m, f, a = i.mnem, i.f, i.addr
        if m == "b":
            return self.goto(i, i.target, labels, fn_entry)
        if m.startswith("b") and m[1:] in COND_MASK and len(m) <= 3:
            return "if (%s) %s" % (cond_expr(m[1:]), self.goto(i, i.target, labels, fn_entry))
        if m == "call":
            return ("rt_call(c, 0x%xu); fn_%08x(c); if (c.ip != 0x%xu) rt_missing(c, c.ip, 0x%xu);"
                    % (nxt, i.target, nxt, a))
        if m == "ret":
            return "rt_ret(c); return;"
        if m == "bal":
            ret = inline_data_end(self.d, i.target, nxt) or nxt
            return ("c.r[30] = 0x%xu; fn_%08x(c); if (c.ip != 0x%xu) rt_missing(c, c.ip, 0x%xu);%s"
                    % (nxt, i.target, ret, a, "" if ret == nxt else " goto L_%08x;" % ret))
        if m.startswith("test"):
            return "c.r[%d] = %s ? 1 : 0;" % (f["src1"], cond_expr(m[4:]))
        if m in ("bbc", "bbs"):
            t1 = "%du" % f["src1"] if f["m1"] else "c.r[%d]" % f["src1"]
            hit = "!" if m == "bbc" else ""
            return ("if (%s(c.r[%d] & (1u << (%s & 31)))) { c.ac = (c.ac & ~7u) | 2; %s } else c.ac &= ~7u;"
                    % (hit, f["src2"], t1, self.goto(i, i.target, labels, fn_entry)))
        if m.startswith("cmpob") or m.startswith("cmpib"):
            t1 = "%du" % f["src1"] if f["m1"] else "c.r[%d]" % f["src1"]
            cmp = "cmp_u" if m[3] == "o" else "cmp_s"
            return "%s(c, %s, c.r[%d]); if (%s) %s" % (
                cmp, t1, f["src2"], cond_expr(m[5:]) if COND_MASK[m[5:]] else "0",
                self.goto(i, i.target, labels, fn_entry))
        if i.f.get("mema") is not None:
            return self.emit_mem(i, labels, fn_entry, nxt)
        return self.emit_reg(i)

    def emit_mem(self, i, labels, fn_entry, nxt):
        m, f, a = i.mnem, i.f, i.addr
        ea, r = ea_expr(i), f["srcdst"]
        loads = {"ldob": "rd8(ea)", "ldos": "rd16(ea)", "ld": "rd32(ea)",
                 "ldib": "uint32_t(int32_t(int8_t(rd8(ea))))", "ldis": "uint32_t(int32_t(int16_t(rd16(ea))))"}
        stores = {"stob": "wr8", "stib": "wr8", "stos": "wr16", "stis": "wr16", "st": "wr32"}
        multi = {"ldl": (2, 0x1E), "ldt": (3, 0x1C), "ldq": (4, 0x1C),
                 "stl": (2, 0x1E), "stt": (3, 0x1C), "stq": (4, 0x1C)}
        if m in loads:
            return "{ uint32_t ea = %s; c.r[%d] = %s; }" % (ea, r, loads[m])
        if m in stores:
            return "%s(%s, c.r[%d]);" % (stores[m], ea, r)
        if m in multi:
            n, mask = multi[m]
            return "%s(c, %s, %d, %d);" % ("ldn" if m[0] == "l" else "stn", ea, r & mask, n)
        if m == "lda":
            return "c.r[%d] = %s;" % (r, ea)
        if m == "callx":
            if i.target is not None and i.target in self.funcs:
                return ("rt_call(c, 0x%xu); fn_%08x(c); if (c.ip != 0x%xu) rt_missing(c, c.ip, 0x%xu);"
                        % (nxt, i.target, nxt, a))
            return ("{ uint32_t t = %s; rt_call(c, 0x%xu); rt_dispatch(c, t, 0x%xu); "
                    "if (c.ip != 0x%xu) rt_missing(c, c.ip, 0x%xu); }" % (ea, nxt, a, nxt, a))
        if m == "balx":
            call = ("fn_%08x(c);" % i.target if i.target in self.funcs
                    else "rt_dispatch(c, t, 0x%xu);" % a)
            ret = nxt
            if i.target is not None and inline_data_end(self.d, i.target, nxt):
                ret = inline_data_end(self.d, i.target, nxt)
            return ("{ uint32_t t = %s; (void)t; c.r[%d] = 0x%xu; %s if (c.ip != 0x%xu) rt_missing(c, c.ip, 0x%xu); %s }"
                    % (ea, r, nxt, call, ret, a,
                       "" if ret == nxt else "goto L_%08x;" % ret))
        if m == "bx":
            if a in self.tables:
                cases = " ".join("case 0x%xu: goto L_%08x;" % (e, e) if e not in self.stop
                                 else "case 0x%xu: fn_%08x(c); return;" % (e, e)
                                 for e in sorted(set(self.tables[a][1])))
                return "{ uint32_t t = %s; switch (t) { %s default: rt_missing(c, t, 0x%xu); } }" % (ea, cases, a)
            if i.target is not None:
                return self.goto(i, i.target, labels, fn_entry)
            if self.conts:
                cases = " ".join("case 0x%xu: goto L_%08x;" % (k, k) for k in sorted(self.conts))
                return "{ uint32_t t = %s; switch (t) { %s } c.ip = t; return; }" % (ea, cases)
            return "c.ip = %s; return;" % ea
        self.problems.append((a, "unsupported " + m))
        return "rt_missing(c, 0x%xu, 0x%xu); /* %s */" % (a, a, m)

    def emit_reg(self, i):
        m, f, a = i.mnem, i.f, i.addr
        s1, s2 = self.src1(i), self.src2(i)
        two = {"and": "t2 & t1", "andnot": "t2 & ~t1", "notand": "~t2 & t1", "xor": "t2 ^ t1",
               "or": "t2 | t1", "nor": "~t2 & ~t1", "xnor": "~(t2 ^ t1)", "ornot": "t2 | ~t1",
               "notor": "~t2 | t1", "nand": "~t2 | ~t1",
               "notbit": "t2 ^ (1u << (t1 & 31))", "setbit": "t2 | (1u << (t1 & 31))",
               "clrbit": "t2 & ~(1u << (t1 & 31))",
               "addo": "t2 + t1", "addi": "t2 + t1", "subo": "t2 - t1", "subi": "t2 - t1",
               "shro": "t1 >= 32 ? 0u : t2 >> t1", "shlo": "t1 >= 32 ? 0u : t2 << t1",
               "shli": "t1 >= 32 ? 0u : t2 << t1",
               "shri": "t1 >= 32 ? (int32_t(t2) < 0 ? 0xffffffffu : 0u) : uint32_t(int32_t(t2) >> t1)",
               "shrdi": "t1 >= 32 ? 0u : (int32_t(t2) < 0 && (t2 & ((1u << t1) - 1))) ? "
                        "uint32_t((int32_t(t2) >> t1) + 1) : uint32_t(int32_t(t2) >> t1)",
               "rotate": "std::rotl(t2, int(t1 & 31))",
               "mulo": "t2 * t1", "muli": "uint32_t(int32_t(t2) * int32_t(t1))",
               "divo": "t1 ? t2 / t1 : 0u", "remo": "t1 ? t2 % t1 : 0u",
               "divi": "t1 ? uint32_t(int32_t(t2) / int32_t(t1)) : 0u",
               "remi": "t1 ? uint32_t(int32_t(t2) % int32_t(t1)) : 0u"}
        if m in two:
            if m in ("divi", "remi"):
                pass
            return "{ uint32_t t1 = %s, t2 = %s; %s = %s; }" % (s1, s2, self.dst(i), two[m])
        if m == "not":
            return "%s = ~%s;" % (self.dst(i), s1)
        if m == "scanbit":
            return ("{ uint32_t t1 = %s; c.ac &= ~7u; uint32_t r = 0xffffffffu; "
                    "if (t1) { r = 31u - uint32_t(std::countl_zero(t1)); c.ac |= 2; } %s = r; }" % (s1, self.dst(i)))
        if m == "alterbit":
            return ("{ uint32_t t1 = %s, t2 = %s; %s = (c.ac & 2) ? (t2 | (1u << (t1 & 31))) : "
                    "(t2 & ~(1u << (t1 & 31))); }" % (s1, s2, self.dst(i)))
        if m in ("cmpo", "cmpi", "concmpo", "concmpi"):
            fn = {"cmpo": "cmp_u", "cmpi": "cmp_s", "concmpo": "concmp_u", "concmpi": "concmp_s"}[m]
            return "%s(c, %s, %s);" % (fn, s1, s2)
        if m in ("cmpinco", "cmpinci", "cmpdeco", "cmpdeci"):
            fn = "cmp_u" if m[-1] == "o" else "cmp_s"
            op = "+" if "inc" in m else "-"
            return "{ uint32_t t1 = %s, t2 = %s; %s(c, t1, t2); %s = t2 %s 1; }" % (s1, s2, fn, self.dst(i), op)
        if m == "chkbit":
            return "if (%s & (1u << (%s & 31))) c.ac = (c.ac & ~7u) | 2; else c.ac &= ~7u;" % (s2, s1)
        if m in ("mov", "movl", "movt", "movq"):
            n = {"mov": 1, "movl": 2, "movt": 3, "movq": 4}[m]
            mask = {1: 0x1F, 2: 0x1E, 3: 0x1C, 4: 0x1C}[n]
            dr = f["srcdst"] & mask
            if f["m1"]:
                return " ".join("c.r[%d] = %du;" % (dr + k, f["src1"]) for k in range(n))
            sr = f["src1"]
            return "{ uint32_t v[4] = {c.r[%d], c.r[%d], c.r[%d], c.r[%d]}; %s }" % (
                sr, (sr + 1) & 31, (sr + 2) & 31, (sr + 3) & 31,
                " ".join("c.r[%d] = v[%d];" % (dr + k, k) for k in range(n)))
        if m in ("synmov", "synmovq"):
            return "rt_synmov(c, %s, %s, %d); c.ac = (c.ac & ~7u) | 2;" % (s1, s2, 1 if m == "synmov" else 4)
        if m == "modac":
            return "{ uint32_t t1 = %s, t2 = %s; %s = c.ac; c.ac = (c.ac & ~t1) | (t2 & t1); }" % (s1, s2, self.dst(i))
        if m == "modpc":
            return ("{ uint32_t t1 = c.pc, t2 = %s; c.pc = (c.pc & ~t2) | (c.r[%d] & t2); %s = t1; "
                    "if (((t1 >> 16) & 0x1f) > ((c.pc >> 16) & 0x1f)) { c.ip = 0x%xu; rt_check_pending(c); } }"
                    % (s2, f["srcdst"], self.dst(i), i.addr + 4))
        if m == "flushreg":
            return "rt_flushreg(c);"
        if m in ("mark", "fmark", "syncf"):
            return ";"
        if m == "ediv":
            s2l = ("uint64_t(%du)" % f["src2"]) if f["m2"] else \
                  "(uint64_t(c.r[%d]) | (uint64_t(c.r[%d]) << 32))" % (f["src2"], (f["src2"] + 1) & 31)
            return ("{ uint64_t t1 = %s, t2 = %s; if (t1) { c.r[%d] = uint32_t(t2 %% t1); c.r[%d] = uint32_t(t2 / t1); } }"
                    % (s1, s2l, f["srcdst"], (f["srcdst"] + 1) & 31))
        fp1 = "as_f(c.r[%d])" % f["src1"] if not f["m1"] else "fplit(c, %d)" % f["src1"]
        fp2 = "as_f(c.r[%d])" % f["src2"] if not f["m2"] else "fplit(c, %d)" % f["src2"]
        if f["m3"]:
            setf = "c.fp[%d] = %%s;" % (f["srcdst"] & 3)
        else:
            setf = "c.r[%d] = f_bits(%%s);" % f["srcdst"]
        if m in ("addr", "subr", "mulr", "divr"):
            op = {"addr": "t2 + t1", "subr": "t2 - t1", "mulr": "t2 * t1", "divr": "t2 / t1"}[m]
            return "{ double t1 = %s, t2 = %s; %s }" % (fp1, fp2, setf % op)
        if m == "cmpr":
            return "cmp_d(c, %s, %s);" % (fp1, fp2)
        if m == "sqrtr":
            return "{ double t1 = %s; %s }" % (fp1, setf % "std::sqrt(t1)")
        if m == "movr":
            return "{ double t1 = %s; %s }" % (fp1, setf % "t1")
        if m == "cvtir":
            return "{ uint32_t t1 = %s; %s }" % (s1, setf % "double(int32_t(t1))")
        if m == "cvtri":
            return "%s = uint32_t(int32_t(round_to_int(c, %s)));" % (self.dst(i), fp1)
        if m == "cvtzri":
            return "%s = uint32_t(int32_t(%s));" % (self.dst(i), fp1)
        self.problems.append((a, "unsupported " + m))
        return "rt_missing(c, 0x%xu, 0x%xu); /* %s */" % (a, a, m)

    # ---- one function --------------------------------------------------------------------
    def function(self, entry):
        addrs, labels = self.body(entry)
        self.cur_body = set(addrs)
        out = ["void fn_%08x(Ctx& c) {" % entry]
        if addrs and addrs[0] != entry:
            out.append("  goto L_%08x;   // code below the entry comes first in address order" % entry)
        prev_falls = False
        for k, a in enumerate(addrs):
            i = self.insns[a]
            nxt = a + i.size
            if a in labels or not prev_falls:
                if prev_falls is False and k > 0 and a not in labels:
                    pass
                out.append("L_%08x:" % a)
            if a in HOOKS:
                out.append("  " + HOOKS[a])
            out.append("  I(0x%x); %s  // %08x %s" % (a, self.emit(i, labels, entry, nxt), a, i.text()))
            following = addrs[k + 1] if k + 1 < len(addrs) else None
            falls = not i.ends and i.mnem not in ("ret",)
            if falls and following != nxt:
                if i.mnem in ("bal", "balx") and i.target is not None and inline_data_end(self.d, i.target, nxt):
                    pass                                   # the emitted code jumps past the inline data
                else:
                    out.append("  " + self.goto(i, nxt, labels | {nxt}, entry))
            prev_falls = falls and following == nxt
        out.append("}")
        return "\n".join(out)


@contextlib.contextmanager
def write_if_changed(path):
    """Leaves the file (and its timestamp) alone when the text is the same, so builds stay incremental."""
    buf = io.StringIO()
    yield buf
    text = buf.getvalue()
    if not os.path.exists(path) or open(path).read() != text:
        with open(path, "w") as fh:
            fh.write(text)


def inputs_digest(path):
    """What the generated code depends on: the program and the tools that read it (with their
    seeds). The same digest as the last run: nothing to do (the discovery takes most of a minute)."""
    here = os.path.dirname(os.path.abspath(__file__))
    h = hashlib.sha256()
    for f in [path] + [os.path.join(here, n) for n in ("recomp.py", "analyze.py", "i960.py", "seeds.txt")]:
        h.update(f.encode() if not os.path.exists(f) else open(f, "rb").read())
        h.update(b"\0")
    return h.hexdigest()


def main():
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "data", "program.bin")
    outdir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, "build", "gen")
    stamp = os.path.join(outdir, "inputs.sha256")
    digest = inputs_digest(path)
    if os.path.exists(os.path.join(outdir, "files.cmake")) and os.path.exists(stamp) and open(stamp).read().strip() == digest:
        print("recomp: build/gen is up to date (same program and tools)")
        return
    d = Decoder(open(path, "rb").read())
    roots, _, insns, funcs, extra, tables = full_discovery(d)
    funcs = sorted(f for f in funcs if f < PROGRAM_SIZE and insns.get(f) and insns[f].mnem)
    # entries that only come from data pointers or run-time sightings are "soft": they get a
    # generated function, but other functions do not stop at them (no split, code is duplicated)
    called = {i.target for i in insns.values() if i.call and i.target is not None}
    called |= {e for a, (_, es) in tables.items() if insns[a].call for e in es}
    soft = {a for a, why in roots.items() if why.startswith(("data pointer", "seen at"))} - called
    g = Gen(d, insns, set(funcs), tables, stop=set(funcs) - soft)
    os.makedirs(outdir, exist_ok=True)
    head = '#include "i960_rt.h"\n#include <bit>\n#include <cmath>\n\n'
    with write_if_changed(os.path.join(outdir, "gen_decls.h")) as fh:
        fh.write('#pragma once\n#include "i960_rt.h"\n')
        fh.writelines("void fn_%08x(Ctx& c);\n" % f for f in funcs)
    # one file per 8 KB of program, so a new function only rebuilds its own file; each file
    # declares just the functions it uses (no shared header that changes with every function)
    groups = {}
    for f in funcs:
        groups.setdefault(f >> FILE_SHIFT, []).append(f)
    files = []
    for key in sorted(groups):
        name = "gen_%05x.cpp" % (key << FILE_SHIFT)
        files.append(name)
        body = "\n\n".join(g.function(f) for f in groups[key])
        used = sorted(set(re.findall(r"\bfn_[0-9a-f]{8}\b", body)))
        with write_if_changed(os.path.join(outdir, name)) as fh:
            fh.write(head)
            fh.writelines("void %s(Ctx& c);\n" % u for u in used)
            fh.write("\n" + body + "\n")
    with write_if_changed(os.path.join(outdir, "gen_table.cpp")) as fh:
        fh.write(head + '#include "gen_decls.h"\n#include <algorithm>\n#include <iterator>\n\n')
        fh.write("struct Entry { uint32_t a; GenFn f; };\nstatic const Entry TABLE[] = {\n")
        fh.writelines("  {0x%xu, fn_%08x},\n" % (f, f) for f in funcs)
        fh.write("};\nGenFn rt_lookup(uint32_t a) {\n"
                 "  auto it = std::lower_bound(std::begin(TABLE), std::end(TABLE), a,\n"
                 "      [](const Entry& e, uint32_t v) { return e.a < v; });\n"
                 "  return it != std::end(TABLE) && it->a == a ? it->f : nullptr;\n}\n")
    files.append("gen_table.cpp")
    with write_if_changed(os.path.join(outdir, "files.cmake")) as fh:      # read by CMakeLists.txt
        fh.write("set(GEN_SOURCES\n" + "".join("    ${GEN_DIR}/%s\n" % f for f in files) + ")\n")
    print("%d functions in %d files, %d problems" % (len(funcs), len(files), len(g.problems)))
    with open(stamp, "w") as fh:
        fh.write(digest + "\n")
    for a, p in g.problems[:30]:
        print("  %08x %s" % (a, p))


if __name__ == "__main__":
    main()
