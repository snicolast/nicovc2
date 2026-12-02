/* MOTION SMOOTH: the 3D drawn again between two of the game's frames. Model2Video parses one
 * display list per frame; FrameMotion follows its polygons from one list to the next, so that
 * Model2Video::export_polygons() can place each of them part of the way from where it was in
 * the previous list to where it is in this one.
 *
 * While a list is parsed, every object the game draws gets a key (its addresses, and which copy
 * of it this is: several enemies of one model), and every polygon a key from its object's and
 * its place in it. Each polygon keeps its corners from before the clipping and the clip planes
 * it was clipped with. keep_previous(), before the next list, keeps those corners by key and the
 * objects' places; place() blends a polygon's corners with the ones its key had there and clips
 * them again.
 *
 * Objects that turned on their own since the previous list (wheels, the lock-on sight's spikes)
 * are not blended corner by corner, which would fold them: they keep this list's shape, turned
 * back by the camera's turn, and travel with their origin (as Sega Rally 2 Native does). */
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "model2_video.h"

struct FrameMotion
{
  using u8 = Model2Video::u8; using u16 = Model2Video::u16; using u32 = Model2Video::u32;
  using poly_vertex = Model2Video::poly_vertex;
  using plane = Model2Video::plane;
  using polygon = Model2Video::polygon;

  /* ---- while a list is parsed ---- */
  /* an object starts: what it is (its addresses), its shape (the address of its polygons alone,
   * 0 for none), the geometrizer's matrix and focus for it; placed false: its points are given as
   * they are, with no matrix (direct data) */
  void begin_object(uint64_t what, uint64_t shape, bool placed, const float *matrix, const poly_vertex &focus);
  /* the next polygon's place in the present object (culled ones count too) */
  u32 next_part() { return m_object_poly++; }
  /* the present object's number (polygon::object) */
  u32 object() const { return m_objects.empty() ? 0 : u32(m_objects.size() - 1); }
  /* what a polygon kept in the list needs to be placed again: its place in its object, its
   * corners before the clipping (`corners` of them) and the 4 planes it was clipped with */
  void keep(polygon &poly, u32 part, unsigned corners, const poly_vertex *corner, const plane *planes);
  /* a polygon of the present object outside the window (clipped away whole), kept with its
   * corners as keep() has them: drawn between two lists while it leaves the window (keep()
   * first) */
  void keep_outside(const polygon &poly) { if (m_outside.size() < 4096) m_outside.push_back(poly); }
  /* the list is complete: each copy of an object follows the copy of the previous list nearest
   * to it (or, with none of the same textures there, the nearest one of the same shape left over:
   * the smoke over a car, a car flashing white when shot), and every polygon gets its key from
   * its object's */
  void finish(polygon *list, u32 count);
  /* the list about to be replaced (`count` polygons): its corners and objects, for the next one */
  void keep_previous(const polygon *list, u32 count);

  /* ---- exports between two lists ---- */
  /* how the camera turned since the previous list (the turn most of the polygons share: the
   * scenery), which objects turned on their own by more than 10 degrees and which are near
   * enough to where they were to be blended (not a camera cut) */
  struct Turns
  {
    float camera[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool found = false;           /* objects of the previous list followed (not a cut) */
    std::vector<char> spins;
    std::vector<char> near;                /* each object not too far from where it was */
  };
  Turns turns(const polygon *list, u32 count) const;
  /* this list's polygons outside the window (keep_outside) */
  const std::vector<polygon> &outside() const { return m_outside; }
  /* poly placed t (below 1) of the way from the previous list: its corners in `out` (at most 8)
   * and their count; 0 when it is out of the window at that moment (not drawn); -1 when it is
   * drawn where it is now (new, its object not in the previous list, or too far from where it
   * was there) */
  int place(const polygon &poly, float t, const Turns &turns, poly_vertex *out) const;
  /* STEADY COCKPIT: the car the players ride in (its objects within COCKPIT of the camera, that
   * stay there from one list to the next) shakes a frame one way and the next the other, half a
   * degree and more at speed: its pillars were seen double. Its objects are drawn at the average
   * of their places in this list and the previous one, t of the way from the previous list's
   * average. poly's corners in `out` and their count; 0 out of the window; -1 not one of them */
  bool steady_cockpit = false;
  static constexpr float COCKPIT = 4.f;
  /* WORLD MAP: this list's object `object` (counted from 0 as begin_object came) is a fixed piece
   * of the game's world (src/world/), known by its model and place: never the car */
  void mark_world(u32 object) { if (object < m_objects.size()) m_objects[object].world = true; }
  /* SCENE DRAWN: an object as a whole, for a list followed with no polygon of it: how many faces
   * its model has and their box in the model's space (least x, y, z, most x, y, z). With
   * by_objects (set before a list is parsed), the objects weigh by their faces (or by what
   * weigh() gives them before finish(): those of them that are seen) and are near where they
   * were by their boxes' corners: turns(), scenery_axes() and finish() read no polygon */
  void whole(u32 object, u32 faces, const float *box);
  void weigh(u32 object, u32 weight) { if (object < m_objects.size()) m_objects[object].weight = weight; }
  bool by_objects = false;
  bool world(u32 object) const { return object < m_objects.size() && m_objects[object].world; }
  int place_steady(const polygon &poly, float t, poly_vertex *out) const;

