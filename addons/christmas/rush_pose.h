#pragma once
#include "street_motion.h"

namespace christmas {

// The renderer and hit tests share the same articulated street pose.
struct RushPose
{
  enum Zone { Miss, Head, Chest, ArmL, ArmR, LegL, LegR, Belly, ForearmL, ForearmR };
  // Sphere order in the File 1 skeleton. Group only volumes that have
  // the same response in the standing and crouching tables.
  static constexpr Zone areas[]={Belly,Chest,Head,ArmL,ArmL,ForearmL,ForearmL,
      ArmR,ArmR,ForearmR,ForearmR,LegL,LegL,LegL,LegL,LegL,LegR,LegR,LegR,LegR,LegR};
  StreetMotion::Action action{};
  int first_clip=0, landing=0;
  static constexpr int window=21, limit=3;
  int fall=0, hits=0, hat_age=0;
  Point hat_origin{};
  Zone zone=Miss;
  int settle() const { return hits==limit ? 9 : window; }
  bool follow_up() const { return hits && hits<limit && fall<=window; }
  float collapse() const { return std::max(0,fall-settle())/24.f; }

  // Carry the previous recoil into the next hit, even on a rapid double tap.
  struct Kick { float back=0, lean=0, neck=0, arm=0, leg=0; };
  Kick previous{}, impulse{};
  Kick recoil() const
  {
    const float age=float(fall-1);
    const float blend=std::clamp(age/4.f,0.f,1.f);
    const float kick=blend*(1.0f-0.66f*std::clamp((age-5.f)/16.f,0.f,1.f));
    return {previous.back*(1-blend)+kick*impulse.back,
            previous.lean*(1-blend)+kick*impulse.lean,
            previous.neck*(1-blend)+kick*impulse.neck,
            previous.arm*(1-blend)+kick*impulse.arm,
            previous.leg*(1-blend)+kick*impulse.leg};
  }
  void select_motion(bool low,float side)
  {
    using M=StreetMotion;
    const int bit=int(std::find(std::begin(areas),std::end(areas),zone)-std::begin(areas));
    const bool arm=zone==ArmL || zone==ArmR || zone==ForearmL || zone==ForearmR;
    const bool right=zone==ArmR || zone==ForearmR;
    const auto unused=[&](int id){ return id && id!=action.id && id!=first_clip; };
    // Follow the street tables until a response is absent or would replay
    // the first hit. Rush also varies the final blow by the last hit zone.
    M::Action next{};
    if(hits<limit) next=street_motion.response[hits-1][low][bit];
    if(!unused(next.id))
    {
      if(arm && hits<limit && unused(M::Flinch)) next={M::Flinch,right};
      else if(zone==LegL && unused(M::LeftFall)) next={M::LeftFall};
      else if(zone==LegR && unused(M::RightFall)) next={M::RightFall};
      else if((zone==Belly || zone==LegL || zone==LegR) && unused(M::Drop)) next={M::Drop};
      else if(zone==Head && unused(M::HeadFall)) next={M::HeadFall};
      else if(arm && unused(M::ShoulderFall)) next={M::ShoulderFall,!right};
      else if(arm && unused(M::Back)) next={M::Back,right};
      else if(hits<limit && unused(M::ChestFall)) next={M::ChestFall};
      else if(unused(M::Twist)) next={M::Twist};
      else if(unused(M::Back)) next={M::Back};
      else next={M::Drop};
    }
    if(next.id==M::HeadFall || next.id==M::Twist || next.id==M::Drop)
      next.mirror=side<0;
    action=next;
    if(hits==1) first_clip=action.id;
    landing=street_motion.clips[action.id].lands ? action.id :
            zone==LegL ? M::LeftFall : zone==LegR ? M::RightFall :
            zone==ArmL || zone==ArmR ? M::ShoulderFall :
            zone==ForearmR ? M::ChestFall :
            zone==Belly ? M::Drop : M::Back;
  }

