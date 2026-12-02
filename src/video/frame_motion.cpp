/* MOTION SMOOTH (frame_motion.h): polygons followed from one display list to the next. */
#include "frame_motion.h"
#include <algorithm>
#include <cmath>
#include <cstring>

/* poly_vertex's parameters, named as model2_video.cpp names them */
#define pz p[0]

static void place_map(const float *axes, const Model2Video::poly_vertex &origin, float fx, float fy, float *map);
static void after(const float *b, const float *a, float *out);

void FrameMotion::whole(u32 object, u32 faces, const float *box)
{
  if (object >= m_objects.size()) return;
  m_objects[object].faces = m_objects[object].weight = faces;
  std::copy(box, box + 6, m_objects[object].box);
}

/* an object drawn again in this list (several enemies of one model) is told apart by how many
 * times it was drawn before; which copy of the previous list it follows is decided once the
 * list is complete (finish) */
void FrameMotion::begin_object(uint64_t what, uint64_t shape, bool placed, const float *matrix, const poly_vertex &focus)
{
  const u32 copy = m_copies[what]++;
  ObjectPlace o{what, shape, what * 0x9e3779b97f4a7c15ull + copy, {}, {}, focus.x, focus.y, placed};
  const float *m = matrix;
  std::copy(m, m + 9, o.axes);
  o.origin.x = m[9] * focus.x; o.origin.y = m[10] * focus.y; o.origin.pz = m[11];
  std::copy(o.axes, o.axes + 9, o.steady_axes);
  o.steady_origin = o.origin;
  m_object_poly = 0;
  m_objects.push_back(o);
}

/* How far apart two places of a copy are: in front of the camera, the difference in direction
 * (the origin on the screen, without the focus: a turn of the camera moves every object the
 * same) and in depth as a part of it (a row of trees going away from the camera is one point on
 * the screen); else in the camera's space, after all of those in front */
static float apart(const Model2Video::poly_vertex &a, float afx, float afy, const Model2Video::poly_vertex &b, float bfx, float bfy)
{
  if (afx == 0.f || afy == 0.f || bfx == 0.f || bfy == 0.f) return 1e30f;
  const float ax = a.x / afx, ay = a.y / afy, bx = b.x / bfx, by = b.y / bfy;
  if (a.pz > 0 && b.pz > 0)
  {
    const float dx = ax / a.pz - bx / b.pz, dy = ay / a.pz - by / b.pz, dz = (a.pz - b.pz) / std::max(a.pz, b.pz);
    return dx * dx + dy * dy + dz * dz;
  }
  const float ex = ax - bx, ey = ay - by, ez = a.pz - b.pz, s = std::fabs(a.pz) + std::fabs(b.pz) + 1.f;
  return 16.f + (ex * ex + ey * ey + ez * ez) / (s * s);
}

