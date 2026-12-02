/* WORLD MAP, seams: see weld.h */
#include "weld.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <unordered_map>

namespace world {

namespace {

struct Cell
{
  int32_t x, y, z;
  bool operator==(const Cell &o) const { return x == o.x && y == o.y && z == o.z; }
};
struct CellHash
{
  size_t operator()(const Cell &c) const
  {
    return size_t(uint64_t(uint32_t(c.x)) * 0x9e3779b97f4a7c15ull ^ uint64_t(uint32_t(c.y)) * 0xc2b2ae3d27d4eb4full ^ uint64_t(uint32_t(c.z)) * 0x165667b19e3779f9ull);
  }
};
struct Place
{
  uint32_t x, y, z;   /* the floats' bits: the very same place */
  bool operator==(const Place &o) const { return x == o.x && y == o.y && z == o.z; }
};
struct PlaceHash
{
  size_t operator()(const Place &p) const { return CellHash()(Cell{int32_t(p.x), int32_t(p.y), int32_t(p.z)}); }
};

}  // namespace

size_t weld(std::vector<Vec3> &points, float gap, const std::vector<uint32_t> *shape, const std::function<bool(uint32_t, uint32_t)> &apart)
{
  if (!(gap > 0.f) || points.size() < 2) return 0;
  if (shape && shape->size() != points.size()) shape = nullptr;
  /* the places: each one once, whatever the number of points there */
  std::vector<Vec3> place;
  std::vector<uint32_t> of(points.size());
  {
    std::unordered_map<Place, uint32_t, PlaceHash> known;
    for (size_t i = 0; i < points.size(); i++)
    {
      const Vec3 p{points[i].x + 0.f, points[i].y + 0.f, points[i].z + 0.f};   /* (-0 is 0) */
      Place bits;
      std::memcpy(&bits, &p, sizeof bits);
      const auto found = known.try_emplace(bits, uint32_t(place.size()));
      if (found.second) place.push_back(p);
      of[i] = found.first->second;
    }
  }
  /* the shapes with a corner at each place, and whether two places may be joined: some shape of
   * the one and some other shape of the other are not to be kept apart */
  std::vector<std::vector<uint32_t>> owners(shape ? place.size() : 0);
  if (shape)
    for (size_t i = 0; i < points.size(); i++)
      if (std::vector<uint32_t> &o = owners[of[i]]; std::find(o.begin(), o.end(), (*shape)[i]) == o.end()) o.push_back((*shape)[i]);
  const auto may_join = [&](uint32_t i, uint32_t o) {
    if (!shape) return true;
    for (uint32_t a : owners[i])
      for (uint32_t b : owners[o])
        if (a != b && !(apart && apart(a, b))) return true;
    return false;
  };
  /* the groups of places nearer than the gap (a union: each place's root), found by cells of
   * the gap's size, a place against those of its own cell and the 26 around it */
  std::vector<uint32_t> root(place.size());
  std::iota(root.begin(), root.end(), 0u);
  const auto find = [&](uint32_t i) {
    while (root[i] != i) i = root[i] = root[root[i]];
    return i;
  };
  const auto cell_of = [&](const Vec3 &p) { return Cell{int32_t(std::floor(p.x / gap)), int32_t(std::floor(p.y / gap)), int32_t(std::floor(p.z / gap))}; };
  std::unordered_map<Cell, std::vector<uint32_t>, CellHash> cells;
  for (uint32_t i = 0; i < place.size(); i++)
  {
    const Vec3 &p = place[i];
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || std::fabs(p.x) > 1e8f * gap || std::fabs(p.y) > 1e8f * gap || std::fabs(p.z) > 1e8f * gap) continue;
    const Cell c = cell_of(p);
    for (int dz = -1; dz <= 1; dz++)
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
        {
          const auto beside = cells.find(Cell{c.x + dx, c.y + dy, c.z + dz});
          if (beside == cells.end()) continue;
          for (uint32_t o : beside->second)
          {
            const double x = double(p.x) - place[o].x, y = double(p.y) - place[o].y, z = double(p.z) - place[o].z;
            if (x * x + y * y + z * z < double(gap) * gap && may_join(i, o)) root[find(i)] = find(o);
          }
        }
    cells[c].push_back(i);
  }
  /* each group's middle, if it is one point's worth */
  struct Group { double sum[3] = {0, 0, 0}; float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}; uint32_t n = 0; };
  std::unordered_map<uint32_t, Group> groups;
  for (uint32_t i = 0; i < place.size(); i++)
  {
    Group &g = groups[find(i)];
    const float c[3] = {place[i].x, place[i].y, place[i].z};
    for (int k = 0; k < 3; k++) g.sum[k] += c[k], g.lo[k] = std::min(g.lo[k], c[k]), g.hi[k] = std::max(g.hi[k], c[k]);
    g.n++;
  }
  if (shape)   /* two places of one shape in a group: not one point */
  {
    struct Corner { uint32_t group, shape, place; };
    std::vector<Corner> corners;
    for (size_t i = 0; i < points.size(); i++)
      if (const uint32_t r = find(of[i]); groups[r].n >= 2) corners.push_back({r, (*shape)[i], of[i]});
    std::sort(corners.begin(), corners.end(), [](const Corner &a, const Corner &b) { return a.group != b.group ? a.group < b.group : a.shape != b.shape ? a.shape < b.shape : a.place < b.place; });
    for (size_t i = 1; i < corners.size(); i++)
      if (corners[i].group == corners[i - 1].group && corners[i].shape == corners[i - 1].shape && corners[i].place != corners[i - 1].place) groups[corners[i].group].n = 0;
  }
  size_t moved = 0;
  for (size_t i = 0; i < points.size(); i++)
  {
    const Group &g = groups[find(of[i])];
    if (g.n < 2 || g.hi[0] - g.lo[0] >= gap || g.hi[1] - g.lo[1] >= gap || g.hi[2] - g.lo[2] >= gap) continue;
    points[i] = Vec3{float(g.sum[0] / g.n), float(g.sum[1] / g.n), float(g.sum[2] / g.n)};
    moved++;
  }
  return moved;
}

}  // namespace world
