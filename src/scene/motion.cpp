/* MOTION between two frames, by objects (motion.h) */
#include "motion.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace scene {

static void place_map(const float *axes, const Motion::Point &origin, float fx, float fy, float *map);
static void after(const float *b, const float *a, float *out);

void Motion::whole(uint32_t object, uint32_t faces, const float *box)
{
  if (object >= m_objects.size()) return;
  m_objects[object].faces = m_objects[object].weight = faces;
  std::copy(box, box + 6, m_objects[object].box);
}

/* an object drawn again in this list (several enemies of one model) is told apart by how many
 * times it was drawn before; which copy of the previous list it follows is decided once the
 * list is complete (finish) */
void Motion::begin_object(uint64_t what, uint64_t shape, bool placed, const float *matrix, float fx, float fy)
{
  const uint32_t copy = m_copies[what]++;
  ObjectPlace o{what, shape, what * 0x9e3779b97f4a7c15ull + copy, {}, {}, fx, fy, placed};
  const float *m = matrix;
  std::copy(m, m + 9, o.axes);
  o.origin.x = m[9] * fx; o.origin.y = m[10] * fy; o.origin.z = m[11];
  std::copy(o.axes, o.axes + 9, o.steady_axes);
  o.steady_origin = o.origin;
  m_objects.push_back(o);
}

/* How far apart two places of a copy are: in front of the camera, the difference in direction
 * (the origin on the screen, without the focus: a turn of the camera moves every object the
 * same) and in depth as a part of it (a row of trees going away from the camera is one point on
 * the screen); else in the camera's space, after all of those in front */
static float apart(const Motion::Point &a, float afx, float afy, const Motion::Point &b, float bfx, float bfy)
{
  if (afx == 0.f || afy == 0.f || bfx == 0.f || bfy == 0.f) return 1e30f;
  const float ax = a.x / afx, ay = a.y / afy, bx = b.x / bfx, by = b.y / bfy;
  if (a.z > 0 && b.z > 0)
  {
    const float dx = ax / a.z - bx / b.z, dy = ay / a.z - by / b.z, dz = (a.z - b.z) / std::max(a.z, b.z);
    return dx * dx + dy * dy + dz * dz;
  }
  const float ex = ax - bx, ey = ay - by, ez = a.z - b.z, s = std::fabs(a.z) + std::fabs(b.z) + 1.f;
  return 16.f + (ex * ex + ey * ey + ez * ez) / (s * s);
}