void FrameMotion::finish(polygon *list, u32 count)
{
  /* the copies of each object in this list, then the pairs with the previous list's copies,
   * nearest first: drawn in another order, or with a new one coming in at the edge (a building's
   * shutters), a copy no longer takes the place of another */
  std::unordered_map<uint64_t, std::vector<u32>> now;
  for (u32 i = 0; i < m_objects.size(); i++) now[m_objects[i].what].push_back(i);
  std::vector<uint64_t> key(m_objects.size(), 0);
  std::vector<char> keyed(m_objects.size(), 0);
  struct Pair { float d; u32 now, was; };
  std::vector<Pair> pairs;
  for (auto &[what, copies] : now)
  {
    const auto was = m_prev_copies.find(what);
    if (was == m_prev_copies.end()) continue;
    const std::vector<const ObjectPlace *> &before = was->second;
    bool placed = true;
    for (u32 c : copies) placed = placed && m_objects[c].placed;
    for (const ObjectPlace *b : before) placed = placed && b->placed;
    if (!placed || (copies.size() == 1 && before.size() == 1))
    {
      /* points given as they are (no place to compare), or one copy each: in the same turn */
      for (u32 c : copies)
        for (const ObjectPlace *b : before)
          if (b->key == m_objects[c].key) { key[c] = b->key; keyed[c] = 1; }
      if (copies.size() == 1 && before.size() == 1) { key[copies[0]] = before[0]->key; keyed[copies[0]] = 1; }
      continue;
    }
    pairs.clear();
    for (u32 c : copies)
      for (u32 k = 0; k < before.size(); k++)
      {
        const ObjectPlace &o = m_objects[c], &b = *before[k];
        /* (copies at one place, a sign's two faces: the one turned as it was) */
        float turned = 0.f;
        for (int a = 0; a < 9; a++) turned += (o.axes[a] - b.axes[a]) * (o.axes[a] - b.axes[a]);
        pairs.push_back({apart(o.origin, o.fx, o.fy, b.origin, b.fx, b.fy) + 1e-4f * turned, c, k});
      }
    std::sort(pairs.begin(), pairs.end(), [](const Pair &a, const Pair &b) { return a.d < b.d || (a.d == b.d && (a.now < b.now || (a.now == b.now && a.was < b.was))); });
    std::vector<char> used(before.size(), 0);
    for (const Pair &p : pairs)
      if (!keyed[p.now] && !used[p.was] && p.d < 1e29f) { key[p.now] = before[p.was]->key; keyed[p.now] = used[p.was] = 1; }
  }
  /* the copies with none to follow among the same textures: the nearest object of the same shape
   * of the previous list that none follows. The game changes an object's textures from one list
   * to the next and keeps its polygons: the smoke over a burning car, its pictures one after
   * another, and a car shot, white for one list. Each of them, drawn where it is now between two
   * lists, ran half a list ahead of the car it is on, a second picture beside it */
  std::unordered_set<uint64_t> taken;
  for (size_t i = 0; i < m_objects.size(); i++) if (keyed[i]) taken.insert(key[i]);
  std::unordered_map<uint64_t, std::vector<const ObjectPlace *>> shapes;
  for (const auto &[k, o] : m_prev_objects)
    if (o.shape && o.placed && !taken.count(k)) shapes[o.shape].push_back(&o);
  pairs.clear();
  std::vector<const ObjectPlace *> free_before;
  for (u32 c = 0; c < m_objects.size(); c++)
  {
    const ObjectPlace &o = m_objects[c];
    if (keyed[c] || !o.shape || !o.placed) continue;
    const auto was = shapes.find(o.shape);
    if (was == shapes.end()) continue;
    for (const ObjectPlace *b : was->second)
    {
      const float d = apart(o.origin, o.fx, o.fy, b->origin, b->fx, b->fy);
      if (d < 0.25f * 0.25f) { pairs.push_back({d, c, u32(free_before.size())}); free_before.push_back(b); }
    }
  }
  std::sort(pairs.begin(), pairs.end(), [&](const Pair &a, const Pair &b) {
    return a.d < b.d || (a.d == b.d && (a.now < b.now || (a.now == b.now && free_before[a.was]->key < free_before[b.was]->key)));
  });
  for (const Pair &p : pairs)
  {
    const uint64_t k = free_before[p.was]->key;
    if (keyed[p.now] || taken.count(k)) continue;
    key[p.now] = k; keyed[p.now] = 1; taken.insert(k);
  }
  /* the copies with none to follow: a key of their own, found in neither list */
  std::unordered_set<uint64_t> keys;
  for (size_t i = 0; i < m_objects.size(); i++) if (keyed[i]) keys.insert(key[i]);
  for (size_t i = 0; i < m_objects.size(); i++)
  {
    if (keyed[i]) continue;
    uint64_t k = m_objects[i].key;
    while (keys.count(k) || m_prev_objects.count(k)) k = k * 0x100000001b3ull + 1;
    key[i] = k;
    keys.insert(k);
  }
  for (size_t i = 0; i < m_objects.size(); i++) m_objects[i].key = key[i];
  /* STEADY COCKPIT (place_steady): the objects of the car the players ride in, near the camera
   * in both lists (their origin within COCKPIT of it, moved less than a quarter of a unit), and
   * shaking: back the other way since the list before, or hardly moved (or so the list before).
   * Not a piece of scenery that the camera only passes close by, which moves the same way list
   * after list (FILE 2's right-hand route, the corridor: a wall drawn half a list behind its
   * neighbour, and a crack between them that showed what was behind); and never a piece of the
   * world (mark_world: known by its model and place, whatever it does) */
  constexpr float STILL = 0.02f;
  for (size_t i = 0; i < m_objects.size(); i++)
  {
    ObjectPlace &o = m_objects[i];
    if (!keyed[i] || !o.placed || o.fx == 0.f || o.fy == 0.f) continue;
    const auto was = m_prev_objects.find(key[i]);
    if (was == m_prev_objects.end() || !was->second.placed || was->second.fx == 0.f || was->second.fy == 0.f) continue;
    const ObjectPlace &b = was->second;
    const float x = o.origin.x / o.fx, y = o.origin.y / o.fy, z = o.origin.pz;
    const float dx = x - b.origin.x / b.fx, dy = y - b.origin.y / b.fy, dz = z - b.origin.pz;
    o.moved[0] = dx, o.moved[1] = dy, o.moved[2] = dz, o.moved_known = true;
    if (!steady_cockpit || o.world) continue;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (x * x + y * y + z * z >= COCKPIT * COCKPIT || d2 >= 0.25f * 0.25f) continue;
    o.shook = d2 < STILL * STILL || (b.moved_known && dx * b.moved[0] + dy * b.moved[1] + dz * b.moved[2] < 0.f);
    if (!o.shook && !(b.steady && b.shook)) continue;   /* (one list the same way after a shake: still the car) */
    o.steady = true;
    for (int k = 0; k < 9; k++) o.steady_axes[k] = 0.5f * (o.axes[k] + b.axes[k]);
    o.steady_origin.x = 0.5f * (o.origin.x + b.origin.x / b.fx * o.fx);
    o.steady_origin.y = 0.5f * (o.origin.y + b.origin.y / b.fy * o.fy);
    o.steady_origin.pz = 0.5f * (o.origin.pz + b.origin.pz);
  }
  /* each object's carrier: the nearest other object followed from the previous list, within 3
   * units of it. An object with nothing of its own to follow, or too far from what it follows
   * (turns), moves between two lists as its carrier does: the smoke over a burning car is
   * another object in each list (its pictures one after another are as many objects, the same
   * picture over another car the list before), and drawn where it is now it ran half a list
   * ahead of the car it rises from */
  m_carrier.assign(m_objects.size(), -1);
  /* (a bigger object than the one carried: two pictures of smoke over one car share a place) */
  std::vector<u32> polys(m_objects.size(), 0);
  if (by_objects)
    for (size_t i = 0; i < m_objects.size(); i++) polys[i] = m_objects[i].weight;
  else
  {
    for (u32 i = 0; i < count; i++) if (list[i].object < polys.size()) polys[list[i].object]++;
    for (const polygon &p : m_outside) if (p.object < polys.size()) polys[p.object]++;
  }
  for (size_t i = 0; i < m_objects.size(); i++)
  {
    const ObjectPlace &o = m_objects[i];
    if (!o.placed || o.fx == 0.f || o.fy == 0.f) continue;
    float best = 3.f * 3.f;
    for (size_t c = 0; c < m_objects.size(); c++)
    {
      const ObjectPlace &b = m_objects[c];
      if (c == i || !keyed[c] || !b.placed || b.fx == 0.f || b.fy == 0.f || polys[c] < 3 || polys[c] <= polys[i]) continue;
      const float dx = o.origin.x / o.fx - b.origin.x / b.fx, dy = o.origin.y / o.fy - b.origin.y / b.fy, dz = o.origin.pz - b.origin.pz;
      const float d = dx * dx + dy * dy + dz * dz;
      if (d < best) best = d, m_carrier[i] = int(c);
    }
  }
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
  m_prev_objects.clear();
  m_prev_copies.clear();
  for (const ObjectPlace &o : m_objects) m_prev_objects[o.key] = o;
  for (auto &[key, o] : m_prev_objects) m_prev_copies[o.what].push_back(&o);
  m_objects.clear();
  m_copies.clear();
  m_planes.clear();
}

