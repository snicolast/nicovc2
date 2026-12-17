#pragma once
#include "dance.h"
#include <bit>

namespace christmas {

// A rotation is stored as three column vectors, just like a File 1 part.
struct StreetFrame
{
  using Basis=std::array<Point,3>;
  std::array<Point,16> joint{};
  std::array<Basis,16> axis{};

  static Point rotate(const Basis &basis,Point v)
  {
    Point p{};
    for(int i=0;i<3;++i) for(int j=0;j<3;++j) p[i]+=basis[j][i]*v[j];
    return p;
  }
  static Point unit(Point p,Point fallback)
  {
    const float n=Dance::dot(p,p);
    if(n<0.00001f) return fallback;
    const float f=1.f/std::sqrt(n);
    return {p[0]*f,p[1]*f,p[2]*f};
  }
  // Cross-fade short transitions without scaling the rigid meshes.
  static StreetFrame blend(const StreetFrame &a,const StreetFrame &b,float t)
  {
    if(t<=0) return a;
    if(t>=1) return b;
    StreetFrame out;
    auto mix=[&](Point p,Point q){
      for(int k=0;k<3;++k) p[k]+=(q[k]-p[k])*t;
      return p;
    };
    for(int j=0;j<16;++j)
    {
      out.joint[j]=mix(a.joint[j],b.joint[j]);
      auto &r=out.axis[j];
      r[0]=unit(mix(a.axis[j][0],b.axis[j][0]),b.axis[j][0]);
      r[2]=unit(Dance::cross(r[0],mix(a.axis[j][1],b.axis[j][1])),b.axis[j][2]);
      r[1]=Dance::cross(r[2],r[0]);
    }
    return out;
  }
};

// File 1 reads an XYZ root and 40 signed turn values per sample.
// Decode only the selected sequences from the player's already loaded
// ROMs. No board writes, second game loop or extracted animation files.
struct StreetMotion
{
  // The file indexes shots by sphere, shot number and stance. Keep the
  // clip IDs so the same table can select a pose without touching work RAM.
  enum Clip { Flinch=25, Back=26, ShoulderFall=33, Twist=44, Drop=50, Run=92, HeadFall=140,
              High=167, ChestFall=382, RightFall=394, LeftFall=395 };
  struct Sphere { int joint; Point centre; float radius; };
  struct Action { int id=0; bool mirror=false; };
  std::array<Sphere,21> spheres{};
  Action response[2][2][21]{};
  struct Sequence
  {
    std::vector<StreetFrame> frames, mirrored;
    bool lands=false;
  };
  std::array<Sequence,LeftFall+1> clips;
  bool ready=false;

  static StreetFrame decode(const std::array<Point,16> &offset,Point root,
                            const std::array<int16_t,40> &turns)
  {
    constexpr int parent[]={-1,0,1,1,3,4,1,6,7,0,9,10,11,9,13,14};
    constexpr StreetFrame::Basis facing={Point{-1,0,0},Point{0,1,0},Point{0,0,-1}};
    StreetFrame frame;
    frame.joint[0]=StreetFrame::rotate(facing,root);
    int k=0;
    const auto angle=[&](){return turns[k++]*(-Dance::pi/32768.f);};
    for(int j=0;j<16;++j)
    {
      const int p=parent[j];
      if(j) frame.joint[j]=Dance::add(frame.joint[p],StreetFrame::rotate(frame.axis[p],offset[j]));
      // Elbows and knees are hinges. Feet have absolute orientation.
      const bool hinge=j==4 || j==7 || j==11 || j==14;
      const auto &base=j==0 || j==12 || j==15 ? facing : frame.axis[p];
      const Dance::Turn x(hinge ? 0 : angle(),{1,0,0});
      const Dance::Turn y(hinge ? 0 : angle(),{0,1,0});
      const Dance::Turn z(angle());
      for(int n=0;n<3;++n)
      {
        Point v{}; v[n]=1;
        frame.axis[j][n]=StreetFrame::rotate(base,z.rotate(y.rotate(x.rotate(v))));
      }
    }
    return frame;
  }

  // File 1 mirrors the root and swaps the two seven-angle limb chains
  // before articulation. The gun stays attached to the same hand.
  static void mirror(Point &root,std::array<int16_t,40> &t)
  {
    root[0]=-root[0];
    for(int k:{0,1,2,3,4,6,7,9,10,13,14,16,17,20,21,23,24,26,27,31,32,33,34,38,39})
      t[k]=int16_t(-t[k]);
    for(int k:{1,6}) t[k]=int16_t(t[k]-32768);
    for(int k:{9,26}) for(int j=0;j<7;++j) std::swap(t[k+j],t[k+7+j]);
  }

