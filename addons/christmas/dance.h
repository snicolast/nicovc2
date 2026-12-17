#pragma once
#include "hat.h"
#include "score.h"

namespace christmas {

struct Dance
{
  // Only the synchronous presenter uses this pose. The board, motion
  // history, draw list, animation clock and collision poses stay untouched.
  bool active = false;
  float beat = 0;
  int count = 0;
  uint32_t cast_seed = 1;
  static constexpr float pi = 3.14159265f;

  static Point sub(Point a, Point b)
  {
    for(int k=0;k<3;++k) a[k]-=b[k];
    return a;
  }
  static Point add(Point a, Point b)
  {
    for(int k=0;k<3;++k) a[k]+=b[k];
    return a;
  }
  static float dot(Point a, Point b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
  static Point cross(Point a, Point b)
  {
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
  }
  struct Turn
  {
    Point axis{0,0,1};
    float c=1, s=0;
    Turn() = default;
    Turn(float angle, Point a={0,0,1}) : axis(a), c(std::cos(angle)), s(std::sin(angle)) {}
    Point rotate(Point p) const
    {
      const Point q=cross(axis,p);
      const float along=dot(axis,p)*(1-c);
      for(int k=0;k<3;++k) p[k]=p[k]*c+q[k]*s+along*axis[k];
      return p;
    }
    static Turn aim(Point from, Point to, float strength)
    {
      auto axis=cross(from,to);
      const float length=std::sqrt(dot(axis,axis));
      if (length<0.00001f) return {};
      for (float &v:axis) v/=length;
      return Turn(std::atan2(length,dot(from,to))*strength,axis);
    }
  };

  struct Rig
  {
    std::array<Point,16> bind{}, joint{};
    std::array<Turn,16> turn{};
    size_t head=0;
    void pose(float beat, bool seated)
    {
      const float fade=std::clamp(std::min(beat,8.f-beat)*2.7f,0.f,1.f);
      const float sway=std::sin(pi*beat);
      const float pulse=0.5f-0.5f*std::cos(2*pi*beat);
      const float bounce=fade*(seated ? 0.025f : 0.095f);
      joint[1]=joint[9]=add(bind[1],{bounce*sway,bounce*(pulse-0.36f),0});
      turn[1]=Turn(-0.36f*sway*fade);
      turn[2]=Turn(0.24f*sway*fade);
      turn[9]=Turn(0.14f*sway*fade);
      auto attach=[&](int parent,int child){
        joint[child]=add(joint[parent],turn[parent].rotate(sub(bind[child],bind[parent])));
      };
      attach(1,2);
      const float orientation=bind[3][0]<bind[6][0] ? 1.f : -1.f;
      for (int a : {3,6})
      {
        const float side=orientation*(a==3 ? -1.f : 1.f);
        const float reach=beat<4.f ? -side*sway : 0.9f-1.65f*pulse;
        attach(1,a);
        turn[a]=Turn::aim(sub(bind[a+1],bind[a]),{side*(0.8f-0.21f*pulse),reach-0.06f,-0.25f},fade);
        attach(a,a+1);
        turn[a+1]=turn[a+2]=Turn::aim(sub(bind[a+2],bind[a+1]),
            {side*(0.15f+0.5f*reach),0.38f+0.92f*reach,-0.32f},fade);
        attach(a+1,a+2);
        const int leg=a+7;
        attach(9,leg);
        const float kick=std::max(0.f,sway*side)*fade*(seated ? 0.f : 1.f);
        turn[leg]=Turn(0.38f*kick,{1,0,0});
        attach(leg,leg+1);
        turn[leg+1]=Turn(-side*0.54f*kick);
        attach(leg+1,leg+2);
        turn[leg+2]=turn[leg+1];
      }
    }
  };
  std::array<Rig,10> dancers{};

  void bind(const uint8_t *work, const scene::DrawList &list, int wide)
  {
    count=0;
    if (!work) return;
    const uint32_t base=read(work,0x800)-0x500000u;
    if (base>0x100000-10*4096 || (base&3)) return;
    const Camera cam(work);
    for(int n=0;n<10;++n)
    {
      const uint8_t *o=work+base+n*4096;
      const auto type=read(o,0xc90);
      if (!(read(o,0)&0x80000000u) || !enemy_role(type) ||
          (read(o,0xc88)==0 && read<uint16_t>(o,0xea8)==2 && read(o,0xec0)==1)) continue;
      auto &r=dancers[count];
      const Point neck=cam.view(read<Point>(o,0x2c0));
      if (!(neck[2]>0.25f)) continue;
      for (size_t i=0;i<list.instances.size();++i)
      {
        const auto &in=list.instances[i];
        if (in.tag || !in.in_rom() || in.setup>=list.setups.size() ||
            list.setups[in.setup].shade[material].ambient!=64.f) continue;
        const Point d=sub(neck,{in.matrix[9],in.matrix[10],in.matrix[11]});
        if (dot(d,d)>0.0003f || std::abs(neck[0]*in.focus[0])>neck[2]*(248+wide) ||
            std::abs(neck[1]*in.focus[1])>neck[2]*192.f) continue;
        r.head=i;
        for(int j=1;j<16;++j) r.bind[j]=cam.view(read<Point>(o,0x260+48*j));
        r.pose(beat,type==4 || type==8);
        ++count;
        break;
      }
    }
  }

  void apply(size_t index, const scene::Instance &in, float (&m)[4][4]) const
  {
    if (in.tag) return;
    const Point p{in.matrix[9],in.matrix[10],in.matrix[11]};
    for(int i=0;i<count;++i)
    {
      const auto &r=dancers[i];
      if (index+2<r.head || index>r.head+18) continue;
      for(int j=1;j<=15;++j)
      {
        // The torso and pelvis have a common pivot, one on each side
        // of the head in the board's list.
        if ((j==1 && index>=r.head) || (j==9 && index<r.head)) continue;
        const auto d=sub(p,r.bind[j]);
        if (dot(d,d)>0.0003f) continue;
        for(int k=0;k<3;++k)
        {
          auto v=r.turn[j].rotate({m[k][0],m[k][1],m[k][2]});
          std::copy_n(v.data(),3,m[k]);
        }
        for (int k=0;k<3;++k) m[3][k]=in.scale*r.joint[j][k];
        return;
      }
    }
  }
};

// A separate inactive copy on the motion painter avoids sharing live data.
inline thread_local Dance dance;
} // namespace christmas
