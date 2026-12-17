#pragma once
#include "rush.h"

namespace christmas {

// Snow on the parked sedan. Its nearest bumper is at camera Z 26.69.
// Place the snow just above the body so runners in front also cover it.
struct StreetDecor
{
  static constexpr float depth=26.6f;
  static scene::GpuLookKey key() { return {0,0,0,0,401}; }
  using XY=std::array<float,2>;
  template<class Looks>
  static void prepare(std::vector<scene::GpuFace> &faces,Looks &looks)
  {
    auto [it,fresh]=looks.try_emplace(key());
    if(!fresh) return;
    auto &mesh=it->second;
    mesh.first_face=uint32_t(faces.size());
    const auto panel=[&](int colour,XY a,XY b,XY c,XY d) {
      auto &f=faces.emplace_back();
      Confetti::paper(f,colour);
      f.attr=(material<<18)|(1<<17)|(1<<10)|(1<<8)|int(c!=d);
      f.depth_from=int32_t(mesh.faces++);
      const float z=-0.001f*mesh.faces;
      int j=0;
      for(auto p:{a,b,c,d})
      {
        const Point pos={(p[0]-248)*(depth+z)/Rush::Actor::lens,
                         (192-p[1])*(depth+z)/Rush::Actor::lens,z};
        for(int k=0;k<3;++k)
        {
          f.corner[j][k]=pos[k];
          mesh.box[k]=std::min(mesh.box[k],pos[k]);
          mesh.box[k+3]=std::max(mesh.box[k+3],pos[k]);
        }
        ++j;
      }
    };
    auto tri=[&](int colour,XY a,XY b,XY c){panel(colour,a,b,c,c);};
    // Snow follows the far edge, sunlit upper face and shaded lip of
    // the roof, hood and boot. Leave the glass and lights exposed.
    panel(385,{428,211},{498,211},{501,214},{424,214});
    panel(50,{428,209},{497,209},{500,212},{425,212});
    panel(white,{433,208},{489,207.5f},{499,211},{425,211});
    tri(white,{449,209},{461,206.5f},{487,209});
    tri(50,{426,212},{436,212},{420,217});
    tri(385,{485,213},{490,213},{489,216});
    panel(385,{367,230},{420,225},{420,228},{368,232});
    panel(white,{369,228},{406,224},{421,225},{386,230});
    tri(50,{386,230},{421,225},{420,228});
    tri(50,{405,225},{425,222},{421,226});
    tri(white,{366,230},{372,227.5f},{388,230});
    panel(385,{512,226},{537,227},{537,229},{511,228});
    panel(white,{511,224},{531,225},{537,227},{512,227});
    tri(50,{508,222},{516,225},{512,227});
  }

  template<class Looks,class Picture>
  static void draw(const Looks &looks,Picture &out,int window,int wide,size_t setup)
  {
    out.frame[4*(Picture::FRAME_HEAD+setup*Picture::SETUP+material)+1]=118.f;
    const auto &mesh=looks.at(key());
    auto &g=out.instances.emplace_back();
    g.first_face=mesh.first_face;
    g.faces=mesh.faces;
    g.faces_before=out.most_in_window;
    out.most_in_window+=mesh.faces;
    out.faces+=mesh.faces;
    std::copy_n(mesh.box,6,out.boxes.emplace_back().begin());
    g.setup=uint32_t(setup);
    g.window=window;
    g.flags=scene::GpuInstance::SCENE_WINDOW;
    g.viewport[1]=495+2*wide;
    g.viewport[3]=383;
    g.band[1]=-1;
    g.centre[0]=248.f+wide;
    g.centre[1]=192.f;
    g.light[2]=-1.f;
    g.light[3]=g.view_focus[0]=g.view_focus[1]=g.matrix[0][3]=g.matrix[1][3]=Rush::Actor::lens;
    g.depth_adjust=0x3f800000;
    g.matrix[0][0]=g.matrix[1][1]=g.matrix[2][2]=g.matrix[3][3]=1.f;
    g.matrix[2][3]=128.f;
    g.matrix[3][2]=depth;
    std::fill_n(g.side_z,4,1.f);
  }
};
} // namespace christmas
