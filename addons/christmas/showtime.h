#pragma once
#include "dance.h"
#include "sleigh.h"

namespace christmas {

inline void showtime(const Canvas &c,const Dance &d,int gx,int gy,int total=Sleigh::goal)
{
  using C=Canvas;
  const float b=d.beat, ramp=std::clamp(std::min(b,8.f-b)*2.f,0.f,1.f);
  const float wave=std::sin(Dance::pi*b);
  const int cy=58-int(7*wave*wave)-int((1.f-ramp)*106);
  // Faceted star, with a warm rim and alternating highlights.
  const float radius=31.f+4.f*wave*wave;
  for (int layer : {3,1,0})
  {
    for (int j=0;j<10;++j)
    {
      const float a=0.2f*Dance::pi*j+0.15f*wave, z=a+0.2f*Dance::pi;
      const float r=radius+layer, s=0.48f*r;
      const float x0=std::sin(a)*(j%2?s:r), y0=-std::cos(a)*(j%2?s:r);
      const float x1=std::sin(z)*(j%2?r:s), y1=-std::cos(z)*(j%2?r:s);
      const auto col=layer==3?C::wine:layer?C::cream:j%2?C::gold:j%4?C::sun:0xffffe65e;
      for(int y=-39;y<=39;++y) for(int x=-39;x<=39;++x)
        if (x0*y-y0*x>=0 && x*y1-y*x1>=0 && (x1-x0)*(y-y0)>=(y1-y0)*(x-x0))
          c.dot(248+x,cy+y,col);
    }
  }
  c.star(244,cy-5,6,C::snow);
  for (int j=0;j<26;++j)
  {
    const float a=j*2.4f+b*0.8f;
    c.star(248+int((42+j*3)*std::sin(a)),cy+int((29+j)*std::cos(a)),
           1+(j+int(8*b))%4, j%3 ? C::sun : C::mint);
  }
  const float rise=std::min(1.f,b*2);
  if (rise<1) c.gift(gx+int((248-gx)*rise),gy+int((48-gy)*rise),total-1,true,2);
  for(int j=0;j<total;++j)
    c.gift(Sleigh::slot_x(j,18,total),cy+44+int(3*std::sin(j+b*6)),j,j!=total-1 || rise>=1);
  for(int side:{-1,1}) for(int j=0;j<7;++j)
  {
    const float f=std::fmod(j*0.61f+b*0.44f,1.f);
    const int x=248+side*(185+int(24*std::sin(6*f+j))),y=344-int(f*320);
    const auto colour=j%2 ? C::mint : C::gold;
    c.box(x-4,y-2,9,6,C::edge); c.box(x+2,y-14,3,16,C::edge);
    c.box(x-4,y,8,4,colour); c.box(x-2,y-2,7,5,colour); c.box(x+3,y-14,2,14,colour);
    c.box(x+4,y-14,5,4,colour); c.box(x+8,y-12,3,5,colour);
  }
}
} // namespace christmas
