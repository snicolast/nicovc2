/* Runtime for the recompiled i960 code (tools/recomp.py).
 *
 * The CPU state lives in Ctx. Semantics follow MAME's i960 core
 * (src/devices/cpu/i960/i960.cpp, BSD-3-Clause, Farfetch'd and R. Belmont):
 * the local register cache (do_call / do_ret), condition codes in AC bits 0-2,
 * single-precision values computed in double and stored back as float.
 * Memory goes through mem_read / mem_write, which the host provides. */
#pragma once
#include <vector>
#include <bit>
#include <cmath>
#include <cstdint>
#include "model2_burst.h"
#include "game_state.h"

enum { PFP = 0, SP = 1, RIP = 2, G14 = 30, FP = 31 };
enum { RCACHE_SIZE = 4 };

struct Ctx
{
  uint32_t r[32] = {};
  uint32_t ac = 0, pc = 0x001f2002, ip = 0;
  uint32_t sat = 0, prcb = 0;
  double fp[4] = {};
  uint32_t rcache[RCACHE_SIZE][16] = {};
  uint32_t rcache_frame[RCACHE_SIZE] = {};
  int rcache_pos = 0;
  uint32_t icr = 0xff000000;
  int irq_line_state[4] = {};
  int immediate_irq = 0, immediate_vector = 0, immediate_pri = 0;
  uint64_t insns = 0;          /* instructions executed, counted per block */
  uint64_t next_event = ~0ull; /* rt_event is called at back branches once insns reach this */
};

/* ---- host interface ---- */
uint32_t mem_read(uint32_t a, int bytes);
void mem_write(uint32_t a, uint32_t v, int bytes);

using GenFn = void (*)(Ctx &);
GenFn rt_lookup(uint32_t addr);            /* generated: address -> function, or nullptr */
[[noreturn]] void rt_missing(Ctx &c, uint32_t target, uint32_t from);
extern void (*rt_missing_hook)(const char *message);   /* called before the program ends */
void rt_event(Ctx &c, uint32_t at);
void rt_synmov(Ctx &c, uint32_t dst, uint32_t src, int words);
void rt_flushreg(Ctx &c);
void rt_ret(Ctx &c);
/* interrupts (MAME execute_set_input, check_immediate_irqs, check_pending_irqs, take_interrupt) */
void rt_set_input(Ctx &c, int line, int state);
void rt_check_immediate(Ctx &c);
void rt_check_pending(Ctx &c);

/* ---- memory (unaligned accesses go byte by byte, as in MAME) ----
 * Plain ROM and RAM straight from the host's page table (memory.h), the rest through
 * mem_read / mem_write: the same bytes, without two calls for each one */
extern const uint8_t *rt_read_page[0x10000];
extern uint8_t *rt_write_page[0x10000];
inline uint32_t rd8(uint32_t a)
{
  if (const uint8_t *p = rt_read_page[a >> 16]) return p[a & 0xffff];
  return mem_read(a, 1) & 0xff;
}
inline uint32_t rd16(uint32_t a)
{
  if (a & 1) return rd8(a) | (rd8(a + 1) << 8);
  if (const uint8_t *p = rt_read_page[a >> 16]) { p += a & 0xffff; return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
  return mem_read(a, 2) & 0xffff;
}
inline uint32_t rd32(uint32_t a)
{
  if (a & 3) return rd8(a) | (rd8(a + 1) << 8) | (rd8(a + 2) << 16) | (rd8(a + 3) << 24);
  if (const uint8_t *p = rt_read_page[a >> 16])
  { p += a & 0xffff; return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
  return mem_read(a, 4);
}
/* A wide picture: the guns reach its sides. The game clamps a gun's x to its calibrated range
 * before it turns it into a screen x (0x19354, sights and shots); with this on, the raw x goes on instead and the
 * screen x goes beyond 0..496 (tools/recomp.py HOOKS) */
extern bool rt_gun_wide;
inline void rt_gun_x(Ctx &c, int player) { if (rt_gun_wide) c.r[3] = rd32(vc2::GUN_X[player]); }
inline void rt_gun_shot_x(Ctx &c) { if (rt_gun_wide) c.r[3] = c.r[17]; }
/* A wide picture: scenery the game leaves out beyond the 4:3 screen (wide_scenery.cpp; the
 * picture's sides in 4:3 screen widths, 0 for none). tools/recomp.py HOOKS call these */
extern float rt_wide_side;
/* WORLD MAP (wide_scenery.cpp, src/world/world.h): the extra scenery from the whole stage and
 * route's world, not the neighbour stretches' lists; within rt_world_reach stretches. It reads
 * the models' points in the polygon ROM (VideoHost::start sets it) */
extern bool rt_world_map;
extern int rt_world_reach;
extern bool rt_world_known;   /* each object of a list known against the world even with rt_world_map off (tests: wide_scan.h) */
namespace world { struct World; struct Prop; }
/* the world of the stage and route the work RAM has now (built again when they change), or null
 * (not in a stage); the video's too, in a replay (the ROM's lists, the RAM's stage) */
const world::World *rt_world_now();
/* WORLD MAP drawn by the renderer (SCENE DRAWN): rt_wide_scenery sends no extra scenery, only
 * screen::WORLD_SIDE where it would begin; the renderer adds the world's pieces there itself */
extern bool rt_world_host;
/* for each instance of rt_world_now()'s world, not 0: the game made a prop of it in this ride (it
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
 * changes stretch (steady_turns.cpp; tools/recomp.py HOOKS call these) */
extern bool rt_steady_turns;
void rt_turn_heading(Ctx &c);
void rt_turn_lean(Ctx &c);
void rt_turn_path(Ctx &c);
inline void wr8(uint32_t a, uint32_t v)
{
  if (uint8_t *p = rt_write_page[a >> 16]) { p[a & 0xffff] = uint8_t(v); return; }
  mem_write(a, v & 0xff, 1);
}
inline void wr16(uint32_t a, uint32_t v)
{
  if (a & 1) { wr8(a, v); wr8(a + 1, v >> 8); return; }
  if (uint8_t *p = rt_write_page[a >> 16]) { p += a & 0xffff; p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); return; }
  mem_write(a, v & 0xffff, 2);
}
inline void wr32(uint32_t a, uint32_t v)
{
  if (a & 3) { wr8(a, v); wr8(a + 1, v >> 8); wr8(a + 2, v >> 16); wr8(a + 3, v >> 24); return; }
  if (uint8_t *p = rt_write_page[a >> 16])
  { p += a & 0xffff; p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24); return; }
  mem_write(a, v, 4);
}
/* ldl/ldt/ldq and stl/stt/stq: the address only advances inside burst regions */
inline void ldn(Ctx &c, uint32_t a, int reg, int n)
{
  for (int i = 0; i < n; i++) { bool b = model2_burst(a); c.r[reg + i] = rd32(a); if (b) a += 4; }
}
inline void stn(Ctx &c, uint32_t a, int reg, int n)
{
  for (int i = 0; i < n; i++) { bool b = model2_burst(a); wr32(a, c.r[reg + i]); if (b) a += 4; }
}

