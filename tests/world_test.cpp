/* WORLD MAP (src/world/): lists put together into a world, alternatives, what is drawn at a key
 * and seen by a camera, and a Model 2 model's box. No ROM: made-up lists. */
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "world.h"
#include "view.h"
#include "m2_model.h"
#include "weld.h"

using namespace world;

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

static Box cube(float half) { Box b; b.add({-half, -half, -half}); b.add({half, half, half}); return b; }
static Box sized(float x, float y, float z) { Box b; b.add({-x / 2, 0.f, -z / 2}); b.add({x / 2, y, z / 2}); return b; }
static Placement at(uint32_t model, float x, float z, float yaw = 0.f, uint64_t tag = 0)
{
  Placement p;
  p.model = model, p.pose = Pose::at({x, 0.f, z}, yaw), p.tag = tag;
  return p;
}
static bool has(const std::vector<int> &v, int i) { for (int x : v) if (x == i) return true; return false; }
static const Instance *find(const World &w, uint32_t model, float x)
{
  for (const Instance &in : w.instances) if (in.place.model == model && std::fabs(in.place.pose.t.x - x) < 1e-4f) return &in;
  return nullptr;
}
static int index_of(const World &w, const Instance *in) { return in ? int(in - w.instances.data()) : -1; }

static void boxes_and_poses()
{
  check(std::fabs(shared(cube(1), cube(1)) - 1.f) < 1e-6f, "a box shares all of itself");
  check(shared(cube(5), cube(0.5f)) < 0.01f, "a small thing in a big one: little of the big one");
  Box a = cube(1), b = cube(1);
  b.lo.x += 5, b.hi.x += 5;
  check(shared(a, b) == 0.f, "apart: nothing");
  Box flat;
  flat.add({-1, 0, -1}); flat.add({1, 0, 1});
  check(shared(flat, flat) > 0.99f, "a flat piece still has a place");

  const Pose quarter = Pose::at({10, 0, 0}, 3.14159265f / 2);
  const Vec3 p = quarter.apply({1, 0, 0});
  check(std::fabs(p.x - 10.f) < 1e-5f && std::fabs(p.z - 1.f) < 1e-5f, "a quarter turn: x to z (x' = x cos - z sin, z' = x sin + z cos)");
  const Box turned = placed(sized(4, 1, 2), quarter);
  check(std::fabs((turned.hi.x - turned.lo.x) - 2.f) < 1e-4f && std::fabs((turned.hi.z - turned.lo.z) - 4.f) < 1e-4f, "a turned box: its sides swapped");
}

static void kinds()
{
  Builder b;
  for (int k = 0; k < 6; k++) b.add(k, at(1, 0, 0), cube(1));      /* in every list */
  b.add(2, at(2, 10, 0), cube(1));                                    /* in one */
  for (int k : {0, 1, 4, 5}) b.add(k, at(3, 20, 0), cube(1));         /* leaves and comes back */
  b.add(1, at(4, 30, 0), Box());                                      /* no points: left out */
  b.add(3, at(1, 0, 0), cube(1));                                     /* the same twice in a list */
  const World w = b.build();
  check(w.instances.size() == 3, "one instance per placement, an empty model left out");
  check(w.keys == 6, "the keys counted");
  const Instance *perm = find(w, 1, 0), *single = find(w, 2, 10), *ret = find(w, 3, 20);
  check(perm && perm->kind == Kind::Permanent && perm->keys.size() == 6, "permanent, each key once");
  check(single && single->kind == Kind::Single, "single");
  check(ret && ret->kind == Kind::Returns, "returns");
  check(ret && ret->at(4) && !ret->at(2) && ret->distance(2) == 1 && ret->distance(3) == 1, "keys and distances");

  check(w.find(2, {10.f, 0.f, 0.02f}) == index_of(w, single) && w.find(2, {10.2f, 0.f, 0.f}) < 0 && w.find(3, {10.f, 0.f, 0.f}) < 0, "find: a model where it stands, not a little off, not another model");

  Builder t;
  t.add(0, at(5, 0, 0, 0.f, 77), cube(1));
  t.add(1, at(5, 0, 0, 0.f, 77), cube(1));
  t.add(1, at(5, 0, 0, 0.f, 78), cube(1));
  check(t.build().instances.size() == 2, "tags: the game's own words say which entry it is");
}

