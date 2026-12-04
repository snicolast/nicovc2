/* Scenery for the sides of a wide picture (tools/recomp.py HOOKS, i960_rt.h).
 *
 * Virtua Cop 2 does not test what the camera sees for most of its scenery: the stage data says
 * it. Each stage and route (0x502010, 0x5060ec) is cut in stretches of the camera's ride
 * (0x50a06c, moved on at the times of the table at 0xca378), and each stretch has
 *
 *  - a list of the fixed scenery (table 0x63374; 24-byte entries: model, angles, x y z; -1 ends
 *    it), which 0x1d6b8 sends every frame, all of it;
 *  - a list of the stretch's props (table 0x8c87c: shutters, cans, boxes, things to shoot),
 *    which 0x1d7b8 puts in the object slots at 0x500804 when the stretch begins. A prop shows
 *    while 0x1e508 finds it close enough to where the camera looks: the angle between them,
 *    seen from above, within a limit of its own (0x1364 of its slot; the shutters of the green
 *    building of stage 1: 20 degrees).
 *
 *  - characters and things made like them (enemies, stacks of barrels or crates; 0x500800) are
 *    drawn only while the point they stand at is on the screen or near it: 0x27980 puts it on
 *    the screen and tests it against a box (0xa8d50: x -50 to 546, y -70 to 454).
 *
 * All are made for the cabinet's 4:3 screen, so in a wider picture things go missing at the
 * sides. With a wide picture:
 *
 *  - after its list, the entries of the lists of the stretches before and after (one at each
 *    side; two for a picture wider than 16:9) that are not in it are sent too, between two
 *    marks of the geometrizer (screen::EXTRA_BEGIN / EXTRA_END), each object after one with its
 *    number (screen::EXTRA_ID). Model2Video keeps an object of them only if none of it reaches
 *    the 4:3 screen: those lists also hold things the game swaps (a door shut and open, a sign)
 *    and dresses again (another building where the 4:3 screen does not see the first one), and
 *    the 4:3 picture stays the game's own. One that showed beside the 4:3 screen and reaches
 *    it as the camera turns stays, at the sides only, until the game's own list has it; so does
 *    one the game's own list had the frame before (screen::EXTRA_WAS_OWN), going out of sight at
 *    the side as its stretch ends. An entry that stands where a prop of the game's stands, the
 *    same model, is not sent, then or later in the ride: there the game made the thing a prop
 *    (FILE 2's green monitors over the desks: scenery in one stretch, things to shoot in the
 *    next), and the prop shows it as it is: shot to pieces, it is gone, and the scenery's copy
 *    would come back at the side. They are sent from here, not by the game's code, so the game runs as it does without them (the
 *    same instructions, the same random numbers);
 *  - a prop's limit widens as the picture, and some more: the tangent of its angle grows as the
 *    width, times PROP_MARGIN (a prop is no point: it reaches past the angle of its middle). A
 *    prop shown only so is drawn but cannot be shot (rt_wide_prop_hit);
 *  - the characters' box widens as the picture, and by its own margin again.
 *
 * A stage's intro (the camera turning around the players' car) draws its scenery otherwise:
 * 0x30eb0 sends a list of its own every frame. Stage 1's has three, one after another as the
 * camera turns, each without what the 4:3 screen does not see then, so in a wide picture
 * buildings went and came at once at the sides; the lists before and after the one it sends are
 * sent too, as extra scenery as above.
 *
 * Still left out: what the game takes away or puts in at a time of its own (a prop when a
 * stretch begins, a character when it comes on), which can appear or go at the far side, and
 * the scenery of another stretch on the 4:3 screen itself, which the game's picture keeps out
 * until its stretch begins. */
#include "i960_rt.h"
#include "../common/screen.h"
#include "../world/world.h"
#include "../world/view.h"
#include "../world/m2_model.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <unordered_set>
#include <vector>

float rt_wide_side = 0.f;
bool rt_world_map = false;
bool rt_world_known = false;
bool rt_world_host = false;
int rt_world_reach = 6;
int rt_world_far = 0;
const uint32_t *rt_polygon_rom = nullptr;
size_t rt_polygon_words = 0;