  /* SCENE DRAWN: the same motion for an object as a whole. place() and place_steady() move every
   * corner of an object's polygons by one rule, and that rule is a matrix: from a point of the
   * model (as the geometrizer's matrix takes it) to where its corner was, through the lens.
   * BETWEEN: a corner is drawn t of the way from `was` of its point to where it is now. STEADY:
   * from `was` of it to `to` of it, at the list's own moment (t 1) too. NOW: where it is.
   * A matrix here: 3 rows (x and y through the lens, z) of 4 (the point's x, y, z and 1) */
  /* (was_own: `was` is its own place in the previous list, whatever the kind: with NOW, one the
   * picture does not move from there, too far or out of sight) */
  struct Between { enum { NOW, BETWEEN, STEADY } kind = NOW; float was[12] = {}, to[12] = {}; bool was_own = false; };
  Between between(u32 object, const Turns &turns) const;

  /* SUN: the up axis and the x axis most of this list's polygons' objects share (the scenery's),
   * as the camera sees them; false with no object placed by a matrix. With `near_up`, the up
   * axis is one within 5 degrees of it (false when none is) */
  bool scenery_axes(const polygon *list, u32 count, float up[3], float x[3], const float *near_up = nullptr) const;

  /* --poly-dump (Model2Video::dump_polygons): this list's objects, one line each */
  size_t objects() const { return m_objects.size(); }
  uint64_t object_key(u32 object) const { return object < m_objects.size() ? m_objects[object].key : 0; }
  void dump_objects(FILE *f) const;

private:
  std::vector<double> weights(const polygon *list, u32 count) const;
  bool previous(const polygon &poly, poly_vertex *out) const;
  bool carry_back(const polygon &poly, poly_vertex *out) const;
  bool carry_with(const polygon &poly, int by, poly_vertex *out) const;
  bool carried(int by, float *map) const;
  int carrier(u32 object) const { return object < m_carrier.size() ? m_carrier[object] : -1; }
  u32 m_object_poly = 0;
  std::unordered_map<uint64_t, u32> m_copies;
  std::vector<std::array<plane, 4>> m_planes;
  struct PrevPolygon { u8 corners; poly_vertex corner[4]; };
  std::unordered_map<uint64_t, PrevPolygon> m_prev;
  std::vector<polygon> m_outside;
  /* each object's place: its axes (the matrix's 3 x 3, the camera's turn in it) and its origin as
   * the corners have it (focus applied); a wheel turns a lot from one list to the next */
  /* (steady: the place it is drawn at with STEADY COCKPIT, the average of this list's and the
   * previous one's; the same as axes and origin for all but the car the players ride in) */
  /* (world: a fixed piece of the game's world, mark_world) */
  /* (faces, box: the object as a whole, whole(); weight: its faces, or weigh()'s) */
  struct ObjectPlace { uint64_t what, shape, key; float axes[9]; poly_vertex origin; float fx, fy; bool placed; bool steady = false; float steady_axes[9] = {}; poly_vertex steady_origin{}; float moved[3] = {}; bool moved_known = false, shook = false; bool world = false; u32 faces = 0, weight = 0; float box[6] = {}; };
  std::vector<ObjectPlace> m_objects;
  std::unordered_map<uint64_t, ObjectPlace> m_prev_objects;
  /* each object's carrier (finish): the object it moves with when it has nothing of its own to follow, or -1 */
  std::vector<int> m_carrier;
  /* the previous list's copies of each object (the same wheel four times on a van, a row of
   * trees, the shutters of a building): a copy follows the one nearest to it there, not the one
   * drawn in the same turn, which changes as they pass each other or as new ones come in */
  std::unordered_map<uint64_t, std::vector<const ObjectPlace *>> m_prev_copies;
};
