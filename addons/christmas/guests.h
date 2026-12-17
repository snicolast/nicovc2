#pragma once
#include "dance.h"
#include "street_decor.h"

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
  // File 1 shot marks, first and second cel, blue and red respectively.
  static constexpr Part sparks[2][2]={
    {{0x89a7eb,0x3813c,0xf492c},{0x89a800,0x38140,0xf493c}},
    {{0x89a815,0x38144,0xf494c},{0x89a82a,0x38148,0xf495c}}
  };
  static scene::GpuLookKey key(int j,bool flash=false) { return {0,0,0,0,(flash?200u:100u)+j}; }
  static scene::GpuLookKey spark_key(int cel,int player) { return {0,0,0,0,300u+2*cel+player}; }

  template<class Looks, class Load>
  static void prepare(std::vector<scene::GpuFace> &faces, Looks &looks, Load load)
  {
    if (looks.count(key(1))) return;
    StreetDecor::prepare(faces,looks);
    scene::DrawList scratch;
    scratch.setups.emplace_back();
    std::array<typename Looks::mapped_type,std::size(parts)> ranges{};
    auto cache=[&](const scene::Instance &in,auto &range) {
      const auto p=load(in);
      range.first_face=p.first_face;
      range.faces=p.faces;
      std::copy_n(p.box,6,range.box);
    };
    for (size_t i=0;i<ranges.size();++i)
    {
      auto &in=scratch.instances.emplace_back();
      in.model=parts[i].model;
      in.texture_headers=parts[i].headers;
      in.texture_points=parts[i].points;
      in.links=~0u;
      cache(in,ranges[i]);
      // The board switches the hit actor to its white texture RAM headers.
      // Cache the bare head too, as the detached hat keeps its own colours.
      auto flash=in;
      flash.texture_headers=0x800000;
      cache(flash,looks[key(int(i)+1,true)]);
    }
    for(int cel:{0,1}) for(int player:{0,1})
    {
      const auto &p=sparks[cel][player];
      scene::Instance in{};
      in.model=p.model;
      in.texture_headers=p.headers;
      in.texture_points=p.points;
      in.links=0x10002;
      cache(in,looks[spark_key(cel,player)]);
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

  template<class Looks,class Picture>
  static void draw(const Dance &d,const scene::DrawList &list,const Looks &looks,
                   Picture &out,int window,int wide)
  {
    if (!looks.count(key(1)) || out.instances.empty()) return;
    const Guests cast(d,list,wide);
    const bool impacts=rush.mode==Rush::Play && (rush.impacts[0].left || rush.impacts[1].left);
    const bool street=rush.active() && rush.mode!=Rush::Farewell;
    if (!cast.count && !impacts && !street) return;
    const auto dancing=RushPose::articulate(RushPose::pose(d.beat));
    // Per-face lamp data may follow the scene's setups. Keep those offsets
    // intact and put one aligned festive light setup after it.
    constexpr size_t stride=4*Picture::SETUP, head=4*Picture::FRAME_HEAD;
    const size_t setup=(out.frame.size()-head+stride-1)/stride;
    out.frame.resize(head+(setup+1+int(street))*stride,0.f);
    if(street) StreetDecor::draw(looks,out,window,wide,setup+1);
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
      const auto rig=playing ? s.actor->rig() : dancing;
      const float fall=playing && !street_motion.ready ? s.actor->collapse() : 0.f;
      const float hat_time=playing ? s.actor->hat_age/32.f : 0.f;
      const bool loose=hat_time>0;
      const bool flash=playing && s.actor->flashing();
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
      for (int part=1;part<=(loose && hat_time<1.f ? 16 : 15);++part)
      {
        const bool hat=part==16;
        const int j=hat ? 2 : part;
        constexpr int suit[]={0,17,16,18,19,5,20,21,8};
        const auto &mesh=looks.at(hat ? scene::GpuLookKey{0,0,0,0,uint64_t(s.shades)} :
                                  key(playing && j==5 ? 22 : s.shades && j<=8 ? suit[j] : j,flash));
        auto &g=out.instances.emplace_back();
        g.first_face=mesh.first_face;
        g.faces=mesh.faces;
        if (loose && !flash && part==2) g.faces-=hat_faces;
        g.faces_before=before;
        before+=g.faces;
        out.faces+=g.faces;
        std::copy_n(mesh.box,6,out.boxes.emplace_back().begin());
        g.setup=flash ? 0 : int(setup);
        g.flags=scene::GpuInstance::SCENE_WINDOW;
        g.window=window;
        g.band[1]=-1;
        g.viewport[1]=495+2*wide;
        g.viewport[3]=383;
        const float x=s.x+dir*(hat ? -69.f*hat_time : 28.f*fall);
        const float elevation=hat ? s.actor->y-350.f*hat_time+580.f*hat_time*hat_time : y;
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
        const auto spin=hat ? Dance::Turn(-dir*hat_time*7.f) : tumble;
        const auto pivot=hat ? s.actor->hat_origin : spin.rotate(yaw.rotate(rig.joint[j]));
        for (int k=0;k<3;++k)
        {
          auto v=spin.rotate(yaw.rotate(hat ? RushPose::axis(j,k) : rig.axis[j][k]));
          for (int n=0;n<3;++n) g.matrix[k][n]=scale*v[n];
          g.matrix[3][k]=scale*pivot[k];
        }
        g.matrix[3][0]+=(x-g.centre[0])*depth/focus;
        g.matrix[3][1]+=(g.centre[1]-elevation)*depth/focus;
        g.matrix[3][2]+=depth;
      }
    }
    out.most_in_window=before;
    if(!impacts) return;
    // One overlay window after the street, using the board's fixed 1200 lens.
    // Leave the player sights to the normal UI pass above these marks.
    before=0;
    for(int p:{0,1})
    {
      const auto &hit=rush.impacts[p];
      if(!hit.left) continue;
      const auto &mesh=looks.at(spark_key(hit.left<=2,p));
      auto &g=out.instances.emplace_back();
      g.first_face=mesh.first_face;
      g.faces=mesh.faces;
      g.faces_before=before;
      before+=g.faces;
      out.faces+=g.faces;
      std::copy_n(mesh.box,6,out.boxes.emplace_back().begin());
      g.window=window+1;
      g.mode=1;
      g.viewport[1]=495+2*wide;
      g.viewport[3]=383;
      g.band[1]=-1;
      g.centre[0]=hit.x+wide;
      g.centre[1]=hit.y;
      g.light[0]=-0.37f; g.light[1]=-0.85f; g.light[2]=0.36f; g.light[3]=1200.f;
      g.depth_adjust=0x3f804000;
      g.view_focus[0]=g.view_focus[1]=g.matrix[0][3]=g.matrix[1][3]=1200.f;
      g.matrix[0][0]=g.matrix[1][1]=g.matrix[2][2]=100.f;
      g.matrix[2][3]=128.f;
      g.matrix[3][2]=1200.f;
      g.matrix[3][3]=1.f;
      std::fill_n(g.side_z,4,1.f);
    }
    out.most_in_window=std::max(out.most_in_window,before);
  }
};
} // namespace christmas