namespace {

constexpr uint32_t STAGE = 0x502010, ROUTE = 0x5060ec, STRETCH = 0x50a06c;
constexpr uint32_t SCENERY_LISTS = 0x63374, STRETCH_ENDS = 0xca378;
constexpr uint32_t LAST_STRETCH = 20000;                 /* the frame table's end */
constexpr double PROP_MARGIN = 1.4;                       /* a prop's angle, more than the picture's */
constexpr uint32_t MODELS = 0x200000, LAST_MODEL = 0xbb2;  /* the models' table (16 bytes each) */
constexpr int ENTRY = 24, MAX_ENTRIES = 1024;
constexpr int G10 = 26, G11 = 27, G12 = 28;   /* the geometrizer, the TGP's FIFO and its index */
constexpr int G13 = 29;                       /* the object a handler works on */

constexpr uint32_t PROP_SLOTS = 0x500804, PROP_COUNT = 0x50a00c, PROP_SIZE = 0x1800, MAX_PROPS = 64;
constexpr uint32_t PROP_HANDLER = 0xc, PROP_X = 0x14, PROP_MODEL = 0x60;   /* in a prop's slot */
/* how near a prop stands to an entry of the same model to be it: x and z as the entry's (the
 * stage's data puts both at the same place), y near (a monitor hangs about 1 lower) */
constexpr float PROP_SAME_XZ = 0.05f, PROP_SAME_Y = 2.f;

/* the props (their slots' addresses) a wide picture shows and the 4:3 screen would not, as
 * 0x1e508 found them last */
std::unordered_set<uint32_t> wide_only_props;

bool in_rom(uint32_t a) { return a >= 0x10000 && a < 0x200000 && !(a & 3); }

/* ---- fixed scenery ---------------------------------------------------------------------- */

struct Entry
{
  uint32_t w[6];   /* model, angles (y | x << 16), angle z, x y z */
  bool operator==(const Entry &o) const { return !memcmp(w, o.w, sizeof w); }
};

/* A list's entries; an address outside the program ROM is no list */
std::vector<Entry> entries(uint32_t list)
{
  std::vector<Entry> out;
  for (uint32_t a = list; in_rom(a) && rd32(a) != 0xffffffffu && out.size() < MAX_ENTRIES; a += ENTRY)
  {
    Entry e;
    for (int i = 0; i < 6; i++) e.w[i] = rd32(a + 4 * i);
    out.push_back(e);
  }
  return out;
}

uint32_t list_of(uint32_t stage, uint32_t route, uint32_t stretch)
{
  const uint32_t t = rd32(SCENERY_LISTS + 4 * stage);
  if (!in_rom(t)) return 0;
  const uint32_t r = rd32(t + 4 * route);
  if (!in_rom(r)) return 0;
  const uint32_t l = rd32(r + 4 * stretch);
  return in_rom(l) ? l : 0;
}

/* Whether the stretch after `stretch` exists: the frame its stretch ends at is in the table */
bool has_next(uint32_t stage, uint32_t route, uint32_t stretch)
{
  const uint32_t t = rd32(STRETCH_ENDS + 4 * stage);
  if (!in_rom(t)) return false;
  const uint32_t r = rd32(t + 4 * route);
  return in_rom(r) && rd32(r + 4 * stretch) < LAST_STRETCH;
}

/* The TGP's matrix now written into the geometrizer's list (its "matrix write"): 0x160a4's way */
void send_matrix(Ctx &c)
{
  const uint32_t geo = c.r[G10], fifo = c.r[G11] + c.r[G12];
  wr32(geo + 0xb0, 0);
  wr32(fifo, 0x1a003434);
  const uint32_t at = rd32(geo + 0x2008);
  wr32(geo + 0x1008, at + 0x30);
  wr32(fifo, at);
  rd32(fifo);
}

/* What 0x160a4 sends for a model, once the TGP has the object's matrix on its stack: the TGP
 * writes the camera's product of it into the geometrizer's list, then the model's words follow */
void send_model(Ctx &c, uint32_t model)
{
  const uint32_t geo = c.r[G10];
  send_matrix(c);
  wr32(geo + 0x10, 0);
  uint32_t a = geo + c.r[G12];
  for (int k = 0; k < 4; k++)
  {
    const bool burst = model2_burst(a);
    wr32(a, rd32(MODELS + 16 * model + 4 * k));
    if (burst) a += 4;
  }
}

/* What 0x1d6b8 sends for an entry: the TGP's matrix pushed, moved and turned, the model, popped */
void send_entry(Ctx &c, const Entry &e)
{
  const uint32_t fifo = c.r[G11] + c.r[G12];
  const uint32_t model = e.w[0], y = e.w[1] & 0xffff, x = e.w[1] >> 16, z = e.w[2];
  if (int32_t(model) < 0 || model > LAST_MODEL) return;               /* 0x160a4's check */
  wr32(fifo, 0x800101);
  wr32(fifo, 0x3000606);
  for (int k = 3; k < 6; k++) wr32(fifo, e.w[k]);
  if (z) { wr32(fifo, 0x5000a0a); wr32(fifo, z); }
  if (x) { wr32(fifo, 0x4800909); wr32(fifo, x); }
  if (y) { wr32(fifo, 0x4000808); wr32(fifo, y); }
  send_model(c, model);
  wr32(fifo, 0x1000202);
}

/* Which entry it is, from one frame to the next (any of the lists it is in) */
uint32_t entry_id(const Entry &e)
{
  uint32_t h = 2166136261u;
  for (uint32_t w : e.w) h = (h ^ w) * 16777619u;
  return h ^ h >> 19;
}

int neighbours() { return rt_wide_side <= 0.f ? 0 : rt_wide_side <= 0.2f ? 1 : 2; }

/* Sends the entries of `extra` that are not in `own`, as the extra scenery (screen::EXTRA_BEGIN),
 * each with send(); `was_own`: the game's own list had them the frame before */
template <typename Send>
void send_extras(Ctx &c, const std::vector<Entry> &own, const std::vector<Entry> &extra, const std::vector<Entry> &before, Send send)
{
  bool begun = false;
  for (const Entry &e : extra)
  {
    if (std::find(own.begin(), own.end(), e) != own.end()) continue;
    if (!begun) wr32(c.r[G10], screen::EXTRA_BEGIN), begun = true;   /* NOPs of the geometrizer's */
    const bool was_own = std::find(before.begin(), before.end(), e) != before.end();
    wr32(c.r[G10], screen::EXTRA_ID | (was_own ? screen::EXTRA_WAS_OWN : 0) | (entry_id(e) & screen::EXTRA_ID_MASK));
    send(e);
  }
  if (begun) wr32(c.r[G10], screen::EXTRA_END);
}

/* The entries of the stretches' lists the game made props of (entry_id), in this ride: once a
 * prop stood at an entry's place, its model the entry's, the entry is the game's prop's to show
 * (or not, shot down) until the stage or the route changes, or the stretches go back (a new game) */
std::unordered_set<uint32_t> prop_entries;
uint32_t prop_stage = ~0u, prop_route = ~0u, prop_stretch = 0;

void find_prop_entries(uint32_t stage, uint32_t route, uint32_t stretch, const std::vector<Entry> &extra)
{
  if (stage != prop_stage || route != prop_route || stretch < prop_stretch) prop_entries.clear();
  prop_stage = stage, prop_route = route, prop_stretch = stretch;
  const uint32_t slots = rd32(PROP_SLOTS), count = std::min(rd32(PROP_COUNT), MAX_PROPS);
  if (slots < 0x500000 || slots + count * PROP_SIZE > 0x600000) return;
  for (uint32_t i = 0; i < count; i++)
  {
    const uint32_t slot = slots + i * PROP_SIZE;
    if (!rd32(slot + PROP_HANDLER)) continue;
    const uint32_t model = rd32(slot + PROP_MODEL);
    if (model > LAST_MODEL) continue;
    const float x = as_f(rd32(slot + PROP_X)), y = as_f(rd32(slot + PROP_X + 4)), z = as_f(rd32(slot + PROP_X + 8));
    for (const Entry &e : extra)
      if (e.w[0] == model && std::fabs(as_f(e.w[3]) - x) < PROP_SAME_XZ && std::fabs(as_f(e.w[5]) - z) < PROP_SAME_XZ
          && std::fabs(as_f(e.w[4]) - y) < PROP_SAME_Y)
        prop_entries.insert(entry_id(e));
  }
}

/* ---- WORLD MAP (src/world/world.h) ---------------------------------------------------------
 * The stretches' lists of the stage and route put together into one world: the extra scenery
 * is then what of it the camera can see that the game's own list has not, one of each set of
 * alternatives (another dressing of a place, a copy nudged a little), within rt_world_reach
 * stretches, instead of the lists of the stretches next to this one only. */

constexpr uint32_t MODELS_ROM = 0x024c8000;             /* the models' table in the data ROM (MODELS is its copy) */
constexpr uint32_t EYE = 0x506054, TURN = 0x506090;   /* the camera: its place, its yaw (high half, a whole turn = 0x10000) */
constexpr double PI = 3.14159265358979323846;            /* (MSVC has no M_PI) */
constexpr double WORLD_VIEW = 35.0;                   /* half the 4:3 screen's angle across, more than it is (zooms: less) */
constexpr double WORLD_MARGIN = 1.3;

struct Ride
{
  uint32_t stage = ~0u, route = ~0u;
  world::World map;
  std::vector<Entry> entry;   /* each instance's */
  std::vector<uint8_t> prop;  /* each instance's: the game made a prop of it (rt_world_props) */
};
Ride ride;

/* An entry as a placement. 0x1d6b8 moves the TGP's matrix to its place and turns it about z by
 * word 2, about the up axis (y) by the high half of word 1 and about x by its low half, a whole
 * turn 0x10000 (checked against the matrices of a ride's own scenery, all the routes):
 *   about x: y' = y cos + z sin, z' = -y sin + z cos
 *   about y: x' = x cos - z sin, z' = x sin + z cos
 *   about z: x' = x cos + y sin, y' = -x sin + y cos */
world::Placement placement(const Entry &e, world::Box &box)
{
  world::Placement p;
  p.model = e.w[0];
  p.tag = 1469598103934665603ull;
  for (uint32_t w : e.w) p.tag = (p.tag ^ w) * 1099511628211ull;
  box = world::Box();
  if (e.w[0] > LAST_MODEL || !rt_polygon_rom) return p;
  const uint32_t oba = rd32(MODELS_ROM + 16 * e.w[0] + 12);   /* (the ROM's: the RAM's copy is not there yet at a stage's start) */
  if (!(oba & 0x00800000)) return p;                                   /* (polygon RAM: none in the lists) */
  box = world::model2_box(rt_polygon_rom, rt_polygon_words, oba & 0x7fffff);
  const auto turn = [](uint32_t angle, double &c, double &s) { const double a = (angle & 0xffff) * (2.0 * PI / 65536.0); c = std::cos(a), s = std::sin(a); };
  double cx, sx, cy, sy, cz, sz;
  turn(e.w[1], cx, sx), turn(e.w[1] >> 16, cy, sy), turn(e.w[2], cz, sz);
  const double rx[3][3] = {{1, 0, 0}, {0, cx, sx}, {0, -sx, cx}}, ry[3][3] = {{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}}, rz[3][3] = {{cz, sz, 0}, {-sz, cz, 0}, {0, 0, 1}};
  double zy[3][3] = {};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
      for (int k = 0; k < 3; k++) zy[i][j] += rz[i][k] * ry[k][j];
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
    {
      double v = 0;
      for (int k = 0; k < 3; k++) v += zy[i][k] * rx[k][j];
      p.pose.r[i][j] = float(v);
    }
  p.pose.t = {float(as_f(e.w[3])), float(as_f(e.w[4])), float(as_f(e.w[5]))};
  return p;
}

void build_ride(uint32_t stage, uint32_t route)
{
  ride = Ride{};
  ride.stage = stage, ride.route = route;
  world::Builder b;
  std::vector<std::pair<uint64_t, Entry>> tagged;
  for (uint32_t k = 0; k < 256; k++)
  {
    if (const uint32_t l = list_of(stage, route, k))
      for (const Entry &e : entries(l))
      {
        world::Box box;
        const world::Placement p = placement(e, box);
        b.add(int(k), p, box);
        tagged.push_back({p.tag, e});
      }
    if (!has_next(stage, route, k)) break;
  }
  ride.map = b.build();
  for (const world::Instance &in : ride.map.instances)
    for (const auto &t : tagged)
      if (t.first == in.place.tag) { ride.entry.push_back(t.second); break; }
  ride.prop.assign(ride.map.instances.size(), 0);
}

/* The entries the world adds at this stretch, seen by the camera of the RAM */
std::vector<Entry> world_extras(uint32_t stage, uint32_t route, uint32_t stretch)
{
  if (stage != ride.stage || route != ride.route) build_ride(stage, route);
  world::Camera cam;
  const world::Vec3 eye{float(as_f(rd32(EYE))), float(as_f(rd32(EYE + 4))), float(as_f(rd32(EYE + 8)))};
  const double yaw = (rd32(TURN) >> 16) * (2.0 * PI / 65536.0);
  const float c = float(std::cos(yaw)), s = float(std::sin(yaw));
  /* looking along (sin, 0, cos) */
  cam.to_camera.r[0][0] = c, cam.to_camera.r[0][1] = 0.f, cam.to_camera.r[0][2] = -s;
  cam.to_camera.r[1][0] = 0.f, cam.to_camera.r[1][1] = 1.f, cam.to_camera.r[1][2] = 0.f;
  cam.to_camera.r[2][0] = s, cam.to_camera.r[2][1] = 0.f, cam.to_camera.r[2][2] = c;
  cam.to_camera.t = {-(c * eye.x - s * eye.z), -eye.y, -(s * eye.x + c * eye.z)};
  cam.tan_x = float(std::tan(WORLD_VIEW * PI / 180.0) * (1.0 + 2.0 * rt_wide_side) * WORLD_MARGIN);
  cam.tan_y = 1e3f;                                                    /* (no pitch: up and down all kept) */
  cam.near_z = -4.f;                                                   /* what stands right beside the camera */
  std::vector<Entry> out;
  static const bool nocull = getenv("VC2_WORLD_NOCULL") != nullptr;   /* (tests) */
  for (int i : world::select(ride.map, int(stretch), nocull ? nullptr : &cam, {rt_world_reach, false, false})) out.push_back(ride.entry[size_t(i)]);
  return out;
}

}  // namespace

