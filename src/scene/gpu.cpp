/* SCENE: see gpu.h. The two addresses go on as Model2Video's (MAME's) rasterizer moves them
 * (model2_3d_process_polygon). */
#include "gpu.h"
#include <algorithm>
#include <cmath>
#include <cstring>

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

float insides_depth(const float matrix[4][4], const float box[6])
{
  constexpr float NEAR_IT = 0.1f;   /* world units */
  bool in_box = true;
  float farthest = matrix[3][2];
  for (int k = 0; k < 3; k++)
  {
    const float *axis = matrix[k];
    const float size2 = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
    if (!(size2 > 0.f)) return 0.f;
    const float eye = -(axis[0] * matrix[3][0] + axis[1] * matrix[3][1] + axis[2] * matrix[3][2]) / size2, margin = NEAR_IT / std::sqrt(size2);
    in_box = in_box && eye > box[k] - margin && eye < box[3 + k] + margin;
    farthest += std::max(box[k] * axis[2], box[3 + k] * axis[2]);
  }
  return in_box ? 0.f : std::max(farthest, 0.f);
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

GpuLookKey gpu_look_key(const Mesh &mesh, const Instance &in, const TextureWords &words)
{
  const uint32_t count = uint32_t(std::min<size_t>(in.links, mesh.faces.size()));
  const bool in_ram = ((in.texture_points | in.texture_headers) & 0x800000) != 0;
  const uint64_t hash = in_ram ? texture_words_hash(mesh, count, in.texture_points, in.texture_headers, words) : 0;
  return {in.model, in.texture_points, in.texture_headers, count, hash};
}

bool face_placed(const Instance &in, const float *m, const GpuFace &face, uint32_t z_clip, float P[4][3])
{
  if (((face.attr >> 8) & 3) == 0) return false;
  const int n = face.attr & 1 ? 4 : 3;
  float min_z = 1e30f, max_z = -1e30f;
  for (int j = 0; j < n; j++)
  {
    for (int k = 0; k < 3; k++) P[j][k] = face.corner[j][0] * m[k] + face.corner[j][1] * m[3 + k] + face.corner[j][2] * m[6 + k] + m[9 + k];
    min_z = std::min(min_z, P[j][2]), max_z = std::max(max_z, P[j][2]);
  }
  if (max_z < 0.f) return false;
  if (z_clip != 0xff && min_z > 0.f)
    if (const float inv = 1.f / min_z; inv >= float(z_clip) + 1.f && inv < 2147483648.f) return false;
  if (((face.attr >> 17) & 1) == 0)   /* one-sided */
  {
    float nx, ny, nz;
    if (in.mode & 2)
    {
      const float a[3] = {P[0][0] - P[1][0], P[0][1] - P[1][1], P[0][2] - P[1][2]}, b[3] = {P[2][0] - P[1][0], P[2][1] - P[1][1], P[2][2] - P[1][2]};
      nx = a[1] * b[2] - a[2] * b[1], ny = a[2] * b[0] - a[0] * b[2], nz = a[0] * b[1] - a[1] * b[0];
    }
    else
    {
      nx = face.normal[0] * m[0] + face.normal[1] * m[3] + face.normal[2] * m[6];
      ny = face.normal[0] * m[1] + face.normal[1] * m[4] + face.normal[2] * m[7];
      nz = face.normal[0] * m[2] + face.normal[1] * m[5] + face.normal[2] * m[8];
    }
    if (!(nx * P[2][0] + ny * P[2][1] + nz * P[2][2] >= 0.f)) return false;
  }
  return true;
}

float depth_after(const GpuFace *faces, uint32_t count, const float *matrix, float depth)
{
  for (uint32_t f = count; f-- > 0;)
  {
    const GpuFace &face = faces[f];
    const int from = (face.attr >> 10) & 3;
    if (from == 0) continue;   /* (as the polygon before) */
    if (from == 3) return 1e10f;
    float lo = 1e30f, hi = -1e30f;
    for (int j = 0; j < (face.attr & 1 ? 4 : 3); j++)
    {
      float z = (face.corner[j][0] * matrix[2]) + (face.corner[j][1] * matrix[5]) + (face.corner[j][2] * matrix[8]) + matrix[11];
      uint32_t bits;
      std::memcpy(&bits, &z, 4);
      bits &= ~0xffu;   /* (the rasterizer gets 24 bits of it) */
      std::memcpy(&z, &bits, 4);
      lo = std::min(lo, z), hi = std::max(hi, z);
    }
    return from == 1 ? lo : hi;
  }
  return depth;
}

uint32_t faces_seen(const Instance &in, const Window &w, const GpuFace *faces, uint32_t count, uint32_t z_clip)
{
  const int16_t *c = w.center[in.center & 3];
  float m[12];
  for (int k = 0; k < 12; k++) m[k] = in.scale != 1.f ? in.matrix[k] * in.scale : in.matrix[k];
  uint32_t seen = 0;
  for (uint32_t fi = 0; fi < count; fi++)
  {
    const GpuFace &face = faces[fi];
    float P[4][3];
    if (!face_placed(in, m, face, z_clip, P)) continue;
    float b[4] = {1e9f, 1e9f, -1e9f, -1e9f};
    bool behind = false;
    for (int j = 0; j < (face.attr & 1 ? 4 : 3) && !behind; j++)
    {
      behind = !(P[j][2] > 1e-6f);
      const float x = float(c[0]) + P[j][0] * in.focus[0] / P[j][2], y = float(c[1]) + P[j][1] * in.focus[1] / P[j][2];
      b[0] = std::min(b[0], x); b[1] = std::min(b[1], y); b[2] = std::max(b[2], x); b[3] = std::max(b[3], y);
    }
    seen += behind || (b[2] >= float(w.viewport[0]) && b[0] <= float(w.viewport[2]) && b[3] >= float(w.viewport[1]) && b[1] <= float(w.viewport[3]));
  }
  return seen;
}

}  // namespace scene
