#pragma once
#include "rush.h"

namespace christmas {

// Snow on the parked sedan. Its nearest bumper is at camera Z 26.69.
// Place the snow just above the body so runners in front also cover it.
struct StreetDecor
{
  static constexpr float depth=26.6f;
  // Parked sedan in File 1, expressed in the camera at the Ready screen.
  // The sedan faces down the street, with its axes along -X, Y, -Z.
  static constexpr uint32_t sedan=0x838789;
  static constexpr Point basis[]={{-0.1772873f,-0.0200019f,0.9839559f},
                                  {0.f,0.9997935f,0.02032385f},
                                  {-0.9841591f,0.00360316f,-0.1772507f}};
  static constexpr Point origin={6.860092f,-2.144410f,28.10625f};
  static Point local(Point p)
  {
    Point v{};
    for(int i=0;i<3;++i)
      for(int j=0;j<3;++j) v[i]+=basis[i][j]*(p[j]-origin[j]);
    return v;
  }

  // prepare(), export_scene() and stage() share the game's frame lock.
  // The join pass runs after unlock, so it uses a render-thread snapshot.
  inline static float intro_time=-1.f;
  using View=std::array<float,12>;
  inline static View prior{},current{};
  inline static thread_local float time=-1.f;
  inline static thread_local View camera{};

  // Use the camera itself. The parked car can be culled in 4:3.
  // The shader needs the current three axes and eye in Ready space.
  static void capture(const Camera &cam,bool first)
  {
    prior=current;
    for(int i=0;i<4;++i)
    {
      Point p{};
      if(i<3)
      {
        p[i]=1.f;
        p=cam.unturn(p);
      }
      else p={cam.eye[0]-96.f,cam.eye[1]+10.f,cam.eye[2]+262.5f};
      for(int j=0;j<3;++j)
        current[i*3+j]=-p[0]*basis[0][j]+p[1]*basis[1][j]-p[2]*basis[2][j]+(i==3 ? origin[j] : 0.f);
    }
    if(first) prior=current;
  }
  static void stage(float part)
  {
    time=intro_time;
    if(time<0.f) return;
    for(size_t i=0;i<camera.size();++i) camera[i]=std::lerp(prior[i],current[i],part);
  }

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
        const Point pos=local({(p[0]-248)*(depth+z)/Rush::Actor::lens,
                         (192-p[1])*(depth+z)/Rush::Actor::lens,depth+z});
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
  static void draw(const Looks &looks,Picture &out,int window,int wide,size_t setup,size_t anchor=size_t(-1))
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
    g.matrix[3][3]=1.f;
    for(int i=0;i<4;++i)
      std::copy_n(i<3 ? basis[i].data() : origin.data(),3,g.matrix[i]);
    g.matrix[2][3]=128.f;
    if(anchor!=size_t(-1))
    {
      const auto &car=out.instances[anchor];
      std::memcpy(g.matrix,car.matrix,sizeof g.matrix);
      std::memcpy(g.was,car.was,sizeof g.was);
      std::memcpy(g.to,car.to,sizeof g.to);
      std::copy_n(car.view_focus_was,2,g.view_focus_was);
      g.motion=car.motion;
    }
    std::fill_n(g.side_z,4,1.f);
  }

  template<class Looks,class Picture>
  static void arrival(const std::vector<uint32_t> &models,const Looks &looks,Picture &out,int window,int wide)
  {
    if(intro_time<0.f || !looks.count(key())) return;
    for(size_t i=0;i<models.size();++i)
    {
      if(models[i]!=sedan || out.instances[i].window!=window) continue;
      if(out.instances[i].matrix[3][2]<4.f) return; // behind the camera
      constexpr size_t stride=4*Picture::SETUP, head=4*Picture::FRAME_HEAD;
      const size_t setup=(out.frame.size()-head+stride-1)/stride;
      out.frame.resize(head+(setup+1)*stride,0.f);
      draw(looks,out,window,wide,setup,i);
      return;
    }
  }
};
} // namespace christmas