/* WORLD MAP: see i960_rt.h */
const std::vector<uint8_t> *rt_world_props() { return &ride.prop; }
int rt_world_near() { return neighbours(); }
int rt_world_side_reach() { return rt_world_far > 0 ? rt_world_far : neighbours(); }

const world::World *rt_world_now()
{
  const uint32_t stage = rd32(STAGE), route = rd32(ROUTE);
  if (stage > 5 || route > 7) return nullptr;
  if (stage != ride.stage || route != ride.route) build_ride(stage, route);
  return &ride.map;
}

namespace {

/* ---- the intros' scenery (0x30eb0) ------------------------------------------------------ */

constexpr int G6 = 22;
constexpr uint32_t INTRO_LISTS = 0xca714;                 /* 3 lists for each stage (12 bytes) */
constexpr uint32_t INTRO_TIME = 0x50a2cc;                 /* the intro's frames */
uint32_t intro_stage = 0, intro_time = 0;

/* An intro list's entry (20 bytes: model, x y z, a turn about x in the halfword after), as an
 * Entry: model, turn, ~0 (none of the stretches' lists), x y z */
std::vector<Entry> intro_entries(uint32_t list)
{
  std::vector<Entry> out;
  for (uint32_t a = list; in_rom(a) && rd32(a) != 0xffffffffu && out.size() < MAX_ENTRIES; a += 20)
    out.push_back(Entry{{rd32(a), uint32_t(int32_t(int16_t(rd32(a + 16) & 0xffff))), 0xffffffffu, rd32(a + 4), rd32(a + 8), rd32(a + 12)}});
  return out;
}

/* What 0x30eb0 sends for an entry */
void send_intro_entry(Ctx &c, const Entry &e)
{
  const uint32_t fifo = c.r[G11] + c.r[G12];
  const uint32_t model = e.w[0];
  if (int32_t(model) < 0 || model > LAST_MODEL) return;               /* 0x160a4's check */
  wr32(fifo, 0x800101);
  wr32(fifo, 0x3000606);
  for (int k = 3; k < 6; k++) wr32(fifo, e.w[k]);
  wr32(fifo, 0x4800909); wr32(fifo, e.w[1]);
  send_model(c, model);
  wr32(fifo, 0x1000202);
}

}  // namespace