/* each object's weight: how many polygons it has in this list (the scenery, most of them; by
 * their area instead, a few big pieces far away, a backdrop turning on its own, could outweigh
 * the rest and stand for the camera) */
std::vector<double> FrameMotion::weights(const polygon *list, u32 count) const
{
  std::vector<double> polys(m_objects.size(), 0.0);
  if (by_objects)
    for (size_t o = 0; o < polys.size(); o++) polys[o] = double(m_objects[o].weight);   /* (whole, weigh) */
  else
    for (u32 i = 0; i < count; i++)
      if (list[i].object < polys.size()) polys[list[i].object] += 1.0;
  return polys;
}

/* how each object turned since the previous list (in the camera's space), the camera's own turn
 * (the one most of the polygons share: the scenery), and the objects that turned on their own by
 * more than 10 degrees: wheels, the lock-on sight's spikes */
FrameMotion::Turns FrameMotion::turns(const polygon *list, u32 count) const
{
  Turns r;
  float *camera = r.camera;
  const size_t objects = m_objects.size();
  std::vector<std::array<float, 9>> turn(objects);
  std::vector<char> known(objects, 0);
  const std::vector<double> polys = weights(list, count);
  for (size_t o = 0; o < objects; o++)
  {
    const ObjectPlace &now = m_objects[o];
    if (!now.placed) continue;
    const auto before = m_prev_objects.find(now.key);
    if (before == m_prev_objects.end() || !before->second.placed) continue;
    float q[9], p[9];
    bool ok = true;
    for (int a = 0; a < 3 && ok; a++)
    {
      const float *pa = before->second.axes + 3 * a, *qa = now.axes + 3 * a;
      const float lp = std::sqrt(pa[0] * pa[0] + pa[1] * pa[1] + pa[2] * pa[2]), lq = std::sqrt(qa[0] * qa[0] + qa[1] * qa[1] + qa[2] * qa[2]);
      ok = lp > 0.f && lq > 0.f;
      for (int k = 0; k < 3 && ok; k++) p[3 * a + k] = pa[k] / lp, q[3 * a + k] = qa[k] / lq;
    }
    /* only axes square to each other turn as a rotation: a squashed object's (cos 0.9 between
     * two of its axes) read as turning with everything, was taken for the camera, and the
     * wheels turned back by it came out stretched (a truck's, halfway between two lists) */
    for (const float *m : {p, q})
      for (int a = 0; a < 3 && ok; a++)
      {
        const float *u = m + 3 * a, *v = m + 3 * ((a + 1) % 3);
        ok = std::fabs(u[0] * v[0] + u[1] * v[1] + u[2] * v[2]) < 0.02f;
      }
    if (!ok) continue;
    /* now · before^T: the columns are the object's axes as the camera sees them */
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++)
        turn[o][3 * i + j] = q[i] * p[j] + q[3 + i] * p[3 + j] + q[6 + i] * p[6 + j];
    known[o] = 1;
  }
  /* (by_objects: with pieces of the world in the list (mark_world), the scenery itself, only they
   * vote: by their faces, seen or not, the players' car all around the camera can weigh more than
   * the street it shakes over. One of them alone will not do: a copy of a model taken for another
   * copy of it in the previous list, as one leaves and another comes, seems to have turned) */
  bool of_world = false;
  for (size_t o = 0; by_objects && o < objects && !of_world; o++) of_world = known[o] && m_objects[o].world;
  const auto votes = [&](size_t o) { return known[o] && (!of_world || m_objects[o].world); };
  std::vector<size_t> big;
  for (size_t o = 0; o < objects; o++) if (votes(o)) big.push_back(o);
  std::sort(big.begin(), big.end(), [&](size_t a, size_t b) { return polys[a] > polys[b]; });
  if (big.size() > 24) big.resize(24);
  const auto agree = [&](const std::array<float, 9> &a, const float *b) {
    float tr = 0.f;
    for (int k = 0; k < 9; k++) tr += a[k] * b[k];
    return tr;
  };
  /* the turn that most of the scenery shares within 3 degrees */
  double best = 0.0;
  size_t chosen = 0;
  const float loose = 1.f + 2.f * 0.9986f;
  for (size_t c : big)
  {
    double weight = 0.0;
    for (size_t o = 0; o < objects; o++)
      if (votes(o) && agree(turn[o], turn[c].data()) > loose) weight += polys[o];
    if (weight > best) best = weight, chosen = c;
  }
  /* and of those, the one nearest to all the others: the scenery's objects all turn exactly as the
   * camera did, an enemy turning a degree a list agrees with them too but stands apart */
  if (best > 0.0)
  {
    double least = 1e300;
    for (size_t c : big)
    {
      if (agree(turn[c], turn[chosen].data()) <= loose) continue;
      double cost = 0.0;
      for (size_t o = 0; o < objects; o++)
        if (votes(o) && agree(turn[o], turn[chosen].data()) > loose) cost += polys[o] * double(3.f - agree(turn[o], turn[c].data()));
      if (cost < least) least = cost, std::copy(turn[c].begin(), turn[c].end(), camera);
    }
  }
  r.found = best > 0.0;
  /* each object not too far from where it was in the previous list (else a camera cut, or the
   * object used again for another): told by most of its corners seen near the window, 80 pixels
   * at most and their depth by half at most; when none is (a road piece under the car, from far
   * to the left of the window to far to the right), by all of them in the camera's space, as a
   * part of their distance (one just in front of the camera throws its point far off). Decided
   * for the whole object: a door frame partly blended, partly where it is now, was seen split */
  std::vector<u32> seen(objects, 0), seen_near(objects, 0), off(objects, 0), off_near(objects, 0);
  /* (by_objects: the same of the 8 corners of each object's box, where the object puts them now
   * and where it, or else its carrier, put them in the previous list: between()'s `was`. Most of
   * them are out of the window, where a turn of the camera moves a point many more pixels than in
   * its middle, or behind the camera: each is told by the angle it moved as the camera sees it,
   * what 80 pixels are in the middle of the window, and its distance by half at most. Or the
   * box's middle alone is near: the corners of something long turning on itself, a helicopter's
   * blades, go further than most of its polygons' do) */
  for (size_t o = 0; by_objects && o < objects; o++)
  {
    const ObjectPlace &now = m_objects[o];
    if (!now.placed || !now.faces || now.fx == 0.f || now.fy == 0.f) continue;
    float here[12], was[12], back[12];
    place_map(now.axes, now.origin, now.fx, now.fy, here);
    /* (wfx, wfy: the lens `was` is through, the previous list's: another during a zoom) */
    float wfx = 0.f, wfy = 0.f;
    const auto b = m_prev_objects.find(now.key);
    if (b != m_prev_objects.end() && b->second.placed)
    {
      wfx = b->second.fx, wfy = b->second.fy;
      place_map(b->second.axes, b->second.origin, wfx, wfy, was);
    }
    else if (const int by = carrier(u32(o)); carried(by, back))
    {
      const ObjectPlace &with = m_prev_objects.find(m_objects[size_t(by)].key)->second;
      wfx = with.fx, wfy = with.fy;
      after(back, here, was);
    }
    else continue;
    if (wfx == 0.f || wfy == 0.f) continue;
    const float most = 80.f / std::max(std::fabs(now.fx), std::fabs(now.fy));
    for (int corner = 0; corner < 9; corner++)
    {
      float m[3] = {now.box[corner & 1 ? 3 : 0], now.box[corner & 2 ? 4 : 1], now.box[corner & 4 ? 5 : 2]};
      if (corner == 8) for (int k = 0; k < 3; k++) m[k] = 0.5f * (now.box[k] + now.box[3 + k]);   /* (its middle) */
      float a[3], c[3];
      for (int k = 0; k < 3; k++)
      {
        a[k] = was[4 * k] * m[0] + was[4 * k + 1] * m[1] + was[4 * k + 2] * m[2] + was[4 * k + 3];
        c[k] = here[4 * k] * m[0] + here[4 * k + 1] * m[1] + here[4 * k + 2] * m[2] + here[4 * k + 3];
      }
      a[0] /= wfx, a[1] /= wfy, c[0] /= now.fx, c[1] /= now.fy;
      const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lc = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
      const float x[3] = {a[1] * c[2] - a[2] * c[1], a[2] * c[0] - a[0] * c[2], a[0] * c[1] - a[1] * c[0]};
      const float turned = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]), along = a[0] * c[0] + a[1] * c[1] + a[2] * c[2];
      const bool near = along > 0.f && turned < most * la * lc && std::fabs(la - lc) < 0.5f * std::max(la, lc);
      if (corner < 8) seen[o]++, seen_near[o] += near;
      else if (near) seen_near[o] = seen[o];
    }
  }
  for (u32 i = 0; !by_objects && i < count; i++)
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
  r.near.assign(objects, 0);
  for (size_t o = 0; o < objects; o++)
    r.near[o] = seen[o] ? 2 * seen_near[o] >= seen[o] : off[o] && off_near[o] == off[o];
  r.spins.assign(objects, 0);
  for (size_t o = 0; o < objects; o++)
    r.spins[o] = known[o] && agree(turn[o], camera) < 1.f + 2.f * 0.9848f;   /* 10 degrees */
  return r;
}

