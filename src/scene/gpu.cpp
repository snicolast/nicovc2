/* SCENE: see gpu.h. The two addresses go on as Model2Video's (MAME's) rasterizer moves them
 * (model2_3d_process_polygon). */
#include "gpu.h"
#include <algorithm>

namespace scene {

namespace {

/* each face's 8 words of texture corners (v, u a corner; a triangle: 6) and 4 of header */
template <class Visit> void walk(const Mesh &mesh, uint32_t links, uint32_t tpa, uint32_t tha, const TextureWords &words, Visit &&visit)
{
  const size_t count = std::min<size_t>(links, mesh.faces.size());
  for (size_t f = 0; f < count; f++)
  {
    const Face &face = mesh.faces[f];
    uint16_t corner[8] = {}, header[4];
    const int corners = face.corners();
    for (int i = 0; i < corners * 2; i++) corner[i] = words.at(tpa + uint32_t(i));
    for (int i = 0; i < 4; i++) header[i] = words.at(tha + uint32_t(i));
    tpa += uint32_t(corners * 2);
    tha += uint32_t(face.header_step() * 4);
    visit(f, face, corner, header);
  }
}

}  // namespace

void gpu_faces(const Mesh &mesh, uint32_t links, uint32_t texture_points, uint32_t texture_headers, const TextureWords &words, std::vector<GpuFace> &out)
{
  int32_t own_depth = -1;
  walk(mesh, links, texture_points, texture_headers, words, [&](size_t f, const Face &face, const uint16_t *corner, const uint16_t *header) {
    GpuFace &g = out.emplace_back();
    const int corners = face.corners();
    for (int i = 0; i < 4; i++)
    {
      const std::array<float, 3> &p = mesh.points[face.v[i]];
      g.corner[i][0] = p[0], g.corner[i][1] = p[1], g.corner[i][2] = p[2], g.corner[i][3] = 1.f;
      const int from = std::min(i, corners - 1);
      g.uv[i][0] = corner[from * 2 + 1], g.uv[i][1] = corner[from * 2];
    }
    g.normal[0] = face.normal[0], g.normal[1] = face.normal[1], g.normal[2] = face.normal[2], g.normal[3] = 0.f;
    for (int i = 0; i < 4; i++) g.header[i] = header[i];
    g.attr = int32_t(face.attr);
    if (face.depth_from() != 0) own_depth = int32_t(f);
    g.depth_from = own_depth;
    g.tag = 0;
    g.flags = 0;
    if ((header[0] >> 14) & 1)
    {
      bool even_u = true, even_v = true;
      for (int i = 1; i < corners; i++) even_u = even_u && g.uv[i][0] == g.uv[0][0], even_v = even_v && g.uv[i][1] == g.uv[0][1];
      g.flags = (even_u ? GpuFace::U_EVEN : 0) | (even_v ? GpuFace::V_EVEN : 0);
    }
  });
}

uint64_t texture_words_hash(const Mesh &mesh, uint32_t links, uint32_t texture_points, uint32_t texture_headers, const TextureWords &words)
{
  uint64_t h = 0xcbf29ce484222325ull;
  const auto add = [&h](uint16_t w) { h = (h ^ w) * 0x100000001b3ull; };
  walk(mesh, links, texture_points, texture_headers, words, [&](size_t, const Face &, const uint16_t *corner, const uint16_t *header) {
    for (int i = 0; i < 8; i++) add(corner[i]);
    for (int i = 0; i < 4; i++) add(header[i]);
  });
  return h;
}

}  // namespace scene
