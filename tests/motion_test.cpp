/* MOTION SMOOTH (src/video/frame_motion.h): an object's motion between two lists as matrices
 * (FrameMotion::between, what SCENE DRAWN hands the vertex shader) against the corners place()
 * and place_steady() give its polygons one by one. Made-up objects: no ROM.
 *
 * Model2Video itself is not linked: the one thing FrameMotion takes from it, the rasterizer's cut
 * of a polygon by a plane, is given here as it is (nothing is cut in these lists: every corner is
 * in front of every plane). */
#include <cmath>
#include <cstdio>
#include <vector>
#include "../src/video/frame_motion.h"

int32_t Model2Video::clip_polygon(poly_vertex *v, int32_t num_vertices, poly_vertex *vout, plane)
{
  for (int32_t i = 0; i < num_vertices; i++) vout[i] = v[i];
  return num_vertices;
}

using poly_vertex = Model2Video::poly_vertex;
using polygon = Model2Video::polygon;
using plane = Model2Video::plane;

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

/* a matrix as the geometrizer has it: 3 axes (the point's x, y, z each times one), then the origin */
struct Matrix { float m[12]; };

static Matrix turned_y(float degrees, float x, float y, float z)
{
  const float a = degrees * 3.14159265f / 180.f, c = std::cos(a), s = std::sin(a);
  return {{c, 0, -s, 0, 1, 0, s, 0, c, x, y, z}};
}

static Matrix after(const Matrix &camera, const Matrix &object)   /* the camera's turn and move over an object's place */
{
  Matrix r;
  for (int row = 0; row < 4; row++)
    for (int k = 0; k < 3; k++)
      r.m[3 * row + k] = object.m[3 * row] * camera.m[k] + object.m[3 * row + 1] * camera.m[3 + k] + object.m[3 * row + 2] * camera.m[6 + k] + (row == 3 ? camera.m[9 + k] : 0.f);
  return r;
}

/* the model's points: a few quads of a box, each face's four corners */
static const float POINTS[][3] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}};
static const int FACES[][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {3, 2, 6, 7}, {0, 3, 7, 4}, {1, 2, 6, 5}};

struct Lists
{
  FrameMotion motion;
  std::vector<polygon> list;
  std::vector<int> face;               /* each polygon's face of the model */
  std::vector<float> size;             /* and its model's size */
  plane planes[4];
  const float fx = 300.f, fy = 320.f;
  bool whole = false;                  /* no polygons: each object as a whole (FrameMotion::by_objects) */

  /* an object drawn: `faces` of the box (scaled by `size`) placed by its matrix */
  void object(uint64_t what, const Matrix &at, int faces = 6, float box = 1.f)
  {
    poly_vertex focus(fx, fy);
    motion.begin_object(what, what, true, at.m, focus);
    if (whole)
    {
      const float corners[6] = {-box, -box, -box, box, box, box};
      motion.whole(motion.object(), uint32_t(faces), corners);
      return;
    }
    for (int f = 0; f < faces; f++)
    {
      poly_vertex corner[4];
      for (int i = 0; i < 4; i++)
      {
        const float *p = POINTS[FACES[f][i]];
        float c[3];
        for (int k = 0; k < 3; k++) c[k] = box * (p[0] * at.m[k] + p[1] * at.m[3 + k] + p[2] * at.m[6 + k]) + at.m[9 + k];
        corner[i].x = c[0] * fx, corner[i].y = c[1] * fy, corner[i].p[0] = c[2];
      }
      polygon &poly = list.emplace_back();
      motion.keep(poly, motion.next_part(), 4, corner, planes);
      face.push_back(f), size.push_back(box);
    }
  }
  void finish() { motion.finish(list.data(), uint32_t(list.size())); }
  void next() { motion.keep_previous(list.data(), uint32_t(list.size())); list.clear(), face.clear(), size.clear(); }

