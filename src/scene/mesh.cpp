/* SCENE: see mesh.h */
#include "mesh.h"
#include <algorithm>
#include <cstring>

namespace scene {

Mesh model2_mesh(const uint32_t *words, size_t count, size_t at, uint32_t max_links)
{
  Mesh mesh;
  size_t i = at;
  const auto point = [&]() {
    std::array<float, 3> p;
    std::memcpy(p.data(), words + i, sizeof p);
    i += 3;
    for (int k = 0; k < 3; k++)
      if (p[k] == p[k]) mesh.lo[k] = std::min(mesh.lo[k], p[k]), mesh.hi[k] = std::max(mesh.hi[k], p[k]);
    mesh.points.push_back(p);
    return uint32_t(mesh.points.size() - 1);
  };
  if (at > count || count - at < 6) return mesh;
  uint32_t p0 = point(), p1 = point();   /* the board's P0(n-1) and P1(n-1) */
  for (uint32_t n = 0; n < max_links; n++)
  {
    if (count - i < 1) break;
    const uint32_t attr = words[i];
    if ((attr & 3) == 0)
    {
      mesh.end_attr = attr, mesh.ended = true;
      i += std::min<size_t>(4, count - i);   /* (its normal's words are there too) */
      break;
    }
    if (count - i < 10) break;
    Face face;
    face.attr = attr;
    std::memcpy(face.normal, words + i + 1, sizeof face.normal);
    i += 4;
    face.v[0] = p1, face.v[1] = p0;
    face.v[2] = point();
    if (attr & 1) face.v[3] = point();
    else face.v[3] = face.v[2], i += 3;   /* (a triangle: three words nothing reads) */
    switch (face.link())
    {
    case 0: case 2: p0 = face.v[2], p1 = face.v[3]; break;
    case 1: p1 = face.v[2]; break;
    case 3: p0 = face.v[3]; break;
    }
    mesh.faces.push_back(face);
  }
  mesh.words = uint32_t(i - at);
  return mesh;
}

const Mesh &MeshCache::get(uint32_t at)
{
  const auto it = meshes_.find(at);
  if (it != meshes_.end()) return it->second;
  Mesh &mesh = meshes_.emplace(at, model2_mesh(words_, count_, at)).first->second;
  faces_ += mesh.faces.size(), points_ += mesh.points.size();
  return mesh;
}

}  // namespace scene