/* 0x1d7a8: 0x1d6b8 has sent its list. With a wide picture, the entries of the lists of the
 * stretches before and after that are not in it, between the marks that make the geometrizer
 * keep only what shows beside the 4:3 screen. They are sent from here, not by the game's code,
 * so that the game runs as without them */
void rt_wide_scenery(Ctx &c)
{
  const int n = neighbours();
  if (n == 0 || rd32(0x50a0f0) != 0) return;                          /* 0x1d6b8's other way */
  const uint32_t stage = rd32(STAGE), route = rd32(ROUTE), stretch = rd32(STRETCH);
  if (stage > 5 || route > 7) return;
  const uint32_t own = list_of(stage, route, stretch);
  if (!own) return;
  std::vector<uint32_t> lists;
  for (int d = 1; d <= n; d++)
  {
    if (stretch >= uint32_t(d))
      if (uint32_t l = list_of(stage, route, stretch - d)) lists.push_back(l);
    bool next = true;
    for (int k = 0; k < d && next; k++) next = has_next(stage, route, stretch + k);
    if (next)
      if (uint32_t l = list_of(stage, route, stretch + d)) lists.push_back(l);
  }
  static std::vector<Entry> last_own;                                  /* the game's list the frame before */
  const std::vector<Entry> mine = entries(own);
  std::vector<Entry> extra;
  if (rt_world_host && rt_world_map)   /* WORLD MAP drawn by the renderer: none sent, only where they would begin */
  {
    if (stage != ride.stage || route != ride.route) build_ride(stage, route);
    for (size_t i = 0; i < ride.entry.size(); i++)
      if (ride.map.instances[i].distance(int(stretch)) <= rt_world_side_reach()) extra.push_back(ride.entry[i]);
    find_prop_entries(stage, route, stretch, extra);
    for (size_t i = 0; i < ride.entry.size() && i < ride.prop.size(); i++) ride.prop[i] = prop_entries.count(entry_id(ride.entry[i])) != 0;
    last_own = mine;
    send_matrix(c);   /* the TGP's matrix now: the camera's, the world into its space */
    wr32(c.r[G10], screen::WORLD_SIDE | (stretch & screen::WORLD_SIDE_KEY));
    return;
  }
  if (rt_world_map) extra = world_extras(stage, route, stretch);       /* WORLD MAP */
  else
    for (uint32_t l : lists)
      for (const Entry &e : entries(l))
        if (std::find(extra.begin(), extra.end(), e) == extra.end()) extra.push_back(e);
  find_prop_entries(stage, route, stretch, extra);
  extra.erase(std::remove_if(extra.begin(), extra.end(), [](const Entry &e) { return prop_entries.count(entry_id(e)) != 0; }), extra.end());
  const std::vector<Entry> before = std::move(last_own);
  last_own = mine;
  send_extras(c, mine, extra, before, [&](const Entry &e) { send_entry(c, e); });
}

