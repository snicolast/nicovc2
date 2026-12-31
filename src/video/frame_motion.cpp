/* MOTION SMOOTH (frame_motion.h): polygons followed from one display list to the next. The
 * objects' part (keys, the camera's turn, each object's motion as a matrix) is NicoEngine's
 * (model2/motion/object_motion.h). */
#include "frame_motion.h"
#include <algorithm>
#include <cmath>
#include <cstring>

/* poly_vertex's parameters, named as model2_video.cpp names them */
#define pz p[0]

void FrameMotion::begin_object(uint64_t what, uint64_t shape, bool placed, const float *matrix, const poly_vertex &focus)
{
  ObjectMotion::begin_object(what, shape, placed, matrix, focus.x, focus.y);
  m_object_poly = 0;
}

void FrameMotion::finish(polygon *list, u32 count)
{
  /* (each object's weight for its carrier: its polygons, those outside the window too) */
  std::vector<u32> polys;
  if (!by_objects)
  {
    polys.assign(m_objects.size() + 1, 0);
    for (u32 i = 0; i < count; i++) if (list[i].object < m_objects.size()) polys[list[i].object]++;
    for (const polygon &p : m_outside) if (p.object < m_objects.size()) polys[p.object]++;
  }
  ObjectMotion::finish(by_objects ? nullptr : polys.data());
  for (u32 i = 0; i < count; i++)
  {
    polygon &p = list[i];
    p.key = (p.object < m_objects.size() ? m_objects[p.object].key : 0) * 0x100000001b3ull + p.part;
  }
  for (polygon &p : m_outside) p.key = (p.object < m_objects.size() ? m_objects[p.object].key : 0) * 0x100000001b3ull + p.part;
}

void FrameMotion::keep(polygon &poly, u32 part, unsigned corners, const poly_vertex *corner, const plane *planes)
{
  poly.part = part;
  poly.object = m_objects.empty() ? 0 : u32(m_objects.size() - 1);
  poly.corners = u8(corners);
  for (unsigned i = 0; i < corners; i++) poly.corner[i] = corner[i];
  if (m_planes.empty() || memcmp(m_planes.back().data(), planes, sizeof(plane) * 4) != 0)
  {
    m_planes.emplace_back();
    std::copy(planes, planes + 4, m_planes.back().begin());
  }
  poly.planes = u16(std::min<size_t>(m_planes.size() - 1, 0xffff));
}

void FrameMotion::keep_previous(const polygon *list, u32 count)
{
  m_prev.clear();
  /* the ones outside the window too: one coming into it in the next list has its corners here */
  const auto add = [&](const polygon &p) {
    if (p.corners < 3) return;
    PrevPolygon &to = m_prev[p.key];
    to.corners = p.corners;
    std::copy(p.corner, p.corner + p.corners, to.corner);
  };
  for (const polygon &p : m_outside) add(p);
  for (u32 i = 0; i < count; i++) add(list[i]);
  m_outside.clear();
  ObjectMotion::next();
  m_planes.clear();
}

/* each object's weight: how many polygons it has in this list (the scenery, most of them; by
 * their area instead, a few big pieces far away, a backdrop turning on its own, could outweigh
 * the rest and stand for the camera) */
std::vector<FrameMotion::u32> FrameMotion::weights(const polygon *list, u32 count) const
{
  std::vector<u32> polys(m_objects.size() + 1, 0);
  for (u32 i = 0; !by_objects && i < count; i++)
    if (list[i].object < m_objects.size()) polys[list[i].object]++;
  return polys;
}