/* ---- condition codes ---- */
inline void cmp_s(Ctx &c, int32_t a, int32_t b) { c.ac = (c.ac & ~7u) | (a < b ? 4 : a == b ? 2 : 1); }
inline void cmp_u(Ctx &c, uint32_t a, uint32_t b) { c.ac = (c.ac & ~7u) | (a < b ? 4 : a == b ? 2 : 1); }
inline void concmp_s(Ctx &c, int32_t a, int32_t b) { c.ac = (c.ac & ~7u) | (a <= b ? 2 : 1); }
inline void concmp_u(Ctx &c, uint32_t a, uint32_t b) { c.ac = (c.ac & ~7u) | (a <= b ? 2 : 1); }
inline void cmp_d(Ctx &c, double a, double b)
{
  c.ac &= ~7u;
  if (a < b) c.ac |= 4; else if (a == b) c.ac |= 2; else if (a > b) c.ac |= 1;
}

/* ---- floating point (MAME get_1_rif / set_rif) ---- */
inline double as_f(uint32_t v) { return std::bit_cast<float>(v); }
inline uint32_t f_bits(double d) { return std::bit_cast<uint32_t>(float(d)); }
inline double fplit(const Ctx &c, int idx) { return idx < 4 ? c.fp[idx] : idx == 0x16 ? 1.0 : 0.0; }
inline double round_to_int(const Ctx &c, double v)
{
  switch ((c.ac >> 30) & 3) { case 0: return std::round(v); case 1: return std::floor(v);
                              case 2: return std::ceil(v); default: return std::trunc(v); }
}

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

/* ---- calls (MAME do_call / do_ret_0) ---- */
inline void rt_call(Ctx &c, uint32_t ret_ip, int type = 0, uint32_t stack = 0)
{
  c.r[RIP] = ret_ip;
  if (c.rcache_pos >= RCACHE_SIZE)
  {
    uint32_t f = c.r[FP] & ~0x3fu;
    for (int i = 0; i < 16; i++) wr32(f + 4 * i, c.r[i]);
  }
  else
  {
    for (int i = 0; i < 16; i++) c.rcache[c.rcache_pos][i] = c.r[i];
    c.rcache_frame[c.rcache_pos] = c.r[FP] & ~0x3fu;
  }
  c.rcache_pos++;
  c.r[PFP] = (c.r[FP] & ~7u) | uint32_t(type);
  if (type == 7) c.r[SP] = stack;                 /* interrupts run on the passed-in stack */
  c.r[FP] = (c.r[SP] + 63) & ~63u;
  c.r[SP] = c.r[FP] + 64;
}

inline void rt_ret0(Ctx &c)
{
  c.r[FP] = c.r[PFP] & ~0x3fu;
  c.rcache_pos--;
  if (c.rcache_pos >= RCACHE_SIZE || c.rcache_pos < 0)
  {
    for (int i = 0; i < 16; i++) c.r[i] = rd32(c.r[FP] + 4 * i);
    if (c.rcache_pos < 0) c.rcache_pos = 0;
  }
  else
    for (int i = 0; i < 16; i++) c.r[i] = c.rcache[c.rcache_pos][i];
  c.ip = c.r[RIP];
}

/* Calls a generated function by address; the callee leaves in c.ip where to go next. */
inline void rt_dispatch(Ctx &c, uint32_t target, uint32_t from)
{
  GenFn f = rt_lookup(target);
  if (!f) rt_missing(c, target, from);
  f(c);
}

/* counts one instruction; with -DRT_TRACE it also prints its address inside a window */
#ifdef RT_TRACE
extern uint64_t rt_trace_from, rt_trace_to;
void rt_trace(Ctx &c, uint32_t a);
#define I(a) do { c.insns++; if (c.insns >= rt_trace_from && c.insns <= rt_trace_to) rt_trace(c, (a)); } while (0)
#else
#define I(a) (c.insns++)
#endif

/* at a taken back branch: `to` is where execution continues (the interrupted IP) */
#define POLL(c, to) do { if ((c).insns >= (c).next_event) rt_event((c), (to)); } while (0)