/* 0x30eb0, at its start: which intro (g6) and how far it is, as it chooses its list */
void rt_wide_intro_begin(Ctx &c) { intro_stage = c.r[G6], intro_time = rd32(INTRO_TIME); }

/* 0x30f5c: 0x30eb0 has sent the list of the intro's scene. Stage 1's intro (g6 0) has three,
 * one after another as the camera turns around the players' car (0x50a2cc, the intro's frames: up
 * to 60, up to 150, then the last), and each leaves out what the 4:3 screen does not see then; the
 * other stages' have one. With a wide picture, the entries of the lists before and after this one
 * that are not in it, as extra scenery */
void rt_wide_intro_scenery(Ctx &c)
{
  static std::vector<Entry> last_own;
  const uint32_t stage = intro_stage, time = intro_time;
  if (stage > 5) return;
  const int now = stage != 0 ? 0 : int32_t(time) < 60 ? 0 : int32_t(time) < 150 ? 1 : 2;
  const std::vector<Entry> mine = intro_entries(rd32(INTRO_LISTS + 12 * stage + 4 * now));
  const std::vector<Entry> before = std::move(last_own);
  last_own = mine;
  if (neighbours() == 0 || stage != 0) return;
  std::vector<Entry> extra;
  for (int k : {now - 1, now + 1})
    if (k >= 0 && k <= 2)
      for (const Entry &e : intro_entries(rd32(INTRO_LISTS + 4 * k)))
        if (std::find(extra.begin(), extra.end(), e) == extra.end()) extra.push_back(e);
  send_extras(c, mine, extra, before, [&](const Entry &e) { send_intro_entry(c, e); });
}