bool FrameMotion::scenery_axes(const polygon *list, u32 count, float up[3], float x[3], const float *near_up_hint) const
{
  const size_t objects = m_objects.size();
  std::vector<u32> polys(objects, 0);
  if (by_objects)
    for (size_t o = 0; o < objects; o++) polys[o] = m_objects[o].weight;   /* (whole, weigh) */
  else
    for (u32 i = 0; i < count; i++)
      if (list[i].object < objects) polys[list[i].object]++;
  struct Axes { float y[3], x[3]; u32 polys; };
  std::vector<Axes> all;
  for (size_t o = 0; o < objects; o++)
  {
    const ObjectPlace &ob = m_objects[o];
    if (!ob.placed || polys[o] == 0) continue;
    const float *ax = ob.axes, *ay = ob.axes + 3;
    const float lx = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]), ly = std::sqrt(ay[0] * ay[0] + ay[1] * ay[1] + ay[2] * ay[2]);
    if (!(lx > 0.f && ly > 0.f)) continue;
    Axes a;
    for (int k = 0; k < 3; k++) a.x[k] = ax[k] / lx, a.y[k] = ay[k] / ly;
    a.polys = polys[o];
    all.push_back(a);
  }
  if (all.empty()) return false;
  const auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  /* the up axis: the one with most polygons within 3 degrees of it (among those near the one
   * given: in the jewelry shop more polygons lie on their side than stand) */
  uint64_t best = 0;
  for (const Axes &c : all)
  {
    if (near_up_hint && dot(c.y, near_up_hint) < 0.9962f) continue;
    uint64_t weight = 0;
    for (const Axes &a : all) if (dot(a.y, c.y) > 0.9986f) weight += a.polys;
    if (weight > best) best = weight, std::copy(c.y, c.y + 3, up);
  }
  if (best == 0) return false;
  /* and in that group, the one most share exactly (a quarter of a degree): the objects only
   * turned about it, the scenery's own up as the camera sees it; the others tilted a little
   * (a ramp, a sign) took it a degree or two off, another way in each list */
  best = 0;
  float near_up[3];
  std::copy(up, up + 3, near_up);
  for (const Axes &c : all)
  {
    if (dot(c.y, near_up) < 0.9986f) continue;
    uint64_t weight = 0;
    for (const Axes &a : all) if (dot(a.y, c.y) > 0.99999f) weight += a.polys;
    if (weight > best) best = weight, std::copy(c.y, c.y + 3, up);
  }
  /* the x axis, among the objects standing on that up axis */
  best = 0;
  for (const Axes &c : all)
  {
    if (dot(c.y, up) < 0.9986f) continue;
    uint64_t weight = 0;
    for (const Axes &a : all) if (dot(a.y, up) > 0.9986f && dot(a.x, c.x) > 0.9986f) weight += a.polys;
    if (weight > best) best = weight, std::copy(c.x, c.x + 3, x);
  }
  if (best == 0) return false;
  /* and as for up, the one most share exactly */
  best = 0;
  float near_x[3];
  std::copy(x, x + 3, near_x);
  for (const Axes &c : all)
  {
    if (dot(c.y, up) < 0.9986f || dot(c.x, near_x) < 0.9986f) continue;
    uint64_t weight = 0;
    for (const Axes &a : all) if (dot(a.y, up) > 0.9986f && dot(a.x, c.x) > 0.99999f) weight += a.polys;
    if (weight > best) best = weight, std::copy(c.x, c.x + 3, x);
  }
  return true;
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
    const float r[3] = {(c.x - now.origin.x) / now.fx, (c.y - now.origin.y) / now.fy, c.pz - now.origin.pz};
    float l[3], p[3];
    for (int a = 0; a < 3; a++) l[a] = r[0] * inv[3 * 0 + a] + r[1] * inv[3 * 1 + a] + r[2] * inv[3 * 2 + a];
    for (int k = 0; k < 3; k++) p[k] = l[0] * was.axes[k] + l[1] * was.axes[3 + k] + l[2] * was.axes[6 + k];
    out[i] = c;
    out[i].x = was.origin.x + p[0] * was.fx; out[i].y = was.origin.y + p[1] * was.fy; out[i].pz = was.origin.pz + p[2];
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
    const poly_vertex &a = m_prev_objects.find(spin_now->key)->second.origin, &c = spin_now->origin;
    bool near = a.pz > 0 && c.pz > 0;
    if (near)
    {
      const float dx = a.x / a.pz - c.x / c.pz, dy = a.y / a.pz - c.y / c.pz;
      near = dx * dx + dy * dy < 80.f * 80.f && std::fabs(a.pz - c.pz) < 0.5f * std::max(a.pz, c.pz);
    }
    if (near) spin_before = &m_prev_objects.find(spin_now->key)->second;
  }
  if (spin_before && spin_now->fx != 0.f && spin_now->fy != 0.f)
  {
    poly_vertex in[8], clipped[8];
    const poly_vertex &o0 = spin_before->origin, &o1 = spin_now->origin;
    for (int i = 0; i < poly.corners; i++)
    {
      const poly_vertex &c = poly.corner[i];
      const float r[3] = {(c.x - o1.x) / spin_now->fx, (c.y - o1.y) / spin_now->fy, c.pz - o1.pz};
      float b[3];
      for (int k = 0; k < 3; k++) b[k] = camera[k] * r[0] + camera[3 + k] * r[1] + camera[6 + k] * r[2];   /* camera^T r */
      const float bx = o0.x + b[0] * spin_before->fx, by = o0.y + b[1] * spin_before->fy, bz = o0.pz + b[2];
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
  if (poly.object >= turns.near.size()) return -1;
  if (!turns.near[poly.object])
  {
    const int by = carrier(poly.object);
    if (by < 0 || !turns.near[by] || (size_t(by) < turns.spins.size() && turns.spins[by]) || !carry_with(poly, by, before)) return -1;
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
  const float oz = was.steady_origin.pz + (now.steady_origin.pz - was.steady_origin.pz) * s;
  poly_vertex in[8], clipped[8];
  for (int i = 0; i < poly.corners; i++)
  {
    const poly_vertex &c = poly.corner[i];
    const float r[3] = {(c.x - now.origin.x) / now.fx, (c.y - now.origin.y) / now.fy, c.pz - now.origin.pz};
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

/* ---- SCENE DRAWN: an object's motion as matrices (frame_motion.h, Between) ---- */

/* where an object puts a point of its model: 3 rows of 4, x and y through its lens */
static void place_map(const float *axes, const Model2Video::poly_vertex &origin, float fx, float fy, float *map)
{
  const float f[3] = {fx, fy, 1.f}, o[3] = {origin.x, origin.y, origin.p[0]};
  for (int k = 0; k < 3; k++)
  {
    for (int j = 0; j < 3; j++) map[4 * k + j] = axes[3 * j + k] * f[k];
    map[4 * k + 3] = o[k];
  }
}

/* b after a: both 3 rows of 4 */
static void after(const float *b, const float *a, float *out)
{
  for (int k = 0; k < 3; k++)
  {
    for (int j = 0; j < 4; j++) out[4 * k + j] = b[4 * k] * a[j] + b[4 * k + 1] * a[4 + j] + b[4 * k + 2] * a[8 + j];
    out[4 * k + 3] += b[4 * k + 3];
  }
}

/* carry_with() as a matrix: from a corner as it is now to where the object `by` of this list would
 * have put it in the previous one */
bool FrameMotion::carried(int by, float *map) const
{
  if (by < 0 || size_t(by) >= m_objects.size()) return false;
  const ObjectPlace &now = m_objects[by];
  const auto b = m_prev_objects.find(now.key);
  if (!now.placed || b == m_prev_objects.end() || !b->second.placed) return false;
  const ObjectPlace &was = b->second;
  if (now.fx == 0.f || now.fy == 0.f) return false;
  const float *m = now.axes;
  const float c00 = m[4] * m[8] - m[5] * m[7], c01 = m[5] * m[6] - m[3] * m[8], c02 = m[3] * m[7] - m[4] * m[6];
  const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
  if (!(std::fabs(det) > 1e-12f)) return false;
  const float inv[9] = {c00 / det, (m[2] * m[7] - m[1] * m[8]) / det, (m[1] * m[5] - m[2] * m[4]) / det,
                        c01 / det, (m[0] * m[8] - m[2] * m[6]) / det, (m[2] * m[3] - m[0] * m[5]) / det,
                        c02 / det, (m[1] * m[6] - m[0] * m[7]) / det, (m[0] * m[4] - m[1] * m[3]) / det};
  const float nf[3] = {now.fx, now.fy, 1.f}, wf[3] = {was.fx, was.fy, 1.f};
  const float no[3] = {now.origin.x, now.origin.y, now.origin.pz}, wo[3] = {was.origin.x, was.origin.y, was.origin.pz};
  for (int k = 0; k < 3; k++)
  {
    map[4 * k + 3] = wo[k];
    for (int i = 0; i < 3; i++)
    {
      float g = 0.f;
      for (int a = 0; a < 3; a++) g += inv[3 * i + a] * was.axes[3 * a + k];
      g = g * wf[k] / nf[i];
      map[4 * k + i] = g;
      map[4 * k + 3] -= g * no[i];
    }
  }
  return true;
}

FrameMotion::Between FrameMotion::between(u32 object, const Turns &turns) const
{
  Between r;
  if (object >= m_objects.size()) return r;
  const ObjectPlace &now = m_objects[object];
  if (!now.placed) return r;
  const auto b = m_prev_objects.find(now.key);
  const ObjectPlace *before = b != m_prev_objects.end() ? &b->second : nullptr;
  /* STEADY COCKPIT (place_steady): from the previous list's average place to this one's */
  if (now.steady)
  {
    const float *m = now.axes;
    const float det = m[0] * (m[4] * m[8] - m[5] * m[7]) + m[1] * (m[5] * m[6] - m[3] * m[8]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    if (std::fabs(det) > 1e-12f)
    {
      const ObjectPlace &was = before ? *before : now;
      poly_vertex o = was.steady_origin;       /* through this list's lens */
      o.x = was.fx != 0.f ? was.steady_origin.x / was.fx * now.fx : 0.f;
      o.y = was.fy != 0.f ? was.steady_origin.y / was.fy * now.fy : 0.f;
      place_map(was.steady_axes, o, now.fx, now.fy, r.was);
      place_map(now.steady_axes, now.steady_origin, now.fx, now.fy, r.to);
      r.kind = Between::STEADY;
      return r;
    }
  }
  /* a wheel (place): this list's shape turned back by the camera's turn, at its origin of then */
  if (object < turns.spins.size() && turns.spins[object])
  {
    if (!before || now.fx == 0.f || now.fy == 0.f) return r;
    const poly_vertex &a = before->origin, &c = now.origin;
    bool near = a.pz > 0 && c.pz > 0;
    if (near)
    {
      const float dx = a.x / a.pz - c.x / c.pz, dy = a.y / a.pz - c.y / c.pz;
      near = dx * dx + dy * dy < 80.f * 80.f && std::fabs(a.pz - c.pz) < 0.5f * std::max(a.pz, c.pz);
    }
    if (!near) return r;
    const float *camera = turns.camera;
    const float bf[3] = {before->fx, before->fy, 1.f}, o0[3] = {a.x, a.y, a.pz};
    for (int k = 0; k < 3; k++)
    {
      for (int j = 0; j < 3; j++)
        r.was[4 * k + j] = (camera[k] * now.axes[3 * j] + camera[3 + k] * now.axes[3 * j + 1] + camera[6 + k] * now.axes[3 * j + 2]) * bf[k];
      r.was[4 * k + 3] = o0[k];
    }
    r.kind = Between::BETWEEN;
    return r;
  }
  /* where it was: its own place in the previous list, or with its carrier (previous, carry_back) */
  float here[12], back[12];
  place_map(now.axes, now.origin, now.fx, now.fy, here);
  bool known = before && before->placed;
  if (known) place_map(before->axes, before->origin, before->fx, before->fy, r.was), r.was_own = true;
  else
  {
    known = carried(carrier(object), back);
    if (known) after(back, here, r.was);
  }
  if (!known || object >= turns.near.size()) return r;
  /* and not too far from there; else as its carrier moved, if that is near */
  if (!turns.near[object])
  {
    const int by = carrier(object);
    if (by < 0 || size_t(by) >= turns.near.size() || !turns.near[by] || (size_t(by) < turns.spins.size() && turns.spins[by]) || !carried(by, back)) return r;
    after(back, here, r.was);
  }
  r.kind = Between::BETWEEN;
  return r;
}

void FrameMotion::dump_objects(FILE *f) const
{
  for (size_t i = 0; i < m_objects.size(); i++)
  {
    const ObjectPlace &o = m_objects[i];
    fprintf(f, "ob %zu what %016llx key %016llx origin %.2f %.2f %.3f%s shape %llx\n", i, (unsigned long long)o.what,
            (unsigned long long)o.key, o.origin.x, o.origin.y, o.origin.pz, o.placed ? "" : " unplaced", (unsigned long long)o.shape);
  }
}