static void alternatives()
{
  Builder b;
  /* a door shut (keys 0-1) and open (keys 3-4) at one place; the same crate nudged 0.1 (keys 0-2
   * and 5); a desk inside a room, both everywhere; a lamp next to the door, everywhere */
  for (int k : {0, 1}) b.add(k, at(10, 0, 0), sized(2, 3, 0.2f));
  for (int k : {3, 4}) b.add(k, at(11, 0, 0.05f), sized(2, 3, 0.25f));
  for (int k : {0, 1, 2}) b.add(k, at(20, 50, 0), cube(1));
  b.add(5, at(20, 50.1f, 0), cube(1));
  for (int k = 0; k < 6; k++) b.add(k, at(30, 100, 0), sized(20, 5, 20)), b.add(k, at(31, 100, 2), sized(1, 1, 1));
  for (int k = 0; k < 6; k++) b.add(k, at(40, 2.5f, 0), sized(0.5f, 3, 0.5f));
  const World w = b.build();
  const int shut = index_of(w, find(w, 10, 0)), open = index_of(w, find(w, 11, 0));
  const int crate = index_of(w, find(w, 20, 50)), nudged = index_of(w, find(w, 20, 50.1f));
  const int room = index_of(w, find(w, 30, 100)), desk = index_of(w, find(w, 31, 100));
  const int lamp = index_of(w, find(w, 40, 2.5f));
  check(shut >= 0 && open >= 0 && has(w.instances[size_t(shut)].alternatives, open), "a door shut and open: alternatives");
  check(crate >= 0 && nudged >= 0 && has(w.instances[size_t(crate)].alternatives, nudged), "a copy nudged a little: alternatives");
  check(room >= 0 && w.instances[size_t(room)].alternatives.empty() && w.instances[size_t(desk)].alternatives.empty(), "a desk in a room: none");
  check(lamp >= 0 && w.instances[size_t(lamp)].alternatives.empty(), "a lamp beside the door: none");
  /* clashes: a wall that stands into a room only other keys have (shares a fifth of the wall,
   * not half of the room): not an alternative, but out of place at the room's keys */
  {
    Builder c;
    for (int k : {0, 1}) c.add(k, at(50, 0, 0), sized(2, 3, 30));        /* the wall: keys 0-1 */
    for (int k : {2, 3}) c.add(k, at(51, -10, 0), sized(22, 3, 15));     /* the room, reaching into it: keys 2-3 */
    for (int k : {0, 1, 2, 3}) c.add(k, at(52, 0, 40), cube(1));          /* a cabinet away from both, everywhere but */
    c.add(4, at(53, 30, 0), cube(1));                                     /* one only key 4 has, standing alone */
    const World cw = c.build();
    const int wall = index_of(cw, find(cw, 50, 0)), room2 = index_of(cw, find(cw, 51, -10)), alone = index_of(cw, find(cw, 53, 30));
    check(wall >= 0 && room2 >= 0 && cw.instances[size_t(wall)].alternatives.empty() && has(cw.instances[size_t(wall)].clashes, room2), "a wall into a room of other keys: a clash, not an alternative");
    check(cw.clashes_at(wall, 2) && !cw.clashes_at(wall, 1) && !cw.clashes_at(alone, 2), "clashes_at: where the room is listed only; one alone fits in anywhere");
  }

  /* at key 1 the game shows the shut door: not the open one */
  std::vector<int> s = select(w, 1, nullptr);
  check(!has(s, open) && !has(s, shut), "key 1: the game's own door, the other not added");
  /* at key 2 neither list has a door: the nearer in keys (shut, 1 away; open, 1 away: the
   * first) and only one */
  s = select(w, 2, nullptr);
  check(has(s, shut) != has(s, open), "key 2: one door of the two");
  /* the crate: the game shows it at 0-2; at 3 the nearer copy is the first one (1 away) */
  s = select(w, 3, nullptr);
  check(has(s, crate) && !has(s, nudged), "key 3: the nearer copy only");
  s = select(w, 5, nullptr);
  check(!has(s, crate) && !has(s, nudged), "key 5: the game's copy, no other");
  s = select(w, 3, nullptr, {0, true});
  check(has(s, open) && has(s, room) && !has(s, shut), "with_own: the game's ones too; reach 0: no others");
  s = select(w, 5, nullptr, {1, false});
  check(has(s, open) && !has(s, shut), "reach 1: the door 1 away, not the one 4 away");
  s = select(w, 1, nullptr, {-1, false, false});
  check(has(s, open) && has(s, nudged) && !has(s, shut), "alternatives off: all the others, the game's own still out");
}