  /* every polygon of the list: its corners by place() / place_steady() at t, and by its object's
   * matrices; the largest difference, in pixels at the corner's depth. kinds: which motion each
   * object came to */
  float worst(float t, bool steady, std::vector<int> &kinds)
  {
    const FrameMotion::Turns turns = motion.turns(list.data(), uint32_t(list.size()));
    kinds.clear();
    for (uint32_t o = 0; o < motion.objects(); o++) kinds.push_back(int(motion.between(o, turns).kind));
    float worst = 0.f;
    for (size_t i = 0; i < list.size(); i++)
    {
      const polygon &poly = list[i];
      poly_vertex out[8];
      int count = steady ? motion.place_steady(poly, t, out) : -1;
      if (count < 0 && t < 1.f) count = motion.place(poly, t, turns, out);
      const FrameMotion::Between b = motion.between(poly.object, turns);
      for (int c = 0; c < 4; c++)
      {
        const float *p = POINTS[FACES[face[i]][c]];
        const float point[4] = {p[0] * size[i], p[1] * size[i], p[2] * size[i], 1.f};
        float was[3], to[3], mine[3];
        for (int k = 0; k < 3; k++)
        {
          was[k] = to[k] = 0.f;
          for (int j = 0; j < 4; j++) was[k] += b.was[4 * k + j] * point[j], to[k] += b.to[4 * k + j] * point[j];
        }
        const float now[3] = {poly.corner[c].x, poly.corner[c].y, poly.corner[c].p[0]};
        for (int k = 0; k < 3; k++)
          mine[k] = b.kind == FrameMotion::Between::STEADY ? was[k] + (to[k] - was[k]) * t
                  : b.kind == FrameMotion::Between::BETWEEN && t < 1.f ? was[k] + (now[k] - was[k]) * t : now[k];
        const poly_vertex &theirs = count > 0 ? out[c] : poly.corner[c];
        const float z = std::max(theirs.p[0], 0.1f);
        worst = std::max(worst, std::fabs(mine[0] - theirs.x) / z);
        worst = std::max(worst, std::fabs(mine[1] - theirs.y) / z);
        worst = std::max(worst, std::fabs(mine[2] - theirs.p[0]) * 300.f / z);
      }
    }
    return worst;
  }
};

/* a street of boxes the camera turns and moves past, a van on it, a wheel turning on the van, a
 * puff of smoke over the van that is another object in each list: its list number n */
static void street(Lists &l, int n)
{
  const Matrix camera = turned_y(2.f * float(n), 0.1f * float(n), 0.f, 0.3f * float(n));
  for (int k = 0; k < 8; k++) l.object(0x100 + uint64_t(k), after(camera, turned_y(0.f, -14.f + 4.f * float(k), 0.f, 30.f)));
  const Matrix van = turned_y(5.f * float(n), 3.f + 0.4f * float(n), 0.f, 18.f);
  l.object(0x200, after(camera, van));
  l.object(0x300, after(camera, after(van, turned_y(40.f * float(n), 1.f, -1.f, 0.f))), 6, 0.3f);   /* the wheel */
  l.object(0x400 + uint64_t(n), after(camera, after(van, turned_y(0.f, 0.f, 2.f, 0.f))), 1, 0.5f);  /* the smoke */
  /* the car the players ride in: right at the camera, shaking a little one way and the other */
  l.object(0x500, turned_y(0.f, n & 1 ? 0.004f : -0.004f, -0.5f, 2.f), 6, 0.4f);
  l.finish();
}

