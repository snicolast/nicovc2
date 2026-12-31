/* What the hooks in the recompiled program call (tools/model2_game.py, BEFORE), and the switches
 * of the PC version behind them. The engine's i960_rt.h includes this file at its end, so the
 * generated code sees it: rd32, wr32, Ctx and the float helpers are that header's. */
#pragma once
#include <cmath>
#include <cstddef>
#include <vector>
#include "game_state.h"

/* A wide picture: the guns reach its sides. The game clamps a gun's x to its calibrated range
 * before it turns it into a screen x (0x19354, sights and shots); with this on, the raw x goes on instead and the
 * screen x goes beyond 0..496 (tools/model2_game.py BEFORE) */
extern bool rt_gun_wide;
inline void rt_gun_x(Ctx &c, int player) { if (rt_gun_wide) c.r[3] = rd32(vc2::GUN_X[player]); }
inline void rt_gun_shot_x(Ctx &c) { if (rt_gun_wide) c.r[3] = c.r[17]; }
/* A wide picture: scenery the game leaves out beyond the 4:3 screen (wide_scenery.cpp; the
 * picture's sides in 4:3 screen widths, 0 for none). tools/model2_game.py's BEFORE call these */
extern float rt_wide_side;
/* WORLD MAP (wide_scenery.cpp): the extra scenery from the whole stage and
 * route's world, not the neighbour stretches' lists; within rt_world_reach stretches. It reads
 * the models' points in the polygon ROM (VideoHost::start sets it) */
extern bool rt_world_map;
extern int rt_world_reach;
extern bool rt_world_known;   /* each object of a list known against the world even with rt_world_map off (tests: wide_scan.h) */
namespace model2::world { struct World; struct Prop; }
namespace world = model2::world;   /* the kit's map of a stage (docs/MODEL2_WORLD.md in NicoEngine) */
/* the world of the stage and route the work RAM has now (built again when they change), or null
 * (not in a stage); the video's too, in a replay (the ROM's lists, the RAM's stage) */
const world::World *rt_world_now();
/* WORLD MAP drawn by the renderer (SCENE DRAWN): rt_wide_scenery sends no extra scenery, only
 * screen::WORLD_SIDE where it would begin; the renderer adds the world's pieces there itself */
extern bool rt_world_host;
/* for each piece of rt_world_now()'s world, not 0: the game made a prop of it in this ride (it
 * shows it itself, or not, shot down), so it is not the scenery's to draw */
const std::vector<uint8_t> *rt_world_props();
/* PROPS TO COME (wide_scenery.cpp): the props of the ride that stand still where the game's
 * tables put them, known before the game makes them, and for each whether the renderer shows it
 * now (to come within rt_props_ahead stretches, or just made and not drawn by the game yet) */
const std::vector<world::Prop> *rt_props_to_come();
const std::vector<uint8_t> *rt_props_to_come_shown();
extern int rt_props_ahead;   /* (tests: VC2_PROPS_AHEAD; 0: none) */
/* how many stretches away a piece the renderer adds may be: as the usual wide picture's extra
 * scenery, the stretches next to this one (rt_world_near: 1, or 2 for a very wide picture);
 * rt_world_far, when not 0, instead (tests: VC2_WORLD_FAR) */
extern int rt_world_far;
int rt_world_near();
int rt_world_side_reach();
extern const uint32_t *rt_polygon_rom;
extern size_t rt_polygon_words;
void rt_wide_scenery(Ctx &c);
void rt_wide_prop_view(Ctx &c);
void rt_wide_prop_hit(Ctx &c);
void rt_wide_screen_box(Ctx &c);
void rt_wide_intro_begin(Ctx &c);
void rt_wide_intro_scenery(Ctx &c);
/* STEADY TURNS: a vehicle on a route keeps its heading through the one-frame slip where the route
 * changes stretch (steady_turns.cpp; tools/model2_game.py's BEFORE call these) */
extern bool rt_steady_turns;
void rt_turn_heading(Ctx &c);
void rt_turn_lean(Ctx &c);
void rt_turn_path(Ctx &c);

/* ROM bug (issue #66): 0x3b464 moves a shot object that tumbles (a box on the ship's bridge), from
 * the corners that touch (mask in r11, up to 8). Each corner gets a weight (0x50e000[i]), their sum
 * is in g2, and 0x3b6c4 divides each weight by that sum to find the point it pushes from. Corners
 * that touch in opposite pairs weigh +w and -w: the sum is 0, the division gives infinities, and
 * from then on the object's place is NaN, so every shot "hits" it first and the enemy behind it
 * can no longer be shot. Four touching corners can also add up to 0 but for the rounding of floats
 * (issue #87: -3e-8 for weights of about 0.5): the point is then millions of units away and the
 * place NaN a frame later. Run before 0x3b6ac: when the sum is 0 or that small next to the weights
 * themselves, the corners weigh the same (their middle point, as the weights of opposite corners mean) */
inline void rt_contacts_even(Ctx &c)
{
  double size = 0.0;
  for (int i = 0; i < 8; i++)
    if (c.r[11] >> i & 1) size += std::fabs(as_f(rd32(0x50e000 + 4 * uint32_t(i))));
  if (std::fabs(as_f(c.r[18])) > 1e-5 * size) return;
  int n = 0;
  for (int i = 0; i < 8; i++)
    if (c.r[11] >> i & 1) { wr32(0x50e000 + 4 * uint32_t(i), f_bits(1.0)); n++; }
  if (n) c.r[18] = f_bits(double(n));
}