static void chains()
{
  /* a and b alternatives, b and c alternatives, a and c together in key 0: at key 0 the game has
   * a and c, b stays out; at key 1 (only b) a and c stay out */
  Builder bld;
  bld.add(0, at(1, 0, 0), sized(2, 2, 2));
  bld.add(0, at(3, 1.2f, 0), sized(2, 2, 2));
  bld.add(1, at(2, 0.6f, 0), sized(2, 2, 2));
  const World w = bld.build();
  const int a = index_of(w, find(w, 1, 0)), b = index_of(w, find(w, 2, 0.6f)), c = index_of(w, find(w, 3, 1.2f));
  check(has(w.instances[size_t(a)].alternatives, b) && has(w.instances[size_t(b)].alternatives, c) && !has(w.instances[size_t(a)].alternatives, c), "a chain: a-b, b-c, not a-c");
  check(select(w, 0, nullptr).empty(), "key 0: b out");
  check(select(w, 1, nullptr).empty(), "key 1: a and c out");
  const std::vector<int> s = select(w, 2, nullptr);
  check(has(s, b) && !has(s, a) && !has(s, c), "key 2: b, 1 away, and so neither a nor c");
}

static void camera()
{
  Builder b;
  b.add(0, at(1, 0, 0), cube(1));
  b.add(1, at(2, 0, 20), cube(1));     /* ahead */
  b.add(1, at(3, 0, -20), cube(1));    /* behind */
  b.add(1, at(4, 18, 20), cube(1));    /* ahead, at the side of a 4:3 view, in a wide one */
  b.add(1, at(5, 0, 2000), cube(1));   /* past the far plane */
  const World w = b.build();
  Camera cam;                           /* at the origin, looking along +z */
  cam.far_z = 1000.f;
  cam.tan_x = 0.75f;
  std::vector<int> s = select(w, 0, &cam);
  check(has(s, index_of(w, find(w, 2, 0))) && !has(s, index_of(w, find(w, 3, 0))), "ahead in, behind out");
  check(!has(s, index_of(w, find(w, 4, 18))), "4:3: the side one out");
  check(!has(s, index_of(w, find(w, 5, 0))), "past the far plane: out");
  cam.tan_x = 1.f;
  s = select(w, 0, &cam);
  check(has(s, index_of(w, find(w, 4, 18))), "wide: the side one in");
  cam.to_camera = Pose::at({0, 0, 0}, 3.14159265f);   /* turned round */
  s = select(w, 0, &cam);
  check(has(s, index_of(w, find(w, 3, 0))) && !has(s, index_of(w, find(w, 2, 0))), "turned round: behind in, ahead out");
}

static void model2()
{
  /* two points, a triangle (normal, a point, 3 unused words), a quad (normal, two points), the end */
  std::vector<float> f = {
    0, 0, 0,   1, 0, 0,
    0, /*attr*/ 0, 0, 1, /*normal*/ 0, 2, 0, /*point*/ 99, 99, 99, /*unused*/
    0, /*attr*/ 0, 0, 1, 1, 1, -3, /*point*/ -1, 0, 5, /*point*/
    0, /*attr: the end*/ 0, 0, 0,
  };
  std::vector<uint32_t> w(f.size());
  std::memcpy(w.data(), f.data(), f.size() * 4);
  w[6] = 2;          /* a triangle */
  w[16] = 3;         /* a quad */
  const Box b = model2_box(w.data(), w.size(), 0);
  check(!b.empty() && b.lo.x == -1.f && b.hi.x == 1.f && b.hi.y == 2.f && b.lo.z == -3.f && b.hi.z == 5.f, "points of a triangle and a quad; a triangle's unused words left out");
  const Box none = model2_box(w.data(), 4, 0);
  check(none.empty(), "data too short: no box");
  /* with no normals: the same model without them */
  std::vector<float> g = {0, 0, 0, 1, 0, 0, 0, 0, 2, 0, 9, 9, 9, 0};
  std::vector<uint32_t> v(g.size());
  std::memcpy(v.data(), g.data(), g.size() * 4);
  v[6] = 2, v[13] = 0;
  const Box nn = model2_box(v.data(), v.size(), 0, false);
  check(!nn.empty() && nn.hi.y == 2.f && nn.hi.x == 1.f, "a mode without normals");
}