int main()
{
  using Kind = FrameMotion::Between;
  std::vector<int> kinds;

  for (int steady = 0; steady < 2; steady++)
  {
    Lists l;
    l.motion.steady_cockpit = steady != 0;
    street(l, 0); l.next();
    street(l, 1); l.next();
    street(l, 2);
    for (const float t : {0.f, 0.25f, 0.5f, 0.9f, 1.f})
    {
      const float d = l.worst(t, steady != 0, kinds);
      char what[160];
      snprintf(what, sizeof what, "t %.2f%s: every corner where place() puts it (off by %.4f pixels)", t, steady ? ", STEADY COCKPIT" : "", d);
      check(d < 0.02f, what);
    }
    check(kinds.size() == 12 && kinds[0] == Kind::BETWEEN && kinds[8] == Kind::BETWEEN, "the street and the van: between where they were and where they are");
    check(kinds.size() == 12 && kinds[9] == Kind::BETWEEN, "the wheel: followed (turned back with the camera, at its hub of then)");
    check(kinds.size() == 12 && kinds[10] == Kind::BETWEEN, "the smoke, a new object: carried by the van");
    check(kinds.size() == 12 && kinds[11] == (steady ? Kind::STEADY : Kind::BETWEEN), "the players' car: steady with STEADY COCKPIT, else as the rest");
  }

  /* a camera cut: everything somewhere else (none within 80 pixels and half its depth of where
   * it was), drawn where it is */
  {
    Lists l;
    for (int k = 0; k < 8; k++) l.object(0x100 + uint64_t(k), turned_y(0.f, -14.f + 4.f * float(k), 0.f, 30.f));
    l.finish(); l.next();
    for (int k = 0; k < 8; k++) l.object(0x100 + uint64_t(k), turned_y(90.f, 20.f - 9.f * float(k), 5.f, 80.f + 6.f * float(k)));
    l.finish();
    const float d = l.worst(0.5f, false, kinds);
    bool as_now = true;
    for (int k : kinds) as_now = as_now && k == Kind::NOW;
    check(d < 0.02f && as_now, "a camera cut: where it is now");
    /* (each one's own place in the list before is still told: SUN shadows cast from there to here) */
    const FrameMotion::Turns turns = l.motion.turns(l.list.data(), uint32_t(l.list.size()));
    bool own = true;
    for (uint32_t o = 0; o < l.motion.objects(); o++) own = own && l.motion.between(o, turns).was_own;
    check(own, "a camera cut: each object's place before it known all the same");
  }

  /* an object with nothing before it and nothing to carry it */
  {
    Lists l;
    l.object(0x100, turned_y(0.f, 0.f, 0.f, 30.f)); l.finish(); l.next();
    l.object(0x100, turned_y(1.f, 0.2f, 0.f, 30.f));
    l.object(0x900, turned_y(0.f, 40.f, 0.f, 60.f));
    l.finish();
    const float d = l.worst(0.5f, false, kinds);
    check(d < 0.02f && kinds.size() == 2 && kinds[0] == Kind::BETWEEN && kinds[1] == Kind::NOW, "a new object far from the rest: where it is now");
    const FrameMotion::Turns turns = l.motion.turns(l.list.data(), uint32_t(l.list.size()));
    check(l.motion.between(0, turns).was_own && !l.motion.between(1, turns).was_own, "a new object: no place of its own before");
  }

  /* SCENE DRAWN on its own: the same street followed with no polygon at all, each object as a
   * whole (its faces counted, its box), comes to the same motions and the same turn of the
   * camera; with the street's boxes known for pieces of the world too; and a camera cut is one */
  {
    std::vector<int> by_polygons;
    float camera[9];
    for (int whole = 0; whole < 3; whole++)
    {
      Lists l;
      l.whole = l.motion.by_objects = whole != 0;
      l.motion.steady_cockpit = true;
      for (int n = 0; n < 3; n++)
      {
        if (n) l.next();
        street(l, n);
        for (uint32_t k = 0; whole == 2 && k < 8; k++) l.motion.mark_world(k);
      }
      l.worst(0.5f, true, kinds);
      const FrameMotion::Turns turns = l.motion.turns(l.list.data(), uint32_t(l.list.size()));
      if (!whole) { by_polygons = kinds; std::copy(turns.camera, turns.camera + 9, camera); continue; }
      float trace = 0.f;
      for (int k = 0; k < 9; k++) trace += turns.camera[k] * camera[k];
      check(l.list.empty() && kinds == by_polygons, whole == 2 ? "no polygons, the street known for the world: the same motions" : "no polygons: the same motions");
      check(turns.found && trace > 2.99999f, whole == 2 ? "no polygons, the street known for the world: the same turn of the camera" : "no polygons: the same turn of the camera");
    }
    Lists l;
    l.whole = l.motion.by_objects = true;
    for (int k = 0; k < 8; k++) l.object(0x100 + uint64_t(k), turned_y(0.f, -14.f + 4.f * float(k), 0.f, 30.f));
    l.finish(); l.next();
    for (int k = 0; k < 8; k++) l.object(0x100 + uint64_t(k), turned_y(90.f, 20.f - 9.f * float(k), 5.f, 80.f + 6.f * float(k)));
    l.finish();
    l.worst(0.5f, false, kinds);
    bool as_now = true;
    for (int k : kinds) as_now = as_now && k == Kind::NOW;
    check(as_now, "no polygons, a camera cut: where it is now");
  }

  printf(failures ? "%d FAILED\n" : "motion: all passed\n", failures);
  return failures != 0;
}
