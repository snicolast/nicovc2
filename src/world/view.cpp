/* WORLD MAP: see view.h */
#include "view.h"
#include <algorithm>

namespace world {

bool Camera::sees(const Box &box) const
{
  if (box.empty()) return false;
  Vec3 c[8];
  for (int i = 0; i < 8; i++) c[i] = to_camera.apply(box.corner(i));
  /* past one plane with all eight corners: near, far, left, right, below, above */
  const auto all = [&](auto past) {
    for (const Vec3 &p : c)
      if (!past(p)) return false;
    return true;
  };
  if (all([&](const Vec3 &p) { return p.z < near_z; })) return false;
  if (all([&](const Vec3 &p) { return p.z > far_z; })) return false;
  if (all([&](const Vec3 &p) { return p.x < -p.z * tan_x; })) return false;
  if (all([&](const Vec3 &p) { return p.x > p.z * tan_x; })) return false;
  if (all([&](const Vec3 &p) { return p.y < -p.z * tan_y; })) return false;
  if (all([&](const Vec3 &p) { return p.y > p.z * tan_y; })) return false;
  return true;
}

std::vector<int> select(const World &w, int key, const Camera *camera, const SelectOptions &options)
{
  std::vector<int> out;
  std::vector<uint8_t> blocked(w.instances.size(), 0);
  std::vector<std::pair<int, int>> others;   /* (keys away, instance) */
  for (size_t i = 0; i < w.instances.size(); i++)
  {
    const Instance &in = w.instances[i];
    if (in.at(key))
    {
      if (options.alternatives)
        for (int a : in.alternatives) blocked[size_t(a)] = 1;   /* the game shows that place as it is now */
      if (options.with_own) out.push_back(int(i));
      continue;
    }
    const int away = in.distance(key);
    if (options.reach >= 0 && away > options.reach) continue;
    if (camera && !camera->sees(in.box)) continue;
    others.push_back({away, int(i)});
  }
  std::sort(others.begin(), others.end());
  for (const auto &o : others)
  {
    if (blocked[size_t(o.second)]) continue;
    out.push_back(o.second);
    if (options.alternatives)
      for (int a : w.instances[size_t(o.second)].alternatives) blocked[size_t(a)] = 1;
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace world
