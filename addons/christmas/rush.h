#pragma once
#include "sleigh.h"
#include <filesystem>
#include <fstream>
#include <string>

namespace christmas {

struct Records
{
  struct Entry { std::string name="---"; int score=0, stage=0; };
  std::array<Entry,5> rows{};
  std::filesystem::path path;
  int rank=-1;
  bool saved=true;
  void load(const std::filesystem::path &file)
  {
    path=file;
    std::ifstream in(path);
    int previous=99999999;
    for (auto &r:rows)
    {
      Entry e;
      if (!(in>>e.name>>e.score>>e.stage) || e.name.size()!=3 ||
          e.name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ")!=std::string::npos ||
          e.score<1 || e.score>previous || e.stage<0 || e.stage>9999) break;
      previous=e.score;
      r=e;
    }
  }
  bool insert(int points,int cleared)
  {
    rank=-1;
    for(int i=0;i<5;++i) if(points>rows[i].score)
    {
      for(int j=4;j>i;--j) rows[j]=rows[j-1];
      rows[i]={"AAA",points,cleared};
      rank=i;
      return true;
    }
    return false;
  }
  void save()
  {
    saved=false;
    auto tmp=path;
    tmp+=".tmp";
    std::ofstream out(tmp);
    for(const auto &e:rows) if(e.score) out<<e.name<<" "<<e.score<<" "<<e.stage<<"\n";
    out.close();
    if(!out) return;
    std::error_code error;
    std::filesystem::rename(tmp,path,error);
    saved=!error;
  }
};

struct Rush
{
  enum Mode { Off, Ready, Play, Party, Initials, Ranking, Farewell };
  Mode mode=Off;
  bool sign_off=false, logo_shown=false;
  static constexpr int hz=60, extension=20, party_ticks=192;
  static constexpr int farewell_seconds=6, farewell_ticks=farewell_seconds*hz;
  static constexpr int escape_seconds=2, notice_ticks=42;
  static constexpr int loss_ticks=72, pulse_ticks=19;
  int loss_left=0, loss_seconds=0, damage_fx=-1;
  float shot_x=0, shot_y=0;
  struct Escape { int x=0, y=0, left=0; };
  std::array<Escape,6> escapes{};
  int time=0, tick=0, phase=0, score=0, cleared=0, combo=0, next=0, cursor=0;
  int flash=0, fx=-1, last_x=0, last_y=0;
  bool hit=false;
  bool down[2]{};
  Records records;
  struct Actor
  {
    int lane=-1, age=0, life=0, dir=1, fall=0, points=0;
    bool shades=false;
    float x=0, y=0, size=0;
    // Project the opening street onto its ground plane. The original
    // camera is held here, so the same lens works for all aspect ratios.
    static constexpr float lens=811.38f, horizon=208.f;
    struct Mark { float x, z; };
    static Mark ground(float u,float depth) { return {(u-248.f)*depth/lens,depth}; }
    static Mark mix(Mark a,Mark b,float t) { return {a.x+(b.x-a.x)*t,a.z+(b.z-a.z)*t}; }
    static float project(Mark p) { return 248.f+lens*p.x/p.z; }
    static float smooth(float t)
    {
      t=std::clamp(t,0.f,1.f);
      return t*t*(3.f-2.f*t);
    }
    Mark origin{}, turn{}, stop{};
    int entrance=0;
    float yaw=0, run=0, stride=0, duck=0, feet=0;
    int margin=0;
    bool exposed=false;
    bool alive() const { return lane>=0 && !fall; }

