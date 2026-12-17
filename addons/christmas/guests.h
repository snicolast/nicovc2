#pragma once
#include "dance.h"
#include "rush.h"

namespace christmas {

// The extra cast belongs to a picture, never to a board actor or motion slot.
struct Guests
{
  // File 1 ROM references in joint order, plus an alternate outfit. Both
  // hands are empty for the dance. Rush uses the gun hand until the music changes.
  struct Part { uint32_t model, headers, points; };
  static constexpr Part parts[] = {
    {0x82a5fd,0xf5d0,0x9fae2}, {0x8291ac,0xee28,0x9ec96},
    {0x829e9f,0xf308,0x9f58e}, {0x82b5cf,0xfbd4,0xa061e}, {0x82b248,0xfa84,0xa038e},
    {0x829c1d,0xf214,0x9f3c2}, {0x82b3e3,0xfb20,0xa04be}, {0x82af76,0xf974,0xa017a},
    {0x82a121,0xf3fc,0x9f75a},
    {0x820aa6,0xbbd0,0x989ca}, {0x81fc78,0xb668,0x97fa2}, {0x81395d,0x6e8c,0x8f044},
    {0x820b79,0xbc20,0x98a5e}, {0x821a69,0xc1c0,0x9952c}, {0x813a3a,0x6edc,0x8f0ec},
    {0x89899b,0x37600,0xf336e}, {0x899081,0x37880,0xf3876},
    {0x898fa3,0x37834,0xf37c6}, {0x899373,0x37998,0xf3ab2},
    {0x898ec5,0x377e8,0xf3716}, {0x89929f,0x3794c,0xf3a0a},
    {0x8e5109,0x53d9c,0x1ac80e}
  };
  static scene::GpuLookKey key(int j) { return {0,0,0,0,100u+j}; }

  template<class Looks, class Load>
  static void prepare(std::vector<scene::GpuFace> &faces, Looks &looks, Load load)
  {
    if (looks.count(key(1))) return;
    scene::DrawList scratch;
    scratch.setups.emplace_back();
    std::array<typename Looks::mapped_type,std::size(parts)> ranges{};
    for (size_t i=0;i<ranges.size();++i)
    {
      auto &in=scratch.instances.emplace_back();
      in.model=parts[i].model;
      in.texture_headers=parts[i].headers;
      in.texture_points=parts[i].points;
      in.links=~0u;
      const auto p=load(in);
      ranges[i].first_face=p.first_face;
      ranges[i].faces=p.faces;
      std::copy_n(p.box,6,ranges[i].box);
    }
    dress(scratch,ranges,faces,looks,[](const auto &,bool dedicated,bool){ return dedicated; });
    for (bool wide:{false,true})
    {
      auto [it,fresh]=looks.try_emplace(scene::GpuLookKey{0,0,0,0,uint64_t(wide)});
      if (!fresh) continue;
      auto &cap=it->second;
      cap.first_face=uint32_t(faces.size());
      cap.faces=hat_faces;
      append_hat(faces,cap.first_face,cap.box,wide);
    }
    for (int j=1;j<=int(ranges.size());++j) looks.emplace(key(j),ranges[j-1]);
  }

  struct Spot { float x, size, delay; bool shades; const Rush::Actor *actor=nullptr; };
  std::array<Spot,10> spots{};
  int count=0;

  // Same seed and frozen head positions throughout the eight beats.
  // Favour the clearest lanes, leaving room for the original dancers.
  Guests(const Dance &d,const scene::DrawList &list,int wide)
  {
    uint32_t seed=d.cast_seed;
    auto roll=[&](int n) {
      seed=1664525u*seed+1013904223u;
      return int((seed>>8)%n);
    };
    const float width=496.f+2*wide;
    const int lanes=std::clamp(int(width/122.f),4,7);
    if (rush.active())
    {
      if (rush.mode!=Rush::Play && rush.mode!=Rush::Party) return;
      for(const auto &a:rush.actors) if(a.lane>=0 && (!d.active || a.exposed))
        spots[count++]={a.x+wide,a.size,0,a.shades,&a};
      std::sort(spots.begin(),spots.begin()+count,[](Spot a,Spot b){return a.size<b.size;});
      if (rush.mode!=Rush::Party) return;
    }
    const int originals=count;
    const int wanted=originals+std::min(lanes,d.count+originals ? 1+roll(3) : 3+roll(3));
    bool used[7]{};
    for (;count<wanted;++count)
    {
      int best=-1;
      float score=-1;
      for (int k=0;k<lanes;++k)
      {
        if (used[k]) continue;
        const float x=(k+0.5f)*width/lanes;
        float gap=110.f;
        for(int i=0;i<d.count;++i)
        {
          const auto &r=d.dancers[i];
          const auto &head=list.instances[r.head];
          const float centre=0.5f*width+r.bind[2][0]*head.focus[0]/r.bind[2][2];
          gap=std::min(gap,std::abs(x-centre));
        }
        for(int i=0;i<originals;++i) gap=std::min(gap,std::abs(x-spots[i].x));
        if (gap<92.f && count) continue;
        const float rank=gap+roll(16);
        if (rank>score) { best=k; score=rank; }
      }
      if (best<0) break;
      used[best]=true;
      spots[count]={(best+0.5f)*width/lanes, 87.f+roll(11), roll(4)*0.07f, bool(roll(2))};
    }
  }

