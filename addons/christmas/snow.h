#pragma once
#include "hat.h"

namespace christmas {

// Persistent world positions. The car actually drives past these particles.
// Respawn outside the near plane with a new motion key and fade at the edges.
struct Snow
{
  struct Flake { Point pos{}; uint32_t born = 0; };
  std::array<Flake, 148> flakes{};
  uint32_t last = 0, rng = 12345;
  float roll()
  {
    rng = rng*1664525u + 1013904223u;
    return float(rng>>8)/16777216.f;
  }

  static bool outdoors(Point world, uint32_t stretch, uint32_t route)
  {
    // Street side of the jeweller's glass. Filtering in world space leaves
    // the snowfall visible through the doorway as the camera turns around.
    if (stretch <= 2 && world[0] > 61 && world[0] < 104 && world[2] > -265.6f) return false;
    if (!route && (stretch == 28 || stretch == 29) && world[0] > 2 && world[0] < 233) return false;
    return true;
  }

  template<class Parts, class Looks, class Motion>
  void draw(const uint8_t *w, uint32_t tick, int side, scene::DrawList &list, Parts &parts,
            std::vector<scene::GpuFace> &faces, Looks &looks, Motion motion)
  {
    const Camera cam(w);
    if (!(cam.focus>10 && cam.focus<20000) || parts.size()!=list.instances.size()) return;
    const auto src = std::find_if(list.instances.begin(), list.instances.end(), [&](const auto &in){
      return !in.tag && in.in_rom() && in.window < list.windows.size() &&
             in.focus[0] > 0 && std::abs(in.focus[0]-cam.focus)<0.02f*cam.focus;
    });
    if (src == list.instances.end()) return;
    scene::Instance in = *src;
    in.first_polygon = in.polygons = 0;
    in.scale = 1.f;
    size_t at = list.instances.size();
    while (at && list.instances[at-1].window!=in.window) --at;

    const auto [where,fresh] = looks.try_emplace(scene::GpuLookKey{0,0,0,0,3});
    auto &look = where->second;
    constexpr float box[] = {-0.012f,-0.012f,0.f,0.012f,0.012f,0.f};
    if (fresh)
    {
      look.first_face = uint32_t(faces.size());
      look.faces = 1;
      auto &f = faces.emplace_back();
      Confetti::paper(f,white);
      for (int j=0;j<4;++j)
      {
        f.corner[j][0] = j%2 ? 0.f : (j==0 ? -0.012f : 0.012f);
        f.corner[j][1] = j%2 ? (j==1 ? -0.012f : 0.012f) : 0.f;
      }
    }
    in.setup = uint32_t(list.setups.size());
    list.setups.emplace_back().shade[material] = {0.f,118.f,0,0.f};
    const uint32_t stretch = read(w,0xa06c), route = read(w,0x60ec);
    const float limit = 255.f+side;
    size_t count = 0;
    std::array<scene::Instance,148> batch;
    std::array<typename Parts::value_type,148> ranges{};
    const bool cut = last+1 != tick;
    last = tick;
    for (size_t i=0; i<flakes.size(); ++i)
    {
      auto &f = flakes[i];
      f.pos[0] += 0.004f+0.006f*std::sin(0.026f*tick+float(i));
      f.pos[1] -= 0.012f+0.0018f*float(i%9);
      auto p = cam.view(f.pos);
      auto outside = [&]{return p[2] < 1.6f || p[2] > 25.f || std::abs(p[0])*cam.focus>limit*p[2] ||
                               std::abs(p[1])*cam.focus>200.f*p[2];};
      if (cut || !f.born || outside())
      {
        const float z = 2.6f+19.f*roll();
        const float py = cut || !f.born || p[2]<1.6f || p[1]>0 ? (roll()-0.5f)*392 : 196;
        p = {(2*roll()-1)*limit*z/cam.focus,py*z/cam.focus,z};
        f.pos = cam.unturn(p);
        for (int k=0;k<3;++k) f.pos[k] += cam.eye[k];
        f.born = tick;
      }
      if (!outdoors(f.pos,stretch,route)) continue;
      const float fade = std::min({1.f,(p[2]-1.6f)*0.7f,(25.f-p[2])*0.25f,
                                   cut ? 1.f : (tick-f.born+1)*0.16f});
      float size = std::clamp(0.013f*cam.focus/p[2],0.55f,1.65f)*fade;
      if (size < 0.24f) continue;
      const float scale = size*p[2]/(0.012f*cam.focus);
      std::fill_n(in.matrix,9,0.f);
      in.matrix[0]=in.matrix[4]=in.matrix[8]=scale;
      std::copy_n(p.data(),3,in.matrix+9);
      auto &part=ranges[count];
      part.first_face=look.first_face;
      part.faces=1;
      std::copy_n(box,6,part.box);
      part.object=motion(0x534e000000000000ull|(uint64_t(f.born)<<8)|i,in,box,1);
      batch[count++]=in;
    }
    list.instances.insert(list.instances.begin()+at,batch.begin(),batch.begin()+count);
    parts.insert(parts.begin()+at,ranges.begin(),ranges.begin()+count);
  }
};
} // namespace christmas