void Motion::finish(const uint32_t *weights)
{
  /* the copies of each object in this list, then the pairs with the previous list's copies,
   * nearest first: drawn in another order, or with a new one coming in at the edge (a building's
   * shutters), a copy no longer takes the place of another */
  std::unordered_map<uint64_t, std::vector<uint32_t>> now;
  for (uint32_t i = 0; i < m_objects.size(); i++) now[m_objects[i].what].push_back(i);
  std::vector<uint64_t> key(m_objects.size(), 0);
  std::vector<char> keyed(m_objects.size(), 0);
  struct Pair { float d; uint32_t now, was; };
  std::vector<Pair> pairs;
  for (auto &[what, copies] : now)
  {
    const auto was = m_prev_copies.find(what);
    if (was == m_prev_copies.end()) continue;
    const std::vector<const ObjectPlace *> &before = was->second;
    bool placed = true;
    for (uint32_t c : copies) placed = placed && m_objects[c].placed;
    for (const ObjectPlace *b : before) placed = placed && b->placed;
    if (!placed || (copies.size() == 1 && before.size() == 1))
    {
      /* points given as they are (no place to compare), or one copy each: in the same turn */
      for (uint32_t c : copies)
        for (const ObjectPlace *b : before)
          if (b->key == m_objects[c].key) { key[c] = b->key; keyed[c] = 1; }
      if (copies.size() == 1 && before.size() == 1) { key[copies[0]] = before[0]->key; keyed[copies[0]] = 1; }
      continue;
    }
    pairs.clear();
    for (uint32_t c : copies)
      for (uint32_t k = 0; k < before.size(); k++)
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
  for (uint32_t c = 0; c < m_objects.size(); c++)
  {
    const ObjectPlace &o = m_objects[c];
    if (keyed[c] || !o.shape || !o.placed) continue;
    const auto was = shapes.find(o.shape);
    if (was == shapes.end()) continue;
    for (const ObjectPlace *b : was->second)
    {
      const float d = apart(o.origin, o.fx, o.fy, b->origin, b->fx, b->fy);
      if (d < 0.25f * 0.25f) { pairs.push_back({d, c, uint32_t(free_before.size())}); free_before.push_back(b); }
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
  /* STEADY COCKPIT: the objects of the car the players ride in, near the camera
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
    const float x = o.origin.x / o.fx, y = o.origin.y / o.fy, z = o.origin.z;
    const float dx = x - b.origin.x / b.fx, dy = y - b.origin.y / b.fy, dz = z - b.origin.z;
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
    o.steady_origin.z = 0.5f * (o.origin.z + b.origin.z);
  }
  /* each object's carrier: the nearest other object followed from the previous list, within 3
   * units of it. An object with nothing of its own to follow, or too far from what it follows
   * (turns), moves between two lists as its carrier does: the smoke over a burning car is
   * another object in each list (its pictures one after another are as many objects, the same
   * picture over another car the list before), and drawn where it is now it ran half a list
   * ahead of the car it rises from */
  m_carrier.assign(m_objects.size(), -1);
  /* (a bigger object than the one carried: two pictures of smoke over one car share a place) */
  std::vector<uint32_t> polys(m_objects.size(), 0);
  if (by_objects)
    for (size_t i = 0; i < m_objects.size(); i++) polys[i] = m_objects[i].weight;
  else if (weights)
    std::copy(weights, weights + m_objects.size(), polys.begin());
  for (size_t i = 0; i < m_objects.size(); i++)
  {
    const ObjectPlace &o = m_objects[i];
    if (!o.placed || o.fx == 0.f || o.fy == 0.f) continue;
    float best = 3.f * 3.f;
    for (size_t c = 0; c < m_objects.size(); c++)
    {
      const ObjectPlace &b = m_objects[c];
      if (c == i || !keyed[c] || !b.placed || b.fx == 0.f || b.fy == 0.f || polys[c] < 3 || polys[c] <= polys[i]) continue;
      const float dx = o.origin.x / o.fx - b.origin.x / b.fx, dy = o.origin.y / o.fy - b.origin.y / b.fy, dz = o.origin.z - b.origin.z;
      const float d = dx * dx + dy * dy + dz * dz;
      if (d < best) best = d, m_carrier[i] = int(c);
    }
  }
}

/* the list about to be replaced: its objects' places, for the next one */
void Motion::next()
{
  m_prev_objects.clear();
  m_prev_copies.clear();
  for (const ObjectPlace &o : m_objects) m_prev_objects[o.key] = o;
  for (auto &[key, o] : m_prev_objects) m_prev_copies[o.what].push_back(&o);
  m_objects.clear();
  m_copies.clear();
}

/* how each object turned since the previous list (in the camera's space), the camera's own turn
 * (the one most of the polygons share: the scenery), and the objects that turned on their own by
 * more than 10 degrees: wheels, the lock-on sight's spikes */
Motion::Turns Motion::turns(const uint32_t *weights) const
{
  Turns r;
  float *camera = r.camera;
  const size_t objects = m_objects.size();
  std::vector<std::array<float, 9>> turn(objects);
  std::vector<char> known(objects, 0);
  /* each object's weight: how many polygons the caller counted for it in this list (the scenery,
   * most of them; by their area instead, a few big pieces far away, a backdrop turning on its
   * own, could outweigh the rest and stand for the camera); by_objects: its faces (whole, weigh) */
  std::vector<double> polys(objects, 0.0);
  for (size_t o = 0; o < objects; o++) polys[o] = by_objects ? double(m_objects[o].weight) : weights ? double(weights[o]) : 0.0;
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
   * object used again for another), decided for the whole object: a door frame partly blended,
   * partly where it is now, was seen split. By the 8 corners of its box, where the object puts
   * them now and where it, or else its carrier, put them in the previous list: between()'s `was`.
   * Most of them are out of the window, where a turn of the camera moves a point many more pixels
   * than in its middle, or behind the camera: each is told by the angle it moved as the camera
   * sees it, what 80 pixels are in the middle of the window, and its distance by half at most. Or
   * the box's middle alone is near: the corners of something long turning on itself, a
   * helicopter's blades, go further than most of its polygons' do.
   * (not by_objects: left to the caller, who has the polygons' corners: all 0 here) */
  std::vector<uint32_t> seen(objects, 0), seen_near(objects, 0);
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
    else if (const int by = carrier(uint32_t(o)); carried(by, back))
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
  r.near.assign(objects, 0);
  for (size_t o = 0; o < objects; o++)
    r.near[o] = seen[o] && 2 * seen_near[o] >= seen[o];
  r.spins.assign(objects, 0);
  for (size_t o = 0; o < objects; o++)
    r.spins[o] = known[o] && agree(turn[o], camera) < 1.f + 2.f * 0.9848f;   /* 10 degrees */
  return r;
}

bool Motion::scenery_axes(const uint32_t *weights, float up[3], float x[3], const float *near_up_hint) const
{
  const size_t objects = m_objects.size();
  std::vector<uint32_t> polys(objects, 0);
  for (size_t o = 0; o < objects; o++) polys[o] = by_objects ? m_objects[o].weight : weights ? weights[o] : 0;
  struct Axes { float y[3], x[3]; uint32_t polys; };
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

/* ---- an object's motion as matrices (Between) ---- */

/* where an object puts a point of its model: 3 rows of 4, x and y through its lens */
static void place_map(const float *axes, const Motion::Point &origin, float fx, float fy, float *map)
{
  const float f[3] = {fx, fy, 1.f}, o[3] = {origin.x, origin.y, origin.z};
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

/* from a corner as it is now to where the object `by` of this list would
 * have put it in the previous one */
bool Motion::carried(int by, float *map) const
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
  const float no[3] = {now.origin.x, now.origin.y, now.origin.z}, wo[3] = {was.origin.x, was.origin.y, was.origin.z};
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

Motion::Between Motion::between(uint32_t object, const Turns &turns) const
{
  Between r;
  if (object >= m_objects.size()) return r;
  const ObjectPlace &now = m_objects[object];
  if (!now.placed) return r;
  const auto b = m_prev_objects.find(now.key);
  const ObjectPlace *before = b != m_prev_objects.end() ? &b->second : nullptr;
  /* STEADY COCKPIT: from the previous list's average place to this one's */
  if (now.steady)
  {
    const float *m = now.axes;
    const float det = m[0] * (m[4] * m[8] - m[5] * m[7]) + m[1] * (m[5] * m[6] - m[3] * m[8]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    if (std::fabs(det) > 1e-12f)
    {
      const ObjectPlace &was = before ? *before : now;
      Point o = was.steady_origin;       /* through this list's lens */
      o.x = was.fx != 0.f ? was.steady_origin.x / was.fx * now.fx : 0.f;
      o.y = was.fy != 0.f ? was.steady_origin.y / was.fy * now.fy : 0.f;
      place_map(was.steady_axes, o, now.fx, now.fy, r.was);
      place_map(now.steady_axes, now.steady_origin, now.fx, now.fy, r.to);
      r.kind = Between::STEADY;
      return r;
    }
  }
  /* a wheel: this list's shape turned back by the camera's turn, at its origin of then */
  if (object < turns.spins.size() && turns.spins[object])
  {
    if (!before || now.fx == 0.f || now.fy == 0.f) return r;
    const Point &a = before->origin, &c = now.origin;
    bool near = a.z > 0 && c.z > 0;
    if (near)
    {
      const float dx = a.x / a.z - c.x / c.z, dy = a.y / a.z - c.y / c.z;
      near = dx * dx + dy * dy < 80.f * 80.f && std::fabs(a.z - c.z) < 0.5f * std::max(a.z, c.z);
    }
    if (!near) return r;
    const float *camera = turns.camera;
    const float bf[3] = {before->fx, before->fy, 1.f}, o0[3] = {a.x, a.y, a.z};
    for (int k = 0; k < 3; k++)
    {
      for (int j = 0; j < 3; j++)
        r.was[4 * k + j] = (camera[k] * now.axes[3 * j] + camera[3 + k] * now.axes[3 * j + 1] + camera[6 + k] * now.axes[3 * j + 2]) * bf[k];
      r.was[4 * k + 3] = o0[k];
    }
    r.kind = Between::BETWEEN;
    return r;
  }
  /* where it was: its own place in the previous list, or with its carrier */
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

void Motion::dump_objects(FILE *f) const
{
  for (size_t i = 0; i < m_objects.size(); i++)
  {
    const ObjectPlace &o = m_objects[i];
    fprintf(f, "ob %zu what %016llx key %016llx origin %.2f %.2f %.3f%s shape %llx\n", i, (unsigned long long)o.what,
            (unsigned long long)o.key, o.origin.x, o.origin.y, o.origin.z, o.placed ? "" : " unplaced", (unsigned long long)o.shape);
  }
}

}  // namespace scene
