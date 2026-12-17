#pragma once
#include "bonus.h"
#include "rush.h"
#include "tree.h"
#include <cstdio>

namespace christmas {

// Five columns per glyph. Keep everything in the game's HUD coordinates.
struct Marquee : Canvas
{
  void label(int x,int y,const std::string &text,int k,Ink ink) const
  {
    static constexpr uint8_t font[][5]={
      {62,81,73,69,62},{0,66,127,64,0},{98,81,73,73,70},{34,65,73,73,54},{24,20,18,127,16},
      {39,69,69,69,57},{62,73,73,73,50},{1,113,9,5,3},{54,73,73,73,54},{38,73,73,73,62},
      {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},
      {127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{65,65,127,65,65},{32,64,65,63,1},
      {127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},
      {127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
      {63,64,64,64,63},{31,32,64,32,31},{127,32,24,32,127},{99,20,8,20,99},{3,4,120,4,3},
      {97,81,73,69,67},{8,8,62,8,8},{8,8,8,8,8},{0,0,95,0,0}
    };
    x-=int(text.size()*6-1)*k/2;
    for(int outline:{1,0})
    {
      int at=x;
      for(char ch:text)
      {
        int i=ch>='0' && ch<='9' ? ch-'0' : ch>='A' && ch<='Z' ? ch-'A'+10 :
              ch=='+' ? 36 : ch=='-' ? 37 : ch=='!' ? 38 : -1;
        if(i>=0) for(int a=0;a<5;++a) for(int b=0;b<7;++b)
          if(font[i][a]&(1<<b)) box(at+a*k-outline,y+b*k-outline,k+2*outline,k+3*outline,
                                    outline ? edge : b>=5 && ink==sun ? gold : ink);
        at+=6*k;
      }
    }
  }
  void panel(int x,int y,int w,int h,Ink bg) const
  {
    box(x-2,y-2,w+4,h+5,edge);
    box(x,y,w,h,bg);
    box(x,y,w,2,gold);
    box(x,y+h-2,w,2,bronze);
    for(int cx:{x+4,x+w-5}) star(cx,y+1,2);
  }
};

inline std::string digits(int n,int width=1)
{
  char s[24];
  std::snprintf(s,sizeof(s),"%0*d",width,n);
  return s;
}

inline void snowfall(const Canvas &c,int tick)
{
  using C=Canvas;
  for(int i=0;i<95;++i)
  {
    const int x=(i*239+int(9*std::sin(i+tick*0.02f)))%(496+2*c.side)-c.side;
    const int y=(tick*(2+i%4)/3+i*97)%384;
    c.box(x,y,1+i%2,1+i%2,i%3 ? C::snow : C::ice);
  }
}

// A winter postcard in the same pixel grid as the score. The signature
// sits on the native-resolution overlay, independent of the HUD scale.
inline void farewell_card(const Marquee &c,int tick,bool logo)
{
  using C=Canvas;
  const int width=496+2*c.side;
  for(int y=0;y<384;++y)
  {
    const int v=std::max(y-110,0);
    const unsigned sky=0xff081534u + (v/12)*65536u + (v/4)*256u + v/3;
    c.box(-c.side,y,width,1,sky);
  }
  // Layers of pine silhouettes on the horizon.
  for(int layer:{0,1})
  {
    const int base=329+layer*23;
    for(int j=-32;j<=32;++j)
    {
      const int x=248+j*24+layer*11;
      const int h=21+(j*j*7+layer*23)%40;
      for(int y=0;y<h;++y)
      {
        const int w=y/4+3*(y%14)/7;
        c.box(x-w,base-h+y,2*w+1,1,layer ? 0xff0d2c4b : 0xff244e73);
      }
    }
    c.box(-c.side,base,width,384-base,layer?0xff9fcae5:0xff537ead);
  }
  for(int i=0;i<width;++i)
  {
    const int x=i-c.side, y=356+int(6*std::cos((x-248)*0.033f));
    c.box(x,y,1,384-y,0xffe1f6ff);
    c.box(x,y,1,3,C::snow);
  }
  snowfall(c,tick/2);
  for(int side:{-1,1})
  {
    const int x=248+side*181;
    tree([&](int u,int v,uint32_t rgb){c.box(x+5*u-42,249+v*5,5,5,0xff000000u|rgb);});
    c.gift(x-side*32,346,side<0?0:2,true,3);
    c.gift(x-side*61,351,side<0?3:0,true,2);
    c.star(x,256,3+(tick/9)%4,C::cream);
    c.box(248+side*73-38,200,77,1,C::gold);
    c.star(248+side*117,200,3,C::sun);
    for(int i=0;i<4;++i)
      c.star(248+side*(125+28*i),66+((i*73)%112),1+(tick/10+i)%4,i%2?C::sun:C::ice);
  }
  const int sx=-c.side-43+(width+86)*tick/Rush::farewell_ticks;
  c.santa(sx,42+int(6*std::sin(tick*0.045f)),1,tick,0,5,0);
  c.label(248,87,"MERRY",5,C::snow);
  c.label(248,138,"CHRISTMAS!",6,C::crimson);
  c.label(248,135,"CHRISTMAS!",6,C::sun);
  c.label(248,193,"FROM",2,C::ice);
  if(!logo) c.label(248,229,"SNICOLAST",4,C::snow);
}

inline void rush_hud(const Canvas &canvas,const Sleigh &s)
{
  const Marquee c{canvas};
  using C=Canvas;
  const auto &g=rush;
  const int side=std::min(160,c.side);
  if(g.mode==Rush::Farewell)
  {
    farewell_card(c,g.phase,g.logo_shown);
    return;
  }
  snowfall(c,g.tick);
  if(g.mode==Rush::Ready)
  {
    c.panel(67,60,362,111,C::wine);
    c.label(248,76,"CHRISTMAS",5,C::snow);
    c.label(248,123,"RUSH",5,C::sun);
    for(int dir:{-1,1}) c.gift(248+dir*123,143,dir+1,true,3);
    c.label(248,187,"HIT THE GANG FOR POINTS",2,C::snow);
    c.label(248,209,"EACH ESCAPE -"+digits(Rush::escape_seconds)+" SEC",2,C::rose);
    c.label(248,231,"FILL THE GIFTS FOR +20 SEC",2,C::sun);
    c.label(248,281,"SHOOT TO START",3,g.tick%64<40 ? C::mint : C::snow);
    c.label(248,350,"HI SCORE "+digits(g.records.rows[0].score,7),2,C::sun);
    return;
  }
  if(g.mode==Rush::Initials || g.mode==Rush::Ranking)
  {
    c.panel(67,29,362,305,0xff11213c);
    c.label(248,43,"TIME UP",4,C::sun);
    c.label(248,85,"SCORE "+digits(g.score,7)+"   DANCES "+digits(g.cleared),2,C::snow);
    c.label(248,117,"TOP FIVE",2,C::mint);
    for(int i=0;i<5;++i)
    {
      const auto &e=g.records.rows[i];
      auto ink=i==g.records.rank ? C::sun : C::ice;
      int y=143+21*i;
      if(i==g.records.rank) c.box(102,y-3,292,20,C::wine);
      c.label(129,y,digits(i+1),2,ink);
      c.label(194,y,e.name,2,ink);
      c.label(309,y,digits(e.score,7),2,ink);
    }
    if(g.mode==Rush::Initials)
    {
      c.label(248,254,"ENTER INITIALS",1,C::snow);
      for(int i=0;i<3;++i)
      {
        int x=153+45*i;
        c.box(x-19,267,39,54,g.cursor==i ? C::green : C::dark);
        c.label(x,284,g.records.rows[g.records.rank].name.substr(i,1),3,C::snow);
        for(int j=0;j<5;++j) for(int dir:{-1,1}) c.box(x-j,294+dir*(21-j),2*j+1,1,C::sun);
      }
      c.panel(269,275,72,38,C::crimson); c.label(305,284,"OK",3,C::sun);
      c.label(248,353,"TYPE OR SHOOT LETTERS THEN OK",2,C::snow);
    }
    else
    {
      c.label(248,279,"SHOOT TO RETRY",3,C::mint);
      if(!g.records.saved) c.label(248,352,"SCORE NOT SAVED",2,C::rose);
    }
    return;
  }
  const int left=67-side,right=429+side;
  c.panel(left-58,8,116,35,C::dark);
  c.label(left,14,"SCORE",1,C::mint);
  c.label(left,24,digits(g.score,7),2,C::sun);
  const bool lost=g.loss_left>0;
  const int elapsed=Rush::loss_ticks-g.loss_left;
  const int shake=elapsed<12 ? (elapsed%4<2 ? 2 : -2) : 0;
  c.panel(right-57+shake,8,114,35,elapsed<15 ? C::red : C::wine);
  c.label(right-29+shake,19,"TIME",2,C::cream);
  c.label(right+25+shake,15,digits((g.time+59)/60,2),3,
          lost ? C::snow : g.time<=600 && g.tick%30<15 ? C::rose : C::sun);
  if(lost)
  {
    const int cx=right-105+shake;
    c.panel(cx-41,8,82,35,elapsed<12 ? C::snow : C::crimson);
    const bool compact=g.loss_seconds>=10;
    c.label(cx-19,compact ? 19 : 15,"-"+digits(g.loss_seconds),compact ? 2 : 3,
            elapsed<12 ? C::red : C::snow);
    c.label(cx+19,19,"SEC",2,C::sun);
  }
  if(g.mode==Rush::Party)
  {
    showtime(c,dance,s.from_x,s.from_y,s.target);
    c.label(248,115,"CHECKPOINT",3,C::sun);
    c.label(248,355,"+20 SEC",3,C::mint);
    return;
  }
  for(const auto &a:g.actors) if(a.fall)
  {
    const int x=int(a.x),y=int(a.y-0.15f*a.size);
    const float t=a.fall/32.f;
    for(int i=0;i<20;++i)
    {
      const float angle=i*2.4f, r=(42+i%5*10)*t;
      c.box(x+int(r*std::cos(angle)),y+int(r*std::sin(angle)+50*t*t),3,4,C::wraps[i%5]);
    }
    c.label(x,y-int(t*46),"+"+digits(a.points),2,C::sun);
  }
  for(const auto &e:g.escapes) if(e.left)
  {
    const int x=std::clamp(e.x,38-c.side,457+c.side);
    c.label(x,e.y-12-(Rush::notice_ticks-e.left),"-"+digits(Rush::escape_seconds),3,
            e.left>Rush::notice_ticks-8 ? C::snow : C::rose);
  }
  if(g.flash) c.star(g.last_x,g.last_y,g.flash*2,g.hit?C::sun:C::snow);
  s.draw(c);
  c.label(left,360,"ROUND "+digits(g.cleared+1,2),2,C::ice);
  if(g.combo>=2) c.label(right,360,"COMBO X"+digits(g.combo),2,C::sun);
}
} // namespace christmas