FrameMotion::Turns FrameMotion::turns(const polygon *list, u32 count) const
{
  if (by_objects) return ObjectMotion::turns();
  Turns r = ObjectMotion::turns(weights(list, count).data());
  /* each object not too far from where it was in the previous list (else a camera cut, or the
   * object used again for another): told by most of its corners seen near the window, 80 pixels
   * at most and their depth by half at most; when none is (a road piece under the car, from far
   * to the left of the window to far to the right), by all of them in the camera's space, as a
   * part of their distance (one just in front of the camera throws its point far off). Decided
   * for the whole object: a door frame partly blended, partly where it is now, was seen split */
  const size_t objects = m_objects.size();
  std::vector<u32> seen(objects, 0), seen_near(objects, 0), off(objects, 0), off_near(objects, 0);
  for (u32 i = 0; i < count; i++)
  {
    const polygon &poly = list[i];
    poly_vertex before[8];
    if (poly.object >= objects || poly.corners < 3 || !previous(poly, before)) continue;
    const ObjectPlace &o = m_objects[poly.object];
    const float fx = o.fx != 0.f ? o.fx : 1.f, fy = o.fy != 0.f ? o.fy : 1.f;
    for (int k = 0; k < poly.corners; k++)
    {
      const poly_vertex &a = before[k], &c = poly.corner[k];
      if (a.pz > 0 && c.pz > 0)
      {
        const float ax = a.x / a.pz, ay = a.y / a.pz, cx = c.x / c.pz, cy = c.y / c.pz;
        if (std::fabs(ax) < 1000.f && std::fabs(ay) < 1000.f && std::fabs(cx) < 1000.f && std::fabs(cy) < 1000.f)
        {
          const float dx = ax - cx, dy = ay - cy;
          seen[poly.object]++;
          seen_near[poly.object] += dx * dx + dy * dy < 80.f * 80.f && std::fabs(a.pz - c.pz) < 0.5f * std::max(a.pz, c.pz);
          continue;
        }
      }
      const float p[3] = {a.x / fx, a.y / fy, a.pz}, q[3] = {c.x / fx, c.y / fy, c.pz};
      const float d = (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]);
      const float far = std::max(p[0] * p[0] + p[1] * p[1] + p[2] * p[2], q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
      off[poly.object]++;
      off_near[poly.object] += d < 0.25f * far;
    }
  }
  r.close.assign(objects, 0);
  for (size_t o = 0; o < objects; o++)
    r.close[o] = seen[o] ? 2 * seen_near[o] >= seen[o] : off[o] && off_near[o] == off[o];
  return r;
}

bool FrameMotion::scenery_axes(const polygon *list, u32 count, float up[3], float x[3], const float *near_up) const
{
  return ObjectMotion::scenery_axes(by_objects ? nullptr : weights(list, count).data(), up, x, near_up);
}

/* where a polygon was in the previous list: its corners there, or carried back with its object */
bool FrameMotion::previous(const polygon &poly, poly_vertex *out) const
{
  const auto was = m_prev.find(poly.key);
  if (was != m_prev.end() && was->second.corners == poly.corners)
  {
    std::copy(was->second.corner, was->second.corner + poly.corners, out);
    return true;
  }
  return carry_back(poly, out);
}

/* A polygon of an object followed from the previous list, not drawn there: its corners where its
 * object would have put them then (its corners now in the object's own space, through the
 * object's axes and origin of then) */
bool FrameMotion::carry_back(const polygon &poly, poly_vertex *out) const
{
  if (poly.object >= m_objects.size()) return false;
  /* its own object's place then, or else its carrier's (finish) */
  if (!m_prev_objects.count(m_objects[poly.object].key)) return carry_with(poly, carrier(poly.object), out);
  return carry_with(poly, int(poly.object), out);
}

/* poly's corners where the object `by` of this list would have put them in the previous list */
bool FrameMotion::carry_with(const polygon &poly, int by, poly_vertex *out) const
{
  if (by < 0 || size_t(by) >= m_objects.size()) return false;
  const ObjectPlace &now = m_objects[by];
  const auto b = m_prev_objects.find(now.key);
  if (!now.placed || b == m_prev_objects.end() || !b->second.placed) return false;
  const ObjectPlace &was = b->second;
  if (now.fx == 0.f || now.fy == 0.f) return false;
  /* the axes are the rows of m: a point is origin + sum of its coordinates times the axes */
  const float *m = now.axes;
  const float c00 = m[4] * m[8] - m[5] * m[7], c01 = m[5] * m[6] - m[3] * m[8], c02 = m[3] * m[7] - m[4] * m[6];
  const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
  if (!(std::fabs(det) > 1e-12f)) return false;
  const float inv[9] = {c00 / det, (m[2] * m[7] - m[1] * m[8]) / det, (m[1] * m[5] - m[2] * m[4]) / det,
                        c01 / det, (m[0] * m[8] - m[2] * m[6]) / det, (m[2] * m[3] - m[0] * m[5]) / det,
                        c02 / det, (m[1] * m[6] - m[0] * m[7]) / det, (m[0] * m[4] - m[1] * m[3]) / det};
  for (int i = 0; i < poly.corners; i++)
  {
    const poly_vertex &c = poly.corner[i];
    const float r[3] = {(c.x - now.origin.x) / now.fx, (c.y - now.origin.y) / now.fy, c.pz - now.origin.z};
    float l[3], p[3];
    for (int a = 0; a < 3; a++) l[a] = r[0] * inv[3 * 0 + a] + r[1] * inv[3 * 1 + a] + r[2] * inv[3 * 2 + a];
    for (int k = 0; k < 3; k++) p[k] = l[0] * was.axes[k] + l[1] * was.axes[3 + k] + l[2] * was.axes[6 + k];
    out[i] = c;
    out[i].x = was.origin.x + p[0] * was.fx; out[i].y = was.origin.y + p[1] * was.fy; out[i].pz = was.origin.z + p[2];
  }
  return true;
}

