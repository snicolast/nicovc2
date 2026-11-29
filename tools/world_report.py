#!/usr/bin/env python3
"""World map report (phase 0 of the WORLD MAP plan): what the stage data says about the scenery of
each stage and route, as a whole instead of stretch by stretch.

    python3 tools/world_report.py [data dir] [out dir] [--path FILE,...] [--scan FILE,...]

Reads the ROM files that tools/romtool.py made (program.bin, data.bin, polygons.bin) and writes,
for each stage and route (named by the stage select's FILE),

  - world_fileF_routeR.txt: every distinct entry of the stretches' lists (table 0x63374, see
    src/runtime/wide_scenery.cpp), the stretches it is in and what kind it is:
      permanent  in one run of two stretches or more
      single     in one stretch only
      returns    leaves the list and comes back (the game takes it away while the 4:3 screen does
                 not see it: a hole or a pop at the side of a wide picture)
      variant    another model or turn stands at the same place in another stretch (a door, a sign)
    and the redressing conflicts: two entries whose boxes overlap (half of the bigger one or
    more) and that are never in the same list (another dressing of the same place, where drawing
    both would be wrong);
  - world_fileF_routeR.png: the plan seen from above, each entry's box coloured by the first stretch it is
    in (blue at the start of the ride to red at its end), conflicts outlined in white, the
    camera's path in yellow when --path gives it (vcop2_headless --world-path files, commas
    between them), and where the camera was at the holes (orange) and pops (magenta) at the sides
    that --scan's files found (vcop2_headless --wide-scan; tools/wide_scan.py).

Nothing of the ROM is kept in the repository: the reports go to the out dir (default out/world).
"""
import collections
import math
import os
import struct
import sys

SCENERY_LISTS, STRETCH_ENDS, LAST_STRETCH = 0x63374, 0xCA378, 20000
MODELS, LAST_MODEL = 0x4C8000, 0xBB2   # the models' table in the data ROM (RAM 0x200000 is its copy)
STAGES = 3                              # stage index (0x502010) 0..2; index 3 is no stage
FILE_OF = {0: 1, 2: 2, 1: 3}            # the stage select's FILE 1, 2, 3 are the stages 0, 2, 1 (debug_jump.h)
ENTRY = 24
NEAR, JUMP, HUGE = 40.0, 15.0, 150.0                 # the plan: what is this near the camera's ride; a cut


class Rom:
    def __init__(self, data_dir):
        rd = lambda n: open(os.path.join(data_dir, n), 'rb').read()
        self.prog, self.data, self.poly = rd('program.bin'), rd('data.bin'), rd('polygons.bin')
        self.boxes = {}

    def r(self, a):
        return struct.unpack_from('<I', self.prog, a)[0]

    @staticmethod
    def in_rom(a):
        return 0x10000 <= a < 0x200000 and a % 4 == 0

    def entries(self, lst):
        out, a = [], lst
        while self.in_rom(a) and self.r(a) != 0xFFFFFFFF and len(out) < 1024:
            out.append(tuple(self.r(a + 4 * i) for i in range(6)))
            a += ENTRY
        return out

    def route_lists(self, stage, route):
        """The stretches' lists of a stage and route, in order, or None"""
        t = self.r(SCENERY_LISTS + 4 * stage)
        e = self.r(STRETCH_ENDS + 4 * stage)
        # a stage has as many routes as words before the next stage's table
        nxt = self.r(SCENERY_LISTS + 4 * (stage + 1))
        if not self.in_rom(t) or t + 4 * route >= nxt:
            return None
        rr, ee = self.r(t + 4 * route), self.r(e + 4 * route)
        lists, k = [], 0
        while self.in_rom(rr + 4 * k) and k < 256:
            lists.append(self.entries(self.r(rr + 4 * k)))
            if self.r(ee + 4 * k) >= LAST_STRETCH:
                break
            k += 1
        return lists

    def model_box(self, m):
        """The box of a model's points (x0 y0 z0 x1 y1 z1), from its polygon data as
        Model2Video::geo_parse_np_ns reads it: two points, then links (attribute, normal, a point or
        two) until an attribute with neither a triangle nor a quad"""
        if m in self.boxes:
            return self.boxes[m]
        box = None
        if 0 <= m <= LAST_MODEL:
            oba = struct.unpack_from('<4I', self.data, MODELS + 16 * m)[3]
            if oba & 0x00800000:
                f = lambda i: struct.unpack_from('<f', self.poly, 4 * (i & 0xFFFFF))[0]
                w = lambda i: struct.unpack_from('<I', self.poly, 4 * (i & 0xFFFFF))[0]
                i = oba
                pts = [(f(i), f(i + 1), f(i + 2)), (f(i + 3), f(i + 4), f(i + 5))]
                i += 6
                for _ in range(20000):
                    attr = w(i)
                    i += 4                                   # the attribute and the normal
                    if attr & 3 == 0:
                        break
                    pts.append((f(i), f(i + 1), f(i + 2)))
                    if attr & 1:
                        pts.append((f(i + 3), f(i + 4), f(i + 5)))
                    i += 6
                pts = [p for p in pts if all(math.isfinite(c) and abs(c) < 1e5 for c in p)]
                if pts:
                    box = tuple(min(p[k] for p in pts) for k in range(3)) + tuple(max(p[k] for p in pts) for k in range(3))
        self.boxes[m] = box
        return box