  template<class Read>
  void load(const std::vector<uint8_t> &data,Read word)
  {
    ready=false;
    if(data.size()<0x800000+LeftFall*8) return;
    std::array<Point,16> offset{};
    const uint32_t skeleton=word(0xb9b54);
    if(skeleton!=0xba104) return;
    for(int j=0;j<16;++j) for(int k=0;k<3;++k)
    {
      float v=std::bit_cast<float>(word(skeleton+12*j+4*k));
      if(!std::isfinite(v) || std::abs(v)>1.f) return;
      offset[j][k]=v;
    }
    const auto volumes=word(0xb9b58);
    if(volumes!=0xba344) return;
    for(int i=0;i<21;++i)
    {
      const uint32_t base=volumes+20*i;
      auto &v=spheres[i];
      v.joint=int(word(base));
      if(v.joint<1 || v.joint>=16) return;
      for(int k=0;k<3;++k)
      {
        v.centre[k]=std::bit_cast<float>(word(base+4+k*4));
        if(!std::isfinite(v.centre[k]) || std::abs(v.centre[k])>1.f) return;
      }
      v.radius=std::bit_cast<float>(word(base+16));
      if(!(v.radius>0.f && v.radius<0.5f)) return;
    }
    std::array<bool,LeftFall+1> needed{}, flip{};
    for(int id:{Run,High,Flinch,Back,ShoulderFall,Twist,Drop,HeadFall,ChestFall,LeftFall,RightFall}) needed[id]=true;
    for(int id:{Flinch,Back,ShoulderFall,Twist,Drop,HeadFall}) flip[id]=true;
    for(int hit:{0,1}) for(int low:{0,1})
    {
      auto &row=response[hit][low];
      std::fill_n(row,21,Action{});
      const auto table=word(0xab090+4*hit);
      if(table!=0xab078u+8*hit) return;
      auto ptr=word(table+4*low);
      for(;;ptr+=16)
      {
        if(ptr<0xaadc0 || ptr>0xab020 || (ptr&3)) return;
        const auto mask=word(ptr);
        if(mask==~0u) break;
        const int id=int(word(ptr+4));
        if(id<=0 || id>LeftFall || !mask || mask>>21) return;
        const bool mirrored=word(ptr+12)!=0;
        needed[id]=true;
        if(mirrored) flip[id]=true;
        for(int bit=0;bit<21;++bit) if(mask&(1u<<bit)) row[bit]={id,mirrored};
      }
    }
    for(int id=1;id<=LeftFall;++id) if(needed[id])
    {
      const int index=id-1;
      const uint32_t meta=word(0xaa410+index*4);
      if(meta<0x80000 || meta>=0x200000 || (meta&1)) return;
      const unsigned count=(word(meta&~3u)>>((meta&2)*8))&65535;
      if(count<22 || count>120) return;
      uint32_t ptr[2];
      std::memcpy(ptr,data.data()+0x800000+8*index,8);
      const size_t xyz=ptr[0]-0x2000000u, angles=ptr[1]-0x2000000u;
      if(xyz>=data.size() || angles>=data.size() ||
         count*12>data.size()-xyz || count*80>data.size()-angles) return;
      auto &clip=clips[id];
      clip={};
      auto &frames=clip.frames;
      frames.reserve(count);
      for(unsigned t=0;t<count;++t)
      {
        Point root;
        std::array<int16_t,40> turns;
        std::memcpy(root.data(),&data[xyz+12*t],12);
        std::memcpy(turns.data(),&data[angles+80*t],80);
        for(float v:root) if(!std::isfinite(v) || std::abs(v)>10.f) return;
        frames.push_back(decode(offset,root,turns));
        if(flip[id])
        {
          mirror(root,turns);
          clip.mirrored.push_back(decode(offset,root,turns));
        }
        // A somersault touches down head first. End before the rebound.
        if(root[1]<0.22f || (id==HeadFall && frames.back().joint[2][1]<0.14f))
        {
          clip.lands=true;
          break;
        }
      }
      if(frames.size()<2) return;
    }
    for(int id:{Back,ShoulderFall,Twist,Drop,ChestFall,LeftFall,RightFall})
    {
      if(!clips[id].lands) return;
    }
    ready=true;
  }
};
inline thread_local StreetMotion street_motion;
} // namespace christmas
