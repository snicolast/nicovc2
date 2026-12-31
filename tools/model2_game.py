"""What Virtua Cop 2 tells NicoEngine's Model 2 tools about itself (their
tools/model2/game.py lists every name). No ROM content here but chip names,
CRCs and addresses.
"""
NAME = "Virtua Cop 2"
SET = "vcop2"
BOARD = "2a"

REGIONS = {
    # i960 program, mapped at 0x00000000
    "program": dict(stride=4, chunk=2, swap=False, files=[
        ("epr-18524.12", 0x1858988B, 0x000000), ("epr-18525.13", 0x0C13DF3F, 0x000002),
        ("epr-18518.14", 0x7842951B, 0x100000), ("epr-18519.15", 0x31A30EDC, 0x100002)]),
    # Data ROM, mapped at 0x02000000 (the last 1 MB is mirrored 3 times, see MIRRORS)
    "data": dict(stride=4, chunk=2, swap=False, files=[
        ("mpr-18516.10", 0xA3928FF0, 0x000000), ("mpr-18517.11", 0x4BD73DA4, 0x000002),
        ("mpr-18514.8", 0x791283C5, 0x400000), ("mpr-18515.9", 0x6BA1FFEC, 0x400002),
        ("mpr-18522.6", 0x61D18536, 0x800000), ("mpr-18523.7", 0x61D08DC4, 0x800002),
        ("epr-18520.4", 0x1D4EC5E8, 0xC00000), ("epr-18521.5", 0xB8B3781C, 0xC00002)]),
    # 3D models read by the geometry processor
    "polygons": dict(stride=4, chunk=2, swap=False, files=[
        ("mpr-18513.16", 0x777A3633, 0x000000), ("mpr-18510.20", 0xE83DE997, 0x000002)]),
    "textures": dict(stride=4, chunk=2, swap=False, files=[
        ("mpr-18512.25", 0xD9BC7E71, 0x000000), ("mpr-18511.24", 0xCAE77A4F, 0x000002)]),
    "sound_program": dict(stride=1, chunk=1, swap=True, files=[
        ("epr-18530.30", 0xAC9C8357, 0)]),
    "sound_samples": dict(stride=1, chunk=1, swap=True, files=[
        ("mpr-18529.31", 0xF76715B1, 0x000000), ("mpr-18528.32", 0x287A2F9A, 0x200000),
        ("mpr-18527.36", 0xE6A49314, 0x400000), ("mpr-18526.37", 0x6516D9B5, 0x600000)]),
    # Model 2A video board, linked to the 315-5645 chip (purpose not known yet)
    "video_unk": dict(stride=4, chunk=1, swap=False, files=[
        ("mpr-16310.15", 0xC078A780, 0), ("mpr-16311.16", 0x452A492B, 1),
        ("mpr-16312.14", 0xA25FEF5B, 2)]),
}

# region: (source offset, length, [destination offsets])
MIRRORS = {"data": (0xC00000, 0x100000, [0xD00000, 0xE00000, 0xF00000])}

# The code ends where the TGP's program and the data tables begin (fn 0x1160 uploads 0x5d480-0x5f048)
CODE_END = 0x5D480
TGP_PROGRAM = (0x5D480, 1778)

# Routines called with `balx X, r14` that read a text string placed right after the call and return
# past it: they skip words until one whose top byte is 0 (0x43d0: loop at 0x43fc-0x4408,
# `cmpobl 0xffffff, g0` then `bx (r14)`). Several entries (0x4368, 0x436c, ...) convert a number
# first and then branch into that tail.
INLINE_TEXT = {0x43D0, 0x43EC}
INLINE_TEXT_TAIL = 0x43D4

# A task's next step is at 0xc of its record (0x36bc calls through the task list at 0x510000)
TASK_STEP = 0xC

# Host code run before the instruction at an address (src/runtime/game_hooks.h):
#  where the game has clamped a gun's x to its calibrated range, before it turns it into a screen
#  x, a wide picture gives the gun its sides back. 0x1939c / 0x19458: the sight of player 1 / 2;
#  0x19590 / 0x19680: a shot (the raw x in g1)
BEFORE = {0x1939c: "rt_gun_x(c, 0);", 0x19458: "rt_gun_x(c, 1);",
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
          # that 0 (0x3b6c4) and turned NaN, then took every shot; the corners weigh the same then (game_hooks.h)
          0x3b6ac: "rt_contacts_even(c);"}