def as_f(w):
    return struct.unpack('<f', struct.pack('<I', w))[0]


def world_box(rom, e):
    """An entry's box in the world: the model's box turned about the up axis (the high halfword of
    word 1, a whole turn = 0x10000) and moved to x y z. Other turns (few entries) take the box of
    the model's sphere"""
    b = rom.model_box(e[0])
    if b is None:
        return None
    x, y, z = as_f(e[3]), as_f(e[4]), as_f(e[5])
    yaw = (e[1] >> 16) / 65536.0 * 2 * math.pi
    if (e[1] & 0xFFFF) or e[2]:
        rad = math.sqrt(max(abs(b[0]), abs(b[3])) ** 2 + max(abs(b[1]), abs(b[4])) ** 2 + max(abs(b[2]), abs(b[5])) ** 2)
        return (x - rad, y - rad, z - rad, x + rad, y + rad, z + rad), None
    c, s = math.cos(yaw), math.sin(yaw)
    corners = []
    for px in (b[0], b[3]):
        for pz in (b[2], b[5]):
            corners.append((x + px * c - pz * s, z + px * s + pz * c))   # as the TGP turns it (checked on a frame's matrices)
    xs, zs = [p[0] for p in corners], [p[1] for p in corners]
    foot = [corners[0], corners[1], corners[3], corners[2]]
    return (min(xs), y + b[1], min(zs), max(xs), y + b[4], max(zs)), foot


def overlap_share(a, b):
    """How much of the bigger box the two share (sizes under 0.1 count as 0.1: flat pieces): near
    1 for two things of about one size at one place; a small thing inside a big one (a desk in a
    room) is not another dressing of it"""
    pad = lambda lo, hi: (lo - 0.05, hi + 0.05) if hi - lo < 0.1 else (lo, hi)
    va = vb = inter = 1.0
    for k in range(3):
        a0, a1 = pad(a[k], a[k + 3])
        b0, b1 = pad(b[k], b[k + 3])
        lo, hi = max(a0, b0), min(a1, b1)
        if hi <= lo:
            return 0.0
        inter *= hi - lo
        va *= a1 - a0
        vb *= b1 - b0
    return inter / max(va, vb)


def analyse(rom, lists):
    span = collections.defaultdict(list)
    for i, lst in enumerate(lists):
        for e in dict.fromkeys(lst):
            span[e].append(i)
    kinds = {}
    for e, v in span.items():
        if len(v) == 1:
            kinds[e] = 'single'
        elif v[-1] - v[0] + 1 != len(v):
            kinds[e] = 'returns'
        else:
            kinds[e] = 'permanent'
    at = collections.defaultdict(list)
    for e in span:
        at[e[3:]].append(e)
    variants = {e for es in at.values() if len(es) > 1 for e in es}
    boxes = {e: world_box(rom, e) for e in span}
    keys = [e for e in span if boxes[e]]
    conflicts = []
    for i, a in enumerate(keys):
        for b in keys[i + 1:]:
            if a[3:] == b[3:] or set(span[a]) & set(span[b]):
                continue
            share = overlap_share(boxes[a][0], boxes[b][0])
            if share >= 0.5:
                conflicts.append((a, b, share))
    return span, kinds, variants, boxes, conflicts