/* 0x1e5a8: 0x1e508 asks whether a prop shows: the angle between where the camera looks and
 * where the prop is, seen from above, has its cosine in r4 and the prop's limit (0x1364 of its
 * slot) in r7. The angle the limit stands for widens as the picture: its tangent grows as the
 * picture's width */
void rt_wide_prop_view(Ctx &c)
{
  const uint32_t prop = c.r[G13];
  wide_only_props.erase(prop);
  if (rt_wide_side <= 0.f) return;
  const double limit = as_f(c.r[7]);
  if (!(limit > 0.0 && limit < 1.0)) return;
  if (as_f(c.r[4]) < limit) wide_only_props.insert(prop);   /* the game's own test: hidden in 4:3 */
  c.r[7] = f_bits(std::cos(std::atan(std::tan(std::acos(limit)) * (1.0 + 2.0 * rt_wide_side) * PROP_MARGIN)));
}

/* 0x1eb3c: 0x1eb28 asks whether a shot hits a prop, only if it shows (bit 30 of its first word,
 * in r3 here). It puts each of the prop's spheres on the screen: x * f / z, radius * f / z. A
 * prop only a wide picture shows can be beside the camera, its z near 0, its spheres then
 * bigger than the screen: it took every shot, and it is the nearest thing hit, so the enemies
 * behind it took none (FILE 2, area 2: the thing at the left of the camera when the men in black
 * come out). As on the cabinet, a prop the 4:3 screen does not show cannot be shot */
void rt_wide_prop_hit(Ctx &c)
{
  if (rt_wide_side > 0.f && wide_only_props.count(c.r[G13])) c.r[3] &= ~(1u << 30);
}

/* 0x27a40: 0x27980 asks whether a character or a thing made like one (an enemy, a stack of
 * barrels or crates) is on the screen: the point it stands at, put on the screen, inside the box
 * at 0xa8d50 (x -50 to 546, y -70 to 454: the 4:3 screen and some more). Only then do they draw
 * it (0xd54 of its slot). The box widens as the picture */
void rt_wide_screen_box(Ctx &c)
{
  if (rt_wide_side <= 0.f) return;
  const double more = double(rt_wide_side) * screen::WIDTH + 50.0;
  c.r[8] = f_bits(as_f(c.r[8]) - more);
  c.r[9] = f_bits(as_f(c.r[9]) + more);
}
