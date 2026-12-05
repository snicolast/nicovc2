/* WORLD MAP: a game's scenery known as a whole, not only as what the game sends this frame.
 *
 * Sega Model 2 never decides what is seen: a game sends, frame by frame, the scenery its own
 * data lists for that moment, and those lists are made by hand for the cabinet's 4:3 screen.
 * Wider than that, the sides show holes, and things come and go at once (pops). Here the lists
 * of a whole ride are put together into one world, so that what stands beside the 4:3 screen
 * can be drawn from it.
 *
 * Nothing in src/world/ knows a game: a game's adapter hands the builder its lists, each under a
 * key (a stretch of a rail shooter's ride, a section of a race track), as placements: a model
 * of the board's, where it stands and how it is turned (a Pose), and the box of the model's
 * points. The builder makes one instance of each placement however many lists have it, and
 * says
 *
 *   - which keys have it, and its kind: permanent (one run of two keys or more), single (one
 *     key), returns (it leaves the lists and comes back: the game takes it away where its 4:3
 *     screen does not see it, which is where the wide sides showed holes);
 *   - its alternatives: instances whose boxes are much the same place and that no list has
 *     together with it. Another dressing of that place (a door shut and open, another
 *     building), or the same thing nudged a little (a copy a few centimetres off: drawn both,
 *     they would flicker through each other). Of those only one may be drawn.
 *
 * view.h chooses, frame by frame, what to draw.
 *
 * Plain structs, no game and no renderer in them, so that an engine can take this over with its
 * own types for instances, boxes and culling. */
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

namespace world {

struct Vec3
{
  float x = 0.f, y = 0.f, z = 0.f;
};

/* An axis-aligned box; lo > hi on some axis: empty */
struct Box
{
  Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};

  bool empty() const { return lo.x > hi.x || lo.y > hi.y || lo.z > hi.z; }
  void add(const Vec3 &p);
  Vec3 corner(int i) const { return {i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z}; }
};

/* How much of the bigger of two boxes they share, sizes under `flat` counted as `flat` (a flat
 * piece of road still has a place): 1 for one box twice, near 0 for a small thing inside a big
 * one (a desk in a room), 0 apart */
float shared(const Box &a, const Box &b, float flat = 0.1f);

/* The same of the smaller of the two: 1 for a small thing inside a big one (a desk in a room) */
float shared_smaller(const Box &a, const Box &b, float flat = 0.1f);

/* Where a model stands: p' = R p + t, R's rows r[0..2], t its place */
struct Pose
{
  float r[3][3] = {{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}};
  Vec3 t;

  Vec3 apply(const Vec3 &p) const;
  /* moved to t and turned about the up axis (y) by `yaw` radians: x' = x cos - z sin,
   * z' = x sin + z cos */
  static Pose at(const Vec3 &t, float yaw = 0.f);
};

/* A box placed: the box around its eight corners placed */
Box placed(const Box &model, const Pose &pose);

/* One entry of a game's list */
struct Placement
{
  uint32_t model = 0;       /* the game's number for the model */
  Pose pose;
  uint64_t tag = 0;         /* the game's own words for it (its adapter's: the same tag = the same entry) */
};

enum class Kind : uint8_t { Permanent, Single, Returns };

struct Instance
{
  Placement place;
  Box box;                          /* in the world */
  std::vector<int> keys;            /* the keys whose lists have it, rising */
  Kind kind = Kind::Single;
  std::vector<int> alternatives;    /* instances of much the same place, never in a list with it */
  std::vector<int> clashes;         /* instances in its place at all (BuildOptions::clash_share), never in a list with it */

  bool at(int key) const;
  /* how many keys away from the nearest of its own */
  int distance(int key) const;
};

struct World
{
  std::vector<Instance> instances;
  int keys = 0;                     /* keys 0 .. keys - 1 */
  uint64_t id = 0;                  /* a number of the lists it was built from: the same lists, the same number */
  std::vector<std::vector<int>> lists;   /* each key's list as it was given: its instances in that order, each once */
  std::vector<std::pair<uint32_t, int>> by_model;   /* (model, instance), sorted: find() */

  /* The instance of `model` standing at `place` (its pose's t, within `near` on each axis), or -1:
   * what an object a game draws is, from its model and where it stands in the world */
  int find(uint32_t model, const Vec3 &place, float near = 0.05f) const;

  /* Whether instance i stands in the place of something key's list has (Instance::clashes):
   * another dressing of that place than the one the game shows at key. One that does not fits
   * in with all key's list has and can be drawn with it whole (an out of range i: true) */
  bool clashes_at(int i, int key) const;
};

/* A prop: a thing of a game's that is no scenery (it can be shot, pushed, taken away), for as
 * long as it stands still where the game's data puts it; a world can show it before the game
 * has made it. No list has it and it is no instance of a World: nothing of the scenery depends
 * on it */
struct Prop
{
  Placement place;
  Box box;                          /* in the world */
};

struct BuildOptions
{
  /* two instances are alternatives when they share this much of the bigger box (shared()) and
   * no key has both */
  float alternative_share = 0.5f;
  /* two instances clash when they share this much of the smaller box and no key has both (a
   * wall where another dressing has a room, a cabinet where another has a passage) */
  float clash_share = 0.2f;
};

/* Puts the lists together */
class Builder
{
public:
  /* An entry of key's list; model_box: the box of the model's points (an empty box: the model is
   * left out, as one the game would not draw) */
  void add(int key, const Placement &place, const Box &model_box);
  World build(const BuildOptions &options = {}) const;

private:
  struct Entry
  {
    int key;
    Placement place;
    Box model_box;
  };
  std::vector<Entry> m_entries;
};

}  // namespace world