/* seams: corners that nearly meet become one point */
static void welds()
{
  const float gap = 0.01f;
  std::vector<Vec3> p = {
      {10.f, 0.f, 5.f}, {10.004f, 0.f, 5.f},                        /* two walls' corners 4 mm apart */
      {10.f, 3.f, 5.f}, {10.f, 3.f, 5.f}, {10.006f, 3.f, 5.f},      /* one of them shared by two faces */
      {20.f, 0.f, 0.f}, {20.f, 0.f, 0.f},                           /* the very same place: joined already */
      {30.f, 0.f, 0.f}, {30.008f, 0.f, 0.f}, {30.016f, 0.f, 0.f},   /* a row wider than the gap */
      {40.f, 0.f, 0.f}, {40.02f, 0.f, 0.f},                         /* apart */
  };
  const std::vector<Vec3> was = p;
  const size_t moved = weld(p, gap);
  check(moved == 5, "the corners that nearly meet move, and no other");
  check(std::fabs(p[0].x - 10.002f) < 1e-5f && p[0].x == p[1].x, "two corners meet at their middle");
  check(p[2].x == p[3].x && p[3].x == p[4].x && std::fabs(p[2].x - 10.003f) < 1e-5f, "a place two faces share counts once");
  check(p[5].x == was[5].x && p[6].x == was[6].x, "the same place is left as it is");
  check(p[7].x == was[7].x && p[8].x == was[8].x && p[9].x == was[9].x, "a row of near points is not one point");
  check(p[10].x == was[10].x && p[11].x == was[11].x, "points apart stay apart");
  /* a strip 4 mm wide next to a wall's corner: its two sides stay two */
  std::vector<Vec3> thin = {{1.f, 0.f, 0.f}, {1.004f, 0.f, 0.f}, {1.002f, 0.001f, 0.f}, {5.f, 0.f, 0.f}, {5.003f, 0.f, 0.f}};
  const std::vector<uint32_t> shape = {7, 7, 8, 7, 9};
  const std::vector<Vec3> thin_was = thin;
  check(weld(thin, gap, &shape) == 2, "with shapes, only what joins two of them moves");
  check(thin[0].x == thin_was[0].x && thin[1].x == thin_was[1].x && thin[2].x == thin_was[2].x, "a shape's own corners are never joined");
  check(thin[3].x == thin[4].x, "corners of two shapes meet");
  /* two dressings of one wall 4 mm apart are left where they are; with the next wall's corner
   * between them, the three meet */
  const auto dressings = [](uint32_t a, uint32_t b) { return (a == 1 && b == 2) || (a == 2 && b == 1); };
  std::vector<Vec3> two = {{1.f, 0.f, 0.f}, {1.004f, 0.f, 0.f}, {5.f, 0.f, 0.f}, {5.004f, 0.f, 0.f}, {5.002f, 0.001f, 0.f}};
  const std::vector<uint32_t> whose = {1, 2, 1, 2, 3};
  const std::vector<Vec3> two_was = two;
  check(weld(two, gap, &whose, dressings) == 3, "shapes kept apart are joined only through another");
  check(two[0].x == two_was[0].x && two[1].x == two_was[1].x, "two dressings of one thing are not joined");
  check(two[2].x == two[3].x && two[3].x == two[4].x && two[2].y == two[4].y, "but meet where a third piece meets both");
  std::vector<Vec3> one = {{1.f, 2.f, 3.f}};
  check(weld(one, gap) == 0 && weld(p, 0.f) == 0, "nothing to join");
}

int main()
{
  boxes_and_poses();
  kinds();
  alternatives();
  chains();
  camera();
  model2();
  welds();
  if (failures) { printf("%d failed\n", failures); return 1; }
  printf("world: all passed\n");
  return 0;
}