  static Dance::Rig pose(float beat)
  {
    Dance::Rig r;
    r.bind[2]={0,0.40f,0};
    for (int a : {3,6})
    {
      const float side=a==3 ? -1.f : 1.f;
      r.bind[a]={side*0.24f,0.29f,0};
      r.bind[a+1]={side*0.24f,0.03f,0};
      r.bind[a+2]={side*0.24f,-0.18f,0};
      r.bind[a+7]={side*0.09f,-0.18f,0};
      r.bind[a+8]={side*0.16f,-0.56f,0};
      r.bind[a+9]={side*0.24f,-0.99f,0};
    }
    r.pose(beat,false);
    return r;
  }

  static Dance::Rig stride(const Rush::Actor &a)
  {
    auto r=pose(0);
    const float step=std::sin(a.stride), run=a.run, squat=a.duck;
    const float aim=1.f-run;
    // Keep the torso over the planted leg, with a forward lean on entry.
    r.turn[1]=Dance::Turn(-0.24f*run-0.46f*squat,{1,0,0});
    auto attach=[&](int parent,int child) {
      r.joint[child]=Dance::add(r.joint[parent],
          r.turn[parent].rotate(Dance::sub(r.bind[child],r.bind[parent])));
    };
    attach(1,2);
    for (int arm : {3,6})
    {
      const float side=arm==3 ? -1.f : 1.f;
      const float swing=side*step*run;
      const auto pitch=[](float angle){return Dance::Turn(angle,{1,0,0});};
      const int leg=arm+7;
      r.turn[leg]=pitch(0.28f*run+0.72f*swing+1.02f*squat);
      r.turn[leg+1]=pitch(-0.54f*run+0.58f*swing-1.12f*squat);
      r.turn[leg+2]=pitch(std::min(0.f,0.52f*swing));
      attach(leg,leg+1); attach(leg+1,leg+2);
      attach(1,arm);
      const float raise=arm==3 ? 1.48f : 0.81f;
      r.turn[arm]=pitch(raise*aim-0.65f*swing);
      attach(arm,arm+1);
      r.turn[arm+1]=Dance::Turn::aim({0,-1,0},
          {side*(arm==3 ? -0.25f : -0.95f)*aim,0.12f*aim-0.45f*swing,-1.f},1.f);
      r.turn[arm+2]=arm==3 ? pitch(1.49f-0.3f*swing) : r.turn[arm+1];
      attach(arm+1,arm+2);
    }
    return r;
  }

  // Local X runs along each limb, except on the head and shoes.
  static Point axis(int joint,int k)
  {
    static constexpr Point torso[]={{0,1,0},{0,0,1},{1,0,0}};
    static constexpr Point head[]={{0,0,-1},{1,0,0},{0,-1,0}};
    static constexpr Point shoe[]={{-1,0,0},{0,1,0},{0,0,-1}};
    static constexpr Point limb[]={{0,-1,0},{0,0,-1},{1,0,0}};
    if (joint==1) return torso[k];
    if (joint==2) return head[k];
    if (joint==12 || joint==15) return shoe[k];
    if (joint>=10) return Dance::Turn(joint<13 ? -0.18f : 0.18f).rotate(limb[k]);
    return limb[k];
  }

