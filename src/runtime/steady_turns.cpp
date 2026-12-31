/* STEADY TURNS: a vehicle that follows a route no longer swings round for one frame where its
 * route changes stretch (tools/model2_game.py BEFORE, game_hooks.h).
 *
 * 0x44b9c moves such a vehicle (the van at the far end of the street of stage 1, area 2, and the
 * like) and turns it as its route goes: it stores the heading the TGP works out (0x2e of the
 * object; 65536 a turn), then the heading's change since the frame before in a history of four
 * (0x7c of the vehicle's entry at 0x5c5000) whose average is how much the vehicle leans
 * (0x30, the roll). Where the route changes stretch the TGP's heading is off by about a quarter
 * of a turn for one frame and comes back the frame after: the van turns 94 degrees and back,
 * and the two big changes in the history then lean it by 23 degrees to one side and to the
 * other over the next frames. The cabinet does the same (MAME's i960 interpreter gives the same
 * memory, frame for frame): it is the game's own slip, gone in 1/60 s on the cabinet and drawn
 * stretched between frames by MOTION SMOOTH.
 *
 * With this on (the window, both editions; vcop2_headless --steady-turns):
 *
 *  - a heading that jumps more than JUMP from the one before keeps the one before for that
 *    frame. A second jump in a row is taken: a vehicle that does turn that fast, or one put down
 *    again elsewhere, is only one frame late. A vehicle with no heading yet (0: just put on its
 *    route) takes its first one at once;
 *  - a change of heading of more than JUMP does not go into the lean's history.
 *
 * A vehicle that follows a path of points instead (0x25a90 and two like it: the van of stage 1
 * that turns off into the docks) is put on its path's point of the frame and turned toward the
 * next one (0x2e), and leans by twice the change of heading (0x30). Its path has a point every
 * frame but turns only every other one (two points in a line, then a turn): the van turned a
 * degree, then none, and leaned two degrees, then none, frame after frame; seen at 60 frames a
 * second, the van shook, its outline doubled. With STEADY TURNS on:
 *
 *  - its heading is the one between this frame's and the previous frame's (half a frame late),
 *    so that it turns by the same in every frame, unless the two are more than JUMP apart;
 *  - it leans by twice the change of that heading, the same in every frame.
 *
 * It changes the game's memory (these headings only): the tests that compare it with the
 * cabinet run without it. */
#include "i960_rt.h"
#include "bus.h"
#include "model2_board.h"
#include <unordered_map>

bool rt_steady_turns = false;

namespace {

constexpr int32_t JUMP = 0x1000;                 /* 22.5 degrees in a frame */

struct Turn
{
  uint64_t moved = 0;                            /* the frame 0x44b9c last turned it in, + 1 (0: never) */
  bool kept = false;                             /* its heading was kept then */
};
std::unordered_map<uint32_t, Turn> turns;        /* by object */

struct PathTurn
{
  uint64_t frame = 0;                            /* the frame it was put on its path in, + 1 */
  uint16_t heading = 0;                          /* the heading its path gave it then */
};
std::unordered_map<uint32_t, PathTurn> path_turns;   /* by object */

int32_t change(uint32_t to, uint32_t from) { return int16_t(uint16_t(to - from)); }

}

/* 0x44cd4 (stis r12, 0x2e(g13)): r12 the new heading, r11 the one before */
void rt_turn_heading(Ctx &c)
{
  if (!rt_steady_turns) return;
  const uint64_t now = bus_board().frames + 1;
  Turn &t = turns[c.r[29]];
  const bool kept_before = t.kept && t.moved != 0 && now - t.moved <= 4;
  const int32_t d = change(c.r[12], c.r[11]);
  const bool keep = int16_t(c.r[11]) != 0 && !kept_before && (d > JUMP || d < -JUMP);
  if (keep) c.r[12] = c.r[11];
  t.moved = now;
  t.kept = keep;
}

/* 0x44cec (stis r12, 0x7c(r7)[r13]): r12 the change of heading that goes in the lean's history */
void rt_turn_lean(Ctx &c)
{
  if (!rt_steady_turns) return;
  const int32_t d = int16_t(uint16_t(c.r[12]));
  if (d > JUMP || d < -JUMP) c.r[12] = 0;
}

/* 0x257d0, 0x25bd0, 0x3f19c (stis r12, 0x30(g13)): the path's heading is in 0x2e(g13), the
 * heading of the frame before in r11 (as it was stored: STEADY TURNS's own), and r12 is twice the
 * change, the lean */
void rt_turn_path(Ctx &c)
{
  if (!rt_steady_turns) return;
  const uint64_t now = bus_board().frames + 1;
  const uint32_t at = c.r[29] + 0x2e;
  const uint16_t path = uint16_t(rd16(at)), before = uint16_t(c.r[11]);
  PathTurn &t = path_turns[c.r[29]];
  const bool fresh = t.frame == 0 || now - t.frame != 1;
  const int32_t d = change(path, t.heading);
  const uint16_t heading = fresh || d > JUMP || d < -JUMP ? path : uint16_t(t.heading + d / 2);
  t.frame = now;
  t.heading = path;
  wr16(at, heading);
  c.r[12] = uint32_t(2 * change(heading, before));
}
