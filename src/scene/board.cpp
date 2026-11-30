/* SCENE: see board.h. The sums are written as Model2Video's (MAME's) geometrizer has them, term
 * by term: the same floats in, the same bits out. */
#include "board.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace scene {

static inline uint32_t bits(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }

void board_words(const Mesh &mesh, const Instance &in, const Setup &setup, BoardWords &out)
{
  out.words.clear(), out.lights.clear();
  if (mesh.points.size() < 2) return;

  float m[12], lod = in.lod, normal_scale = 1.f;
  std::copy(in.matrix, in.matrix + 12, m);
  if (in.scale != 1.f)   /* smaller and as much nearer: on the screen where it was; the normals and the texture detail as they were */
  {
    for (float &v : m) v *= in.scale;
    lod /= in.scale;
    normal_scale = 1.f / in.scale;
  }

  out.placed.resize(mesh.points.size());
  for (size_t i = 0; i < mesh.points.size(); i++)
  {
    const float x = mesh.points[i][0], y = mesh.points[i][1], z = mesh.points[i][2];
    out.placed[i][0] = (x * m[0]) + (y * m[3]) + (z * m[6]) + (m[9]);
    out.placed[i][1] = (x * m[1]) + (y * m[4]) + (z * m[7]) + (m[10]);
    out.placed[i][2] = (x * m[2]) + (y * m[5]) + (z * m[8]) + (m[11]);
  }
  const auto push = [&](uint32_t w) { out.words.push_back(w); };
  const auto push_point = [&](uint32_t i) {   /* through the lens */
    const std::array<float, 3> &p = out.placed[i];
    push(bits(p[0] * in.focus[0]) >> 8), push(bits(p[1] * in.focus[1]) >> 8), push(bits(p[2]) >> 8);
  };

  push(in.command), push(in.texture_points), push(in.texture_headers);
  push_point(0), push_point(1);
  const uint32_t count = uint32_t(std::min<size_t>(in.links, mesh.faces.size()));
  for (uint32_t f = 0; f < count; f++)
  {
    const Face &face = mesh.faces[f];
    push(face.attr & 0x0003ffff);

    float n[3];
    if (in.mode & 2)   /* the face's own, from its first three corners as placed */
    {
      const std::array<float, 3> &v0 = out.placed[face.v[1]], &v1 = out.placed[face.v[0]], &v2 = out.placed[face.v[2]];
      const float ax = v1[0] - v0[0], ay = v1[1] - v0[1], az = v1[2] - v0[2];
      const float bx = v2[0] - v0[0], by = v2[1] - v0[1], bz = v2[2] - v0[2];
      n[0] = (ay * bz) - (az * by);
      n[1] = (az * bx) - (ax * bz);
      n[2] = (ax * by) - (ay * bx);
      const float length = std::sqrt((n[0] * n[0]) + (n[1] * n[1]) + (n[2] * n[2]));
      if (length)
      {
        const float oon = 1.0f / length;
        n[0] *= oon, n[1] *= oon, n[2] *= oon;
      }
    }
    else   /* the model's, turned with it */
    {
      const float x = face.normal[0], y = face.normal[1], z = face.normal[2];
      n[0] = (x * m[0]) + (y * m[3]) + (z * m[6]);
      n[1] = (x * m[1]) + (y * m[4]) + (z * m[7]);
      n[2] = (x * m[2]) + (y * m[5]) + (z * m[8]);
      if (normal_scale != 1.f) n[0] *= normal_scale, n[1] *= normal_scale, n[2] *= normal_scale;
    }

    const std::array<float, 3> &p = out.placed[face.v[2]];
    const float dotl = (n[0] * in.light[0]) + (n[1] * in.light[1]) + (n[2] * in.light[2]);
    const float dotp = (n[0] * p[0]) + (n[1] * p[1]) + (n[2] * p[2]);
    const int32_t behind = dotp >= 0 ? 0 : 0x100;
    const Shade &shade = setup.shade[face.shade()];

    float luminance = (dotl * dotp) < 0 ? 0.f : std::fabs(dotl);
    if (in.mode & 1)
    {
      float specular = ((2 * dotl) * n[2]) - in.light[2];
      if (specular < 0) specular = 0;
      if (shade.specular_control == 0) specular = 0;
      if ((shade.specular_control >> 1) != 0) specular *= specular;
      if ((shade.specular_control >> 2) != 0) specular *= specular;
      if (((shade.specular_control + 1) >> 3) != 0) specular *= specular;
      specular *= shade.specular_scale;
      luminance = (luminance * shade.diffuse) + shade.ambient + specular;
    }
    else
      luminance = (luminance * shade.diffuse) + shade.ambient;
    luminance = std::clamp(luminance, 0.0f, 255.0f);
    const int32_t luma = int32_t(luminance) + behind;
    const float distance = setup.lod[face.lod()] * std::fabs(dotp) * lod;

    out.lights.push_back(uint32_t(out.words.size()));
    push(uint32_t(luma << 15));
    push(bits(distance) >> 8);
    push_point(face.v[2]);
    if (face.attr & 1) push_point(face.v[3]);
  }
  if (in.links > count && mesh.ended) push(mesh.end_attr & 0x0003ffff);
  push(0);
}

}  // namespace scene