def describe(e):
    return 'model %03x turn %04x/%04x/%x at %.2f %.2f %.2f' % (e[0], e[1] >> 16, e[1] & 0xFFFF, e[2], as_f(e[3]), as_f(e[4]), as_f(e[5]))


def ranges(v):
    out, start = [], v[0]
    for a, b in zip(v, v[1:] + [None]):
        if b != a + 1:
            out.append(str(start) if start == a else '%d-%d' % (start, a))
            start = b
    return ','.join(out)


def hue(t):
    """blue (0) to red (1) through green"""
    t = min(max(t, 0.0), 1.0)
    h = (1.0 - t) * 240.0
    c, x = 1.0, 1.0 - abs((h / 60.0) % 2 - 1)
    r, g, b = [(c, x, 0), (x, c, 0), (0, c, x), (0, x, c), (x, 0, c), (c, 0, x)][int(h // 60) % 6]
    return int(r * 230 + 25), int(g * 230 + 25), int(b * 230 + 25)


def plan(path_png, lists, span, boxes, conflicts, cam, marks=([], [])):
    from PIL import Image, ImageDraw
    feet = [f for b in boxes.values() if b for f in ([b[1]] if b[1] else [[(b[0][0], b[0][2]), (b[0][3], b[0][2]), (b[0][3], b[0][5]), (b[0][0], b[0][5])]])]
    if cam:
        # the camera's ride and what stands near it
        xs, zs = [c[0] for c in cam], [c[2] for c in cam]
        x0, x1, z0, z1 = min(xs) - NEAR, max(xs) + NEAR, min(zs) - NEAR, max(zs) + NEAR
    else:
        pts = [p for f in feet for p in f]
        xs, zs = sorted(p[0] for p in pts), sorted(p[1] for p in pts)
        # 1% of the points each side left out: a few far things (sky domes) would shrink the rest
        cut = len(xs) // 100
        x0, x1, z0, z1 = xs[cut], xs[-1 - cut], zs[cut], zs[-1 - cut]
    size = 2000
    scale = (size - 80) / max(x1 - x0, z1 - z0, 1.0)
    W, H = int((x1 - x0) * scale) + 80, int((z1 - z0) * scale) + 80
    img = Image.new('RGB', (W, H), (16, 16, 20))
    d = ImageDraw.Draw(img, 'RGBA')
    P = lambda x, z: (40 + (x - x0) * scale, 40 + (z1 - z) * scale)
    n = max(len(lists) - 1, 1)
    for e, b in sorted(boxes.items(), key=lambda kv: -((kv[1][0][3] - kv[1][0][0]) * (kv[1][0][5] - kv[1][0][2])) if kv[1] else 0):
        if not b:
            continue
        foot = b[1] or [(b[0][0], b[0][2]), (b[0][3], b[0][2]), (b[0][3], b[0][5]), (b[0][0], b[0][5])]
        col = hue(span[e][0] / n)
        huge = max(b[0][3] - b[0][0], b[0][5] - b[0][2]) > HUGE   # the sea, the sky's planes: outlined only
        d.polygon([P(*p) for p in foot], fill=None if huge else col + (70,), outline=col + (90 if huge else 220,))
    for a, b, _ in conflicts:
        for e in (a, b):
            bb = boxes[e]
            foot = bb[1] or [(bb[0][0], bb[0][2]), (bb[0][3], bb[0][2]), (bb[0][3], bb[0][5]), (bb[0][0], bb[0][5])]
            d.polygon([P(*p) for p in foot], outline=(255, 255, 255, 255))
    run = []
    for c in cam + [None]:   # a jump (a cut to another place) ends a line
        if c is None or (run and math.hypot(c[0] - run[-1][0], c[2] - run[-1][2]) > JUMP):
            if len(run) > 1:
                d.line([P(r[0], r[2]) for r in run], fill=(255, 255, 0, 255), width=3)
            run = []
        if c is not None:
            run.append(c)
    for kind, col in ((0, (255, 140, 0, 255)), (1, (255, 0, 255, 255))):   # holes orange, pops magenta
        for c in marks[kind]:
            px, pz = P(c[0], c[2])
            d.ellipse((px - 5, pz - 5, px + 5, pz + 5), outline=col, width=2)
    # where each stretch's own entries are (their middle), with its number
    for k in range(len(lists)):
        own = [boxes[e] for e in span if span[e][0] == k and boxes[e]]
        if own:
            cx = sum((b[0][0] + b[0][3]) / 2 for b in own) / len(own)
            cz = sum((b[0][2] + b[0][5]) / 2 for b in own) / len(own)
            px, pz = P(cx, cz)
            d.text((px, pz), str(k), fill=(255, 255, 255, 255))
    d.text((10, 8), 'boxes: first stretch blue (start) to red (end)   yellow: camera   orange: holes at the sides   magenta: pops at the sides   white: redressing', fill=(255, 255, 255, 255))
    img.save(path_png)


def read_marks(names, cams):
    """wide_scan files (vcop2_headless --wide-scan) as the camera's places at their holes and pops
    (tools/wide_scan.py's rules), by stage and route; cams: (stage, route) -> {frame: eye}"""
    import wide_scan
    marks = collections.defaultdict(lambda: ([], []))
    for name in names:
        for kind, rows in zip((0, 1), wide_scan.flagged(name)):
            for stage, route, frame in rows:
                eye = cams.get((stage, route), {}).get(frame)
                if eye:
                    marks[(stage, route)][kind].append(eye)
    return marks


def main():
    opts = {}
    args = []
    it = iter(sys.argv[1:])
    for a in it:
        if a in ('--path', '--scan'):
            opts[a] = next(it).split(',')
        else:
            args.append(a)
    data_dir = args[0] if args else 'data'
    out = args[1] if len(args) > 1 else os.path.join('out', 'world')
    cams = collections.defaultdict(dict)
    for name in opts.get('--path', []):
        for line in open(name):
            w = line.split()
            if len(w) >= 7:
                cams[(int(w[0]), int(w[1]))][int(w[6])] = tuple(float(v) for v in w[3:6])
    marks = read_marks(opts.get('--scan', []), cams)
    os.makedirs(out, exist_ok=True)
    rom = Rom(data_dir)
    print('FILE stage route stretches distinct permanent single returns variant-spots conflicts')
    for stage in range(STAGES):
        for route in range(4):
            lists = rom.route_lists(stage, route)
            if lists is None:
                break
            span, kinds, variants, boxes, conflicts = analyse(rom, lists)
            count = collections.Counter(kinds.values())
            spots = len({e[3:] for e in variants})
            print('%4d %5d %5d %9d %8d %9d %6d %7d %13d %9d' % (FILE_OF[stage], stage, route, len(lists), len(span), count['permanent'], count['single'], count['returns'], spots, len(conflicts)))
            name = os.path.join(out, 'world_file%d_route%d' % (FILE_OF[stage], route))
            with open(name + '.txt', 'w') as f:
                f.write('FILE %d (stage %d) route %d: %d stretches, %d distinct entries\n\n' % (FILE_OF[stage], stage, route, len(lists), len(span)))
                for e in sorted(span, key=lambda e: (span[e][0], e)):
                    f.write('%-9s %-28s %s%s\n' % (kinds[e], ranges(span[e]), describe(e), '  variant' if e in variants else ''))
                f.write('\nredressing conflicts (boxes overlap, never in the same list): %d\n' % len(conflicts))
                for a, b, share in sorted(conflicts, key=lambda c: -c[2]):
                    f.write('  %.2f  [%s] %s\n        [%s] %s\n' % (share, ranges(span[a]), describe(a), ranges(span[b]), describe(b)))
            ride = cams.get((stage, route), {})
            plan(name + '.png', lists, span, boxes, conflicts, [ride[k] for k in sorted(ride)], marks.get((stage, route), ([], [])))


if __name__ == '__main__':
    main()