  template<class Looks,class Picture>
  static void draw(const Dance &d,const scene::DrawList &list,const Looks &looks,
                   Picture &out,int window,int wide)
  {
    if (!looks.count(key(1)) || out.instances.empty()) return;
    const Guests cast(d,list,wide);
    if (!cast.count) return;
    const auto dancing=pose(d.beat);
    // Per-face lamp data may follow the scene's setups. Keep those offsets
    // intact and put one aligned festive light setup after it.
    constexpr size_t stride=4*Picture::SETUP, head=4*Picture::FRAME_HEAD;
    const size_t setup=(out.frame.size()-head+stride-1)/stride;
    out.frame.resize(head+(setup+1)*stride,0.f);
    for (int k=0;k<32;++k)
    {
      float *shade=out.frame.data()+head+setup*stride+k*4;
      shade[0]=k==material ? 61.f : 116.f;
      shade[1]=k==material ? 64.f : 68.f;
    }
    uint32_t before=out.most_in_window;
    for (int i=0;i<cast.count;++i)
    {
      const Spot &s=cast.spots[i];
      const float t=std::clamp((std::min(d.beat,8.f-d.beat)-s.delay)/0.65f,0.f,1.f);
      if (!s.actor && t<=0.f) continue;
      const bool playing=s.actor && !d.active;
      const auto rig=playing ? Guests::stride(*s.actor) : dancing;
      const float fall=playing ? s.actor->fall/32.f : 0.f;
      const float dir=s.actor ? float(s.actor->dir) : 1.f;
      const Dance::Turn tumble(fall*dir*2.7f);
      const Dance::Turn yaw(playing ? s.actor->yaw : 0.f,{0,1,0});
      const float lift=1.f-t;
      const float y=s.actor ? s.actor->y+195.f*fall*fall : 348.f-s.size+lift*lift*240.f-12.f*std::sin(t*Dance::pi);
      // Put Rush actors at their real street depth so the parked car,
      // newspaper box and shop walls occlude them on the way in.
      const float focus=s.actor ? Rush::Actor::lens : 520.f;
      const float depth=s.actor ? focus/s.size : 3.5f-s.size*0.014f;
      const float scale=s.size*depth/focus;
      for (int part=1;part<=(fall>0 ? 16 : 15);++part)
      {
        const bool hat=part==16;
        const int j=hat ? 2 : part;
        constexpr int suit[]={0,17,16,18,19,5,20,21,8};
        const auto &mesh=looks.at(hat ? scene::GpuLookKey{0,0,0,0,uint64_t(s.shades)} :
                                  key(playing && j==5 ? 22 : s.shades && j<=8 ? suit[j] : j));
        auto &g=out.instances.emplace_back();
        g.first_face=mesh.first_face;
        g.faces=mesh.faces;
        if (fall>0 && part==2) g.faces-=hat_faces;
        g.faces_before=before;
        before+=g.faces;
        out.faces+=g.faces;
        std::copy_n(mesh.box,6,out.boxes.emplace_back().begin());
        g.setup=int(setup);
        g.flags=scene::GpuInstance::SCENE_WINDOW;
        g.window=window;
        g.band[1]=-1;
        g.viewport[1]=495+2*wide;
        g.viewport[3]=383;
        const float x=s.x+dir*fall*(hat ? -69.f : 28.f);
        const float elevation=hat ? s.actor->y-350.f*fall+580.f*fall*fall : y;
        g.centre[0]=s.actor ? 248.f+wide : x;
        g.centre[1]=s.actor ? 192.f : elevation;
        g.light[0]=0.45f; g.light[1]=-0.63f; g.light[2]=0.63f; g.light[3]=depth;
        g.depth_adjust=0x3f800000;
        g.view_focus[0]=g.view_focus[1]=g.matrix[0][3]=g.matrix[1][3]=focus;
        g.matrix[2][3]=128.f/scale;
        g.matrix[3][3]=1.f/scale;
        // The entire troupe stays in front of the near plane. Clip at the
        // viewport while entering/leaving, independent of the frozen lens.
        std::fill_n(g.side_z,4,1.f);
        const auto spin=hat ? Dance::Turn(-dir*fall*7.f) : tumble;
        const auto pivot=hat ? rig.joint[j] : spin.rotate(yaw.rotate(rig.joint[j]));
        for (int k=0;k<3;++k)
        {
          auto v=spin.rotate(yaw.rotate(rig.turn[j].rotate(axis(j,k))));
          for (int n=0;n<3;++n) g.matrix[k][n]=scale*v[n];
          g.matrix[3][k]=scale*pivot[k];
        }
        g.matrix[3][0]+=(x-g.centre[0])*depth/focus;
        g.matrix[3][1]+=(g.centre[1]-elevation)*depth/focus;
        g.matrix[3][2]+=depth;
      }
    }
    out.most_in_window=before;
  }
};
} // namespace christmas