    // Lateral entries extend past the actual display edge. Other routes
    // start behind the newspaper box, the shop corner or the parked car.
    // Marks use the opening wave's projected X and camera-space distance.
    void route(int wide,float destination,float depth)
    {
      margin=wide;
      stop=ground(destination,depth);
      const float left=-float(wide), right=496.f+wide;
      switch(lane)
      {
        case 0: origin=ground(left-51,15.84f); turn=ground(left+57,15.3f); break;
        case 1: origin=ground(right+56,14.54f); turn=ground(right-49,14.2f); break;
        case 2: origin=ground(41.4f,32.1f); turn=ground(105,28.5f); break;
        case 3: origin=ground(347.3f,37.7f); turn=ground(303,36.0f); break;
        case 4: origin=ground(left-42,23.5f); turn=ground(77,21.5f); break;
        default: origin=ground(449,30.5f); turn=ground(331,29.6f); break;
      }
      dir=turn.x>origin.x ? 1 : -1;
      entrance=lane<2 ? 20 : lane==4 ? 30+std::min(34,wide/6) : 40;
      age=-entrance;
      move();
    }
    void move()
    {
      // Run around cover first, then brake and turn towards the player.
      // Negative ages are a free approach, outside the ring countdown.
      const float intro=std::min(1.f,1.f+float(age)/entrance);
      const float travel=std::clamp(float(age)/std::min(life*0.64f,98.f),0.f,1.f);
      const float brake=travel<0.6f ? travel*1.25f : 1.f-1.5625f*(1-travel)*(1-travel);
      const Mark p=age<0 ? mix(origin,turn,intro) : mix(turn,stop,brake);
      run=1.f-smooth((travel-0.60f)/0.4f);
      const float from=std::atan2(origin.x-turn.x,origin.z-turn.z);
      const float to=std::atan2(turn.x-stop.x,turn.z-stop.z);
      const float facing=std::atan2(p.x,p.z);
      const float bend=smooth((age+10)/22.f);
      yaw=facing+(from+(to-from)*bend-facing)*run;
      stride=0.27f*(age+entrance)+lane*1.3f;
      x=project(p);
      size=lens/p.z;
      const bool cover=lane==2 || lane==3 || lane==5;
      duck=cover ? 1.f-smooth((intro-0.16f)*1.7f) : 0.f;
      const float curb=lane==2 || lane==3 ? 0.18f*(1.f-smooth(travel*2)) : 0.f;
      feet=horizon+(1.47f-curb)*size;
      const float bounce=0.065f*run*std::abs(std::sin(stride));
      y=feet-size*(1.05f-0.075f*run+bounce-0.54f*duck);
      exposed=x>=-margin && x<496+margin && !blocked(x,y);
    }
    // Projected edges of the opening props, in board pixels. Test the
    // actual shot, not the waist, so a head above cover is fair game.
    bool blocked(float px,float py) const
    {
      if(age>=0) return false;
      if(lane==2) return size<lens/30.2f && px>=33 && px<=52 && py>=219;
      if(lane==3) return px>=339;
      if(lane==5) return px>=362 && py>=(px<397 ? 229 : 213);
      return false;
    }
    bool contains(float px,float py) const
    {
      if(px < -margin || px>=496+margin || blocked(px,py) || py>feet) return false;
      const float dx=std::abs(px-x)/size, dy=(py-y)/size;
      const float head=std::abs(px-x+std::sin(yaw)*size*(0.095f*run+0.16f*duck))/size;
      return (dy>=-0.74f && dy< -0.30f && head<0.20f) ||
             (dy>=-0.30f && dy<0.28f && dx<0.36f) ||
             (dy>=0.28f && dy<=1.05f && dx<0.27f);
    }
  };
  int last_route=-1;
  std::array<Actor,5> actors{};
  bool active() const { return mode!=Off; }
  int living() const
  {
    return int(std::count_if(actors.begin(),actors.end(),[](const Actor &a){return a.alive();}));
  }
  void spawn(Sleigh &s,int wide)
  {
    bool busy[6]{};
    int free=-1;
    for(int i=0;i<5;++i)
      if(actors[i].lane>=0) busy[actors[i].lane]=true;
      else free=i;
    if(free<0) return;
    // Avoid immediate repeats and give each runner space to stop. The
    // opening points stay fixed, but their destination and depth vary.
    int options[6]{},count=0;
    for(int k=0;k<6;++k) if(!busy[k] && k!=last_route) options[count++]=k;
    const int lane=count ? options[s.roll(count)] : last_route;
    last_route=lane;
    auto &a=actors[free];
    a.lane=lane;
    a.life=154+s.roll(53)-std::min(84,cleared*12);
    a.shades=s.roll(2)!=0;
    const float margin=float(std::min(wide,145));
    const float depth=(lane<2 ? 8.6f : lane==4 ? 11.f : 14.f)+s.roll(36)*0.1f;
    const float width=lane<2 ? 0.38f : 0.48f;
    float destination=248.f, best=-1;
    for(int i=0;i<12;++i)
    {
      float u=60.f-margin+(376.f+2*margin)*width*s.roll(101)/100.f;
      if(lane%2) u=496.f-u;
      float gap=105.f;
      for(const auto &other:actors) if(&a!=&other && other.alive())
        gap=std::min(gap,std::abs(u-Actor::project(other.stop)));
      if(gap>best) { destination=u; best=gap; }
    }
    a.route(wide,destination,depth);
  }
  void start(Sleigh &s,int wide)
  {
    actors={};
    escapes={};
    loss_left=loss_seconds=0;
    damage_fx=-1;
    records.rank=-1;
    time=60*hz;
    score=cleared=combo=phase=flash=0;
    mode=Play;
    s.rush=0;
    s.target=2;
    s.encore();
    s.wait=2*hz;
    spawn(s,wide);
    next=35;
  }
  void enter(Sleigh &s,int wide)
  {
    if(mode==Ready || (mode==Ranking && phase>25)) start(s,wide);
    else if(mode==Initials) { records.save(); mode=Ranking; phase=0; }
  }
  void letter(char ch)
  {
    if(mode!=Initials) return;
    records.rows[records.rank].name[cursor]=ch;
    cursor=(cursor+1)%3;
  }
  void cycle(int i,int dir)
  {
    if(mode!=Initials || i<0 || i>2) return;
    cursor=i;
    auto &ch=records.rows[records.rank].name[i];
    ch=char('A'+(ch-'A'+26+dir)%26);
  }
  void press(Sleigh &s,int player,bool held,bool on,float x,float y,int wide)
  {
    const bool edge=held && !down[player];
    down[player]=held;
    if(mode==Play) s.press(player,held,on,x,y);
    if(!edge || !on) return;
    if(mode==Initials)
    {
      if(y>=263 && y<=322)
      {
        for(int i=0;i<3;++i) if(std::abs(x-(153+45*i))<=21) cycle(i,y<294?1:-1);
        if(x>=265 && x<345) enter(s,wide);
      }
      return;
    }
    if(mode!=Play) { enter(s,wide); return; }
    last_x=int(x); last_y=int(y); flash=6;
    fx=0;
    hit=s.claimed[player];
    if(hit)
    {
      if(s.gifts==s.target)
      {
        mode=Party; phase=0;
        escapes={};
        loss_left=loss_seconds=0;
        damage_fx=-1;
        time+=extension*hz;
        ++cleared;
        score+=1000;
        for(auto &a:actors) if(a.fall) a={};
      }
      return;
    }
    Actor *best=nullptr;
    for(auto &a:actors)
      if(a.alive() && a.contains(x,y) && (!best || a.size>best->size)) best=&a;
    if(!best) { combo=0; return; }
    hit=true;
    combo=std::min(combo+1,5);
    best->points=(y<best->y-0.30f*best->size ? 200 : 100)*combo;
    score+=best->points;
    best->fall=1;
  }
  void step(Sleigh &s,int wide)
  {
    ++tick; ++phase;
    if(flash) --flash;
    if(mode==Party)
    {
      if(phase>=party_ticks)
      {
        mode=Play; phase=0;
        s.rush=cleared;
        s.target=cleared==1 ? 2+s.roll(2) : cleared<4 ? 3+s.roll(2) : 4;
        s.encore();
        s.wait=2*hz+s.roll(90);
        for(int p:{0,1}) s.held[p]=down[p];
      }
      return;
    }
    if(mode!=Play) return;
    for(auto &e:escapes) if(e.left) --e.left;
    if(loss_left) --loss_left;
    --time;
    for(auto &a:actors) if(a.lane>=0)
    {
      if(a.fall) { if(++a.fall>=32) a={}; }
      // The red ring is a warning. A hit on its last tick still counts.
      else if(++a.age>=a.life)
      {
        escapes[a.lane]={int(a.x),int(a.y-0.15f*a.size),notice_ticks};
        // Combine closely spaced shots so a double hit reads as -4.
        if(loss_left<=loss_ticks-hz/2) loss_seconds=0;
        loss_seconds+=escape_seconds;
        loss_left=loss_ticks;
        shot_x=a.x-0.17f*a.size;
        shot_y=a.y-0.22f*a.size;
        damage_fx=0;
        time-=escape_seconds*hz;
        combo=0;
        a={};
      }
      else a.move();
    }
    if(time<=0)
    {
      time=0;
      mode=records.insert(score,cleared)?Initials:Ranking;
      phase=cursor=0;
      s.sounds.stop();
      return;
    }
    s.advance(wide,1,false);
    if(--next<=0 && living()<std::min(5,3+cleared))
    {
      spawn(s,wide);
      next=std::max(17,45-5*cleared)+s.roll(24);
    }
  }
  void sound(std::vector<int16_t> &audio,float gain)
  {
    // Keep the incoming shot separate from the player's trigger and bells.
    for(size_t i=0;damage_fx>=0 && i+1<audio.size();i+=2)
    {
      const float t=float(damage_fx++)/Score::rate;
      const uint32_t bits=uint32_t(damage_fx)*747796405u;
      const float crack=float(((bits^(bits>>16))*2246822519u)>>16)/32768.f-1.f;
      const float impact=crack*std::exp(-56*t)+Score::wave(148*t-148*t*t)*std::exp(-17*t);
      const float tone=Score::wave(532*t-560*t*t)*std::min(1.f,t*110.f)*std::exp(-9*t);
      const float v=gain*(11300.f*impact+8300.f*tone);
      for(int k:{0,1}) audio[i+k]=int16_t(std::clamp(audio[i+k]+v,-32768.f,32767.f));
      if(damage_fx>=Score::rate/3) damage_fx=-1;
    }
    for(size_t i=0;fx>=0 && i+1<audio.size();i+=2)
    {
      const float t=float(fx++)/Score::rate;
      const float noise=float((uint32_t(fx)*2654435761u)>>16)/32768.f-1.f;
      const float ping=hit ? Score::wave((970+combo*86)*t)*std::exp(-24*t) : 0.f;
      const float v=gain*(12500*noise*std::exp(-75*t)+7400*ping);
      for(int k:{0,1}) audio[i+k]=int16_t(std::clamp(audio[i+k]+v,-32768.f,32767.f));
      if(fx>=Score::rate/6) fx=-1;
    }
  }
};
inline thread_local Rush rush;
} // namespace christmas