int FrameMotion::place(const polygon &poly, float t, const Turns &turns, poly_vertex *out) const
{
  if (!(t < 1.f && poly.corners >= 3 && poly.planes < m_planes.size())) return -1;
  const float *camera = turns.camera;
  /* a wheel: an object that turned on its own since the previous list. Its corners blended in a
   * straight line would cut across the circle they turn on (the wheel shrinking and folding,
   * seen double), so it keeps this list's shape, turned back by the camera's turn only, and
   * travels with its vehicle as far as its origin (the hub) went (Sega Rally 2's) */
  const ObjectPlace *spin_now = nullptr, *spin_before = nullptr;
  if (poly.object < turns.spins.size() && turns.spins[poly.object])
  {
    spin_now = &m_objects[poly.object];
    const Point &a = m_prev_objects.find(spin_now->key)->second.origin, &c = spin_now->origin;
    bool near = a.z > 0 && c.z > 0;
    if (near)
    {
      const float dx = a.x / a.z - c.x / c.z, dy = a.y / a.z - c.y / c.z;
      near = dx * dx + dy * dy < 80.f * 80.f && std::fabs(a.z - c.z) < 0.5f * std::max(a.z, c.z);
    }
    if (near) spin_before = &m_prev_objects.find(spin_now->key)->second;
  }
  if (spin_before && spin_now->fx != 0.f && spin_now->fy != 0.f)
  {
    poly_vertex in[8], clipped[8];
    const Point &o0 = spin_before->origin, &o1 = spin_now->origin;
    for (int i = 0; i < poly.corners; i++)
    {
      const poly_vertex &c = poly.corner[i];
      const float r[3] = {(c.x - o1.x) / spin_now->fx, (c.y - o1.y) / spin_now->fy, c.pz - o1.z};
      float b[3];
      for (int k = 0; k < 3; k++) b[k] = camera[k] * r[0] + camera[3 + k] * r[1] + camera[6 + k] * r[2];   /* camera^T r */
      const float bx = o0.x + b[0] * spin_before->fx, by = o0.y + b[1] * spin_before->fy, bz = o0.z + b[2];
      in[i] = c;
      in[i].x = bx + (c.x - bx) * t; in[i].y = by + (c.y - by) * t; in[i].pz = bz + (c.pz - bz) * t;
    }
    int kept = poly.corners;
    for (int k = 0; k < 4 && kept > 0; k++)
    {
      kept = Model2Video::clip_polygon(in, kept, clipped, m_planes[poly.planes][k]);
      for (int j = 0; j < kept; j++) in[j] = clipped[j];
    }
    if (kept < 3) return 0;
    std::copy(in, in + kept, out);
    return kept;
  }
  if (spin_now) return -1;
  /* where it was: in the previous list, or, when it was not drawn there (turned away, outside the
   * window, under another's clipping), carried back with its object (a door frame's side coming
   * into sight while the rest of the frame moves) */
  poly_vertex before[8];
  if (!previous(poly, before)) return -1;
  /* and its object not too far from where it was (turns()); else carried by its carrier, if that
   * is (the same picture of smoke over another car in the previous list) */
  if (poly.object >= turns.close.size()) return -1;
  if (!turns.close[poly.object])
  {
    const int by = carrier(poly.object);
    if (by < 0 || !turns.close[by] || (size_t(by) < turns.spins.size() && turns.spins[by]) || !carry_with(poly, by, before)) return -1;
  }
  poly_vertex in[8], clipped[8];
  for (int i = 0; i < poly.corners; i++)
  {
    const poly_vertex &a = before[i], &c = poly.corner[i];
    in[i] = c;
    in[i].x = a.x + (c.x - a.x) * t; in[i].y = a.y + (c.y - a.y) * t; in[i].pz = a.pz + (c.pz - a.pz) * t;
  }
  int kept = poly.corners;
  for (int k = 0; k < 4 && kept > 0; k++)
  {
    kept = Model2Video::clip_polygon(in, kept, clipped, m_planes[poly.planes][k]);
    for (int j = 0; j < kept; j++) in[j] = clipped[j];
  }
  if (kept < 3) return 0;                       /* out of the window at this moment */
  std::copy(in, in + kept, out);
  return kept;
}

