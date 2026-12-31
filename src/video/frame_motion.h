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
#include <vector>
#include "model2_video.h"
#include "object_motion.h"

/* (the objects' part, with no polygon in it, is NicoEngine's model2::ObjectMotion,
 * model2/motion/object_motion.h: keys, the camera's turn, STEADY COCKPIT (steady_cockpit), WORLD
 * MAP marks (mark_world), whole objects (by_objects) and each object's motion as a matrix,
 * between(). Here: the polygons of the usual path, one by one) */
struct FrameMotion : model2::ObjectMotion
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
  /* ObjectMotion's turns, the objects weighed by their polygons in the list and near where they
   * were by their polygons' corners (by_objects: ObjectMotion's own) */
  Turns turns(const polygon *list, u32 count) const;
  /* this list's polygons outside the window (keep_outside) */
  const std::vector<polygon> &outside() const { return m_outside; }
  /* poly placed t (below 1) of the way from the previous list: its corners in `out` (at most 8)
   * and their count; 0 when it is out of the window at that moment (not drawn); -1 when it is
   * drawn where it is now (new, its object not in the previous list, or too far from where it
   * was there) */
  int place(const polygon &poly, float t, const Turns &turns, poly_vertex *out) const;
  /* STEADY COCKPIT (ObjectMotion): poly drawn at the average of its object's places in this list
   * and the previous one, t of the way from the previous list's average. Its corners in `out` and
   * their count; 0 out of the window; -1 not one of the car's */
  int place_steady(const polygon &poly, float t, poly_vertex *out) const;

  /* SUN: the up axis and the x axis most of this list's polygons' objects share (the scenery's),
   * as the camera sees them; false with no object placed by a matrix. With `near_up`, the up
   * axis is one within 5 degrees of it (false when none is) */
  bool scenery_axes(const polygon *list, u32 count, float up[3], float x[3], const float *near_up = nullptr) const;

private:
  std::vector<u32> weights(const polygon *list, u32 count) const;
  bool previous(const polygon &poly, poly_vertex *out) const;
  bool carry_back(const polygon &poly, poly_vertex *out) const;
  bool carry_with(const polygon &poly, int by, poly_vertex *out) const;
  u32 m_object_poly = 0;
  std::vector<std::array<plane, 4>> m_planes;
  struct PrevPolygon { u8 corners; poly_vertex corner[4]; };
  std::unordered_map<uint64_t, PrevPolygon> m_prev;
  std::vector<polygon> m_outside;
};
