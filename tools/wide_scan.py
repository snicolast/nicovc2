#!/usr/bin/env python3
"""Sums up vcop2_headless --wide-scan files (src/video/wide_scan.h): the holes and the pops at the
sides of a wide picture, per stage and route, and the frames where they are.

    python3 tools/wide_scan.py SCAN.txt [...]          one summary line per file and its spans
    python3 tools/wide_scan.py --brief SCAN.txt [...]  the summary lines only

A hole: a side with HOLE or more of its pixels empty where the sky cannot be (below the horizon
the 4:3 screen shows, or under a building or a ceiling: wide_scan.h), or EMPTY or more of it empty while the 4:3 columns next to
it are covered (EDGE_FULL or more: a room the game never built beyond what the 4:3 screen sees).
A pop: a side with POP_SIDE or more of its pixels changed from one frame to the next while the
4:3 middle changed POP_MIDDLE or less (not a camera cut, not a flash)."""
import sys

HOLE, EMPTY, EDGE_FULL = 0.01, 0.5, 0.97
POP_SIDE, POP_MIDDLE = 0.05, 0.01
LAST_FRAMES = 1200


def spans(frames):
    """frames (sorted (frame, stretch)) as runs of consecutive frames"""
    out = []
    for f, s in frames:
        if out and f - out[-1][1] <= 2:
            out[-1][1] = f
        else:
            out.append([f, f, s])
    return out


def rides(name):
    """A scan's lines of the ride it is about (its first stage; the boss's first LAST_FRAMES)"""
    rows = [l.split() for l in open(name) if len(l.split()) == 13]
    if not rows:
        return []
    stage = rows[len(rows) // 4][1]
    rows = [r for r in rows if r[1] == stage]
    # the boss: the last stretch, where a run with waves taken away can wait for ever
    last = max(int(r[3]) for r in rows)
    begun = min(int(r[0]) for r in rows if int(r[3]) == last)
    return [r for r in rows if int(r[3]) != last or int(r[0]) < begun + LAST_FRAMES]


def is_hole(r):
    hL, hR, eL, eR, cL, cR = map(float, r[4:10])
    return max(hL, hR) >= HOLE or (eL >= EMPTY and cL >= EDGE_FULL) or (eR >= EMPTY and cR >= EDGE_FULL)


def is_pop(r):
    jL, jR, jC = map(float, r[10:13])
    return max(jL, jR) >= POP_SIDE and jC <= POP_MIDDLE


def flagged(name):
    """(holes, pops) of a scan: (stage, route, frame) each"""
    rows = rides(name)
    key = lambda r: (int(r[1]), int(r[2]), int(r[0]))
    return [key(r) for r in rows if is_hole(r)], [key(r) for r in rows if is_pop(r)]


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    brief = '--brief' in sys.argv
    print('%-20s %5s %5s %6s %8s %8s' % ('file', 'stage', 'route', 'frames', 'holes', 'pops'))
    for name in args:
        rows = rides(name)
        if not rows:
            continue
        route = max(set(r[2] for r in rows), key=lambda v: sum(1 for r in rows if r[2] == v))
        holes = [(int(r[0]), int(r[3])) for r in rows if is_hole(r)]
        pops = [(int(r[0]), int(r[3])) for r in rows if is_pop(r)]
        print('%-20s %5s %5s %6d %8d %8d' % (name.split('/')[-1], rows[0][1], route, len(rows), len(holes), len(pops)))
        if brief:
            continue
        for kind, fr in (('holes', holes), ('pops', pops)):
            sp = spans(fr)
            sp.sort(key=lambda s: -(s[1] - s[0]))
            print('   %s: %d spans; longest: %s' % (kind, len(sp), ', '.join('%d-%d (stretch %d)' % (a, b, s) for a, b, s in sp[:8])))


if __name__ == '__main__':
    main()