int FrameMotion::place_steady(const polygon &poly, float t, poly_vertex *out) const
{
  if (poly.object >= m_objects.size() || poly.corners < 3 || poly.planes >= m_planes.size()) return -1;
  const ObjectPlace &now = m_objects[poly.object];
  if (!now.steady) return -1;
  /* the previous list's average: its own steady place (the same as where it was, when it was not
   * steady there) */
  const auto b = m_prev_objects.find(now.key);
  const ObjectPlace &was = b != m_prev_objects.end() ? b->second : now;
  const float *m = now.axes;
  const float c00 = m[4] * m[8] - m[5] * m[7], c01 = m[5] * m[6] - m[3] * m[8], c02 = m[3] * m[7] - m[4] * m[6];
  const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
  if (!(std::fabs(det) > 1e-12f)) return -1;
  const float inv[9] = {c00 / det, (m[2] * m[7] - m[1] * m[8]) / det, (m[1] * m[5] - m[2] * m[4]) / det,
                        c01 / det, (m[0] * m[8] - m[2] * m[6]) / det, (m[2] * m[3] - m[0] * m[5]) / det,
                        c02 / det, (m[1] * m[6] - m[0] * m[7]) / det, (m[0] * m[4] - m[1] * m[3]) / det};
  /* the place drawn: t of the way from the previous average to this one */
  const float s = std::clamp(t, 0.f, 1.f);
  float axes[9];
  for (int k = 0; k < 9; k++) axes[k] = was.steady_axes[k] + (now.steady_axes[k] - was.steady_axes[k]) * s;
  const float wx = was.fx != 0.f ? was.steady_origin.x / was.fx : 0.f, wy = was.fy != 0.f ? was.steady_origin.y / was.fy : 0.f;
  const float ox = wx + (now.steady_origin.x / now.fx - wx) * s, oy = wy + (now.steady_origin.y / now.fy - wy) * s;
  const float oz = was.steady_origin.z + (now.steady_origin.z - was.steady_origin.z) * s;
  poly_vertex in[8], clipped[8];
  for (int i = 0; i < poly.corners; i++)
  {
    const poly_vertex &c = poly.corner[i];
    const float r[3] = {(c.x - now.origin.x) / now.fx, (c.y - now.origin.y) / now.fy, c.pz - now.origin.z};
    float l[3], p[3];
    for (int a = 0; a < 3; a++) l[a] = r[0] * inv[3 * 0 + a] + r[1] * inv[3 * 1 + a] + r[2] * inv[3 * 2 + a];
    for (int k = 0; k < 3; k++) p[k] = l[0] * axes[k] + l[1] * axes[3 + k] + l[2] * axes[6 + k];
    in[i] = c;
    in[i].x = (ox + p[0]) * now.fx; in[i].y = (oy + p[1]) * now.fy; in[i].pz = oz + p[2];
  }
  int kept = poly.corners;
  for (int k = 0; k < 4 && kept > 0; k++)
  {
    kept = Model2Video::clip_polygon(in, kept, clipped, m_planes[poly.planes][k]);
    for (int j = 0; j < kept; j++) in[j] = clipped[j];
  }
  if (kept < 3) return 0;
  std::copy(in, in + kept, out);
  return kept;
}