  void strike(Zone where,float side,float waist=1.05f)
  {
    if(where==Miss || hits>=limit) return;
    previous=recoil();
    zone=where;
    ++hits;
    fall=1;
    if(street_motion.ready)
    {
      select_motion(before_hit.joint[0][1]+waist<0.83f,side);
      return;
    }
    switch(where)
    {
      case Head: impulse={0.58f,0.16f*side,1.12f,0,0}; break;
      case ArmL: case ArmR:
        impulse={0.23f,where==ArmL ? -0.56f : 0.56f,0.25f,where==ArmL ? -1.f : 1.f,0}; break;
      case LegL: case LegR:
        impulse={-0.58f,where==LegL ? 0.35f : -0.35f,-0.38f,0,where==LegL ? -1.f : 1.f}; break;
      default: impulse={-0.82f,0.38f*side,-0.57f,0,0}; break;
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

  template<class Actor>
  static Dance::Rig stride(const Actor &a)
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
    const auto k=a.recoil();
    const float buckle=std::abs(k.leg);
    if(a.hits)
    {
      const float pitch=k.back-0.24f*run-0.46f*squat;
      // Rotate about the waist, keeping the shoulder and neck sockets attached.
      r.turn[1]=Dance::Turn::aim({0,1,0},{-k.lean,std::cos(pitch),std::sin(pitch)},1.f);
      r.turn[2]=Dance::Turn(k.neck,{1,0,0});
      r.joint[1][1]=r.joint[9][1]=-0.26f*buckle;
      r.joint[1][0]=r.joint[9][0]=-0.09f*k.leg;
    }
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
      if(buckle>0)
      {
        attach(9,leg);
        const float knee=side*k.leg>0 ? 1.32f : 0.77f;
        r.turn[leg]=pitch(0.28f*run+0.72f*swing+1.02f*squat+knee*buckle);
        r.turn[leg+1]=pitch(-0.54f*run+0.58f*swing-1.12f*squat-1.05f*buckle);
      }
      attach(leg,leg+1); attach(leg+1,leg+2);
      attach(1,arm);
      const float raise=arm==3 ? 1.48f : 0.81f;
      r.turn[arm]=pitch(raise*aim-0.65f*swing);
      const float fling=std::max(0.f,side*k.arm);
      const float spread=std::max(0.f,k.back)*0.84f+0.32f*std::abs(k.lean);
      const float reach=std::min(1.f,fling+spread);
      if(reach>0)
      {
        const auto start=r.turn[arm].rotate({0,-1,0});
        r.turn[arm]=Dance::Turn::aim({0,-1,0},
            {side*reach,start[1]*(1-reach)+fling*0.73f,start[2]*(1-reach)+0.42f*reach},1.f);
      }
      attach(arm,arm+1);
      r.turn[arm+1]=Dance::Turn::aim({0,-1,0},
          {side*(arm==3 ? -0.25f : -0.95f)*aim,0.12f*aim-0.45f*swing,-1.f},1.f);
      r.turn[arm+2]=arm==3 ? pitch(1.49f-0.3f*swing) : r.turn[arm+1];
      if(reach>0)
        r.turn[arm+1]=r.turn[arm+2]=Dance::Turn::aim({0,-1,0},
            {side*(reach-(1-reach)*aim*(arm==3 ? 0.25f : 0.95f)),
             0.12f*aim-0.45f*swing+1.1f*reach,-1.f+1.4f*reach},1.f);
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

  static StreetFrame articulate(const Dance::Rig &r)
  {
    StreetFrame frame;
    frame.joint=r.joint;
    for(int j=1;j<16;++j) for(int k=0;k<3;++k)
      frame.axis[j][k]=r.turn[j].rotate(axis(j,k));
    return frame;
  }
  StreetFrame before_hit{};
  template<class Actor>
  static StreetFrame sample(const Actor &a)
  {
    if(!street_motion.ready) return articulate(stride(a));
    using M=StreetMotion;
    const auto &clips=street_motion.clips;
    const float waist=(a.feet-a.y)/a.size;
    // Routes own forward travel. Preserve the original vertical motion
    // and let impacts move the actor relative to the point of contact.
    auto place=[&](StreetFrame f,bool on_route) {
      const auto root=f.joint[0];
      for(auto &p:f.joint)
      {
        p[1]-=waist;
        if(on_route) {p[0]-=root[0];p[2]-=root[2];p[1]-=a.duck*0.54f;}
      }
      return f;
    };
    if(!a.hits)
    {
      const auto &run=clips[M::Run].frames;
      const int index=(a.entrance+a.age+a.lane*5)%int(run.size());
      return place(StreetFrame::blend(clips[M::High].frames[0],run[index],a.run),true);
    }
    const auto &clip=clips[a.action.id];
    const auto &frames=a.action.mirror ? clip.mirrored : clip.frames;
    const int age=a.fall-1;
    auto at=[](const auto &sequence,float frame) {
      const size_t lo=size_t(frame),hi=std::min(lo+1,sequence.size()-1);
      return StreetFrame::blend(sequence[lo],sequence[hi],frame-lo);
    };
    // A full takedown plays through in one pass. Never stand the target
    // up again to start a second fall at the end of the combo window.
    if(clip.lands)
    {
      const float t=std::min(1.f,float(age)/(a.settle()+23));
      return StreetFrame::blend(a.before_hit,place(at(frames,t*(frames.size()-1)),false),age/4.f);
    }
    const int last=a.settle()-1;
    auto flinch=place(frames[std::min(age,last)],false);
    if(age<=last) return StreetFrame::blend(a.before_hit,flinch,age/4.f);
    const auto &end=clips[a.landing];
    const auto &finish=a.landing==M::ShoulderFall && a.zone==ArmL ? end.mirrored : end.frames;
    // Join an already moving fall at the corresponding point in time.
    // Shoulder falls start low and already moving, so keep the wind-up.
    const int start=a.landing==M::ShoulderFall ? last : 0;
    const float t=std::min(1.f,float(age-start)/(last+24-start));
    return StreetFrame::blend(flinch,place(at(finish,t*(finish.size()-1)),false),(age-last)/7.f);
  }

  // Project the same joint chain as the GPU. Test body regions
  // against the shot in board pixels, including a small aiming allowance.
  template<class Actor>
  static Zone locate(const Actor &a,float px,float py)
  {
    const auto rig=a.rig();
    const Dance::Turn yaw(a.yaw,{0,1,0});
    const float depth=a.lens/a.size;
    auto project=[&](Point v) {
      auto p=yaw.rotate(v);
      const float f=depth/(depth+p[2]);
      return Point{248.f+(a.x-248.f+p[0]*a.size)*f,
                   192.f+(a.y-192.f-p[1]*a.size)*f,0};
    };
    if(street_motion.ready)
    {
      Zone nearest=Miss;
      float best=1.f;
      for(int i=0;i<21;++i)
      {
        const auto &v=street_motion.spheres[i];
        const auto centre=Dance::add(rig.joint[v.joint],StreetFrame::rotate(rig.axis[v.joint],v.centre));
        const auto p=project(centre);
        const float radius=v.radius*a.lens/(depth+yaw.rotate(centre)[2]);
        const float d=std::hypot(px-p[0],py-p[1])/radius;
        if(d<best) { nearest=areas[i]; best=d; }
      }
      if(nearest!=Miss) return nearest;
    }
    // Keep Rush's aiming allowance at the silhouette and between spheres.
    auto distance=[&](Point u,Point v) {
      const auto d=Dance::sub(v,u), q=Dance::sub({px,py,0},u);
      const float t=std::clamp(Dance::dot(q,d)/std::max(0.001f,Dance::dot(d,d)),0.f,1.f);
      return std::hypot(q[0]-t*d[0],q[1]-t*d[1])/a.size;
    };
    const auto neck=project(rig.joint[2]);
    const auto skull=project(Dance::add(rig.joint[2],StreetFrame::rotate(rig.axis[2],{0,0,-0.16f})));
    if(distance(neck,skull)<0.185f && (a.hits || py<a.y-0.30f*a.size)) return Head;
    const auto waist=project(rig.joint[1]);
    const float torso=distance(waist,neck);
    if(torso<0.17f || distance(waist,project(Dance::add(rig.joint[1],{0,-0.16f,0})))<0.15f) return Chest;
    Zone result=Miss;
    float best=1.f;
    for(int j:{3,6,10,13})
    {
      const auto u=project(rig.joint[j]),v=project(rig.joint[j+1]),w=project(rig.joint[j+2]);
      const float r=std::min(distance(u,v),distance(v,w))/(j<10 ? 0.14f : 0.155f);
      if(r<best) { best=r; result=j==3 ? ArmL : j==6 ? ArmR : j==10 ? LegL : LegR; }
    }
    if(result!=Miss) return result;
    return torso<0.245f ? Chest : Miss;
  }
};
} // namespace christmas
