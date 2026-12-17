#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace christmas {

// Original pixel art in the game's 496 x 384 coordinate system. All drawing
// is clipped, including the side margins of wide and ultra-wide pictures.
struct Canvas
{
  uint32_t *pixels, *refs;
  int stride, side;
  using Ink = uint32_t;
  static constexpr Ink edge=0xff231529, wine=0xff751832, crimson=0xffbc1631, red=0xfffa3442,
    rose=0xffff7370, cream=0xfffff8d8, ice=0xffb3ddec, shade=0xff6889ab, snow=0xffffffff,
    bronze=0xffa74410, gold=0xffffae22, sun=0xffffea66, dark=0xff075144, green=0xff0b9b60,
    mint=0xff62f69d, skin=0xffffb779, blush=0xffea7250, plum=0xff783eb2;
  static constexpr Ink wraps[5] = {red, green, 0xff2fa3ed, plum, gold};

  void dot(int x, int y, Ink c) const
  {
    if (x < -side || x >= 496 + side || unsigned(y) >= 384u) return;
    const int k = y*stride + x;
    pixels[k] = c;
    if (refs) refs[k] = 0;
  }

  void box(int x, int y, int w, int h, Ink col) const
  {
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) dot(x+i,y+j,col);
  }

  void star(int x, int y, int n, Ink c = sun) const
  {
    box(x-n, y, n*2+1, 1, c);
    box(x, y-n, 1, 2*n+1, c);
    if (n >= 3) box(x-1,y-1,3,3,cream);
    dot(x,y,snow);
  }

  void gift(int x, int y, int index, bool filled, int k = 1) const
  {
    auto r = [&](int a,int b,int w,int h,Ink c){ box(x+a*k,y+b*k,w*k,h*k,c); };
    const Ink body = filled ? wraps[index] : 0xff35425c;
    const Ink ribbon = filled ? (index == 4 ? red : sun) : 0xff7f9baf;
    r(-5,-3,11,9,edge); r(-6,-4,13,5,edge);
    r(-4,-7,4,3,edge); r(1,-7,4,3,edge);
    r(-3,-6,2,2,ribbon); r(2,-6,2,2,ribbon); r(-1,-5,3,2,ribbon);
    r(-4,1,9,4,body); r(-5,-3,11,3,body);
    r(-1,-3,3,8,ribbon);
    if (filled)
    {
      r(-5,-3,5,1,cream); r(-4,1,1,3,cream); r(-1,-3,1,7,snow);
      r(3,1,2,4, index == 1 ? dark : wine); r(-1,0,3,1,bronze);
    }
  }

  // Sleigh in profile, with a waving mitten, a full sack, brass runners
  // and one light per required hit. Mirror the drawing, never the HUD.
  void santa(int x, int y, int d, int age, int hits, int required, int flash) const
  {
    auto r = [&](int a,int b,int w,int h,Ink c){
      box(x + (d > 0 ? a : -a-w+1), y+b, w,h,c);
    };
    auto oval = [&](int cx,int cy,int rx,int ry,Ink col){
      for(int j=-ry;j<=ry;++j)
      {
        const int n = int(rx*std::sqrt(std::max(0.f,1.f-float(j*j)/((ry+0.4f)*(ry+0.4f))))+0.3f);
        r(cx-n,cy+j,2*n+1,1,col);
      }
    };
    for(int j=0; j<17; ++j)
    {
      const int t = (age*(1+j%2) + j*11)%55;
      const int py = y+9 + int(5*std::sin(0.11f*(age-t))) + (j*17%13)-6;
      star(x-d*(25+t),py, t<28 && j%4==0 ? 2 : t<43 ? 1 : 0, j%2 ? gold : ice);
    }
    // Golden rails
    r(-22,11,6,7,edge); r(13,11,6,7,edge); r(-21,12,4,5,bronze); r(14,12,4,5,bronze);
    r(-21,13,2,4,gold); r(14,13,2,4,gold);
    r(-31,16,56,5,edge); r(23,14,6,5,edge); r(27,10,4,7,edge);
    r(-30,17,56,3,bronze); r(-30,17,56,1,sun); r(-29,18,55,1,gold);
    r(24,15,4,3,gold); r(28,11,2,5,sun);
    // Green velvet sack and parcels
    oval(-18,-3,13,12,edge); oval(-18,-3,12,11,dark); oval(-16,-5,9,9,green);
    r(-24,-18,10,6,edge); r(-23,-17,8,5,mint); r(-23,-14,10,2,gold);
    gift(x-d*25,y-7,4,true);
    gift(x-d*14,y-10,2,true);
    // Coat, arm and glove
    oval(1,0,15,13,edge); oval(1,0,14,12,wine); oval(4,-1,11,10,red);
    r(10,-5,9,10,edge); r(12,-4,7,7,crimson);
    const int wave = (age/9)%2;
    r(15,-11+wave*3,8,11,edge); r(16,-9+wave*3,6,8,red);
    r(15,-10+wave*3,9,4,snow);
    oval(19+wave*2,-14+wave*3,4,5,edge); oval(19+wave*2,-14+wave*3,3,4,green);
    r(17+wave*2,-17+wave*3,3,2,mint); r(14+wave*2,-14+wave*3,3,3,dark);
    // White beard, face, brows, eye and nose
    oval(2,-10,11,12,edge); oval(2,-10,10,11,ice); oval(3,-10,9,10,snow);
    oval(4,-13,8,6,skin); r(0,-11,4,3,blush); r(2,-15,5,2,cream);
    r(5,-13,2,3,edge); r(10,-14,2,3,edge);
    oval(11,-10,3,2,blush); r(10,-11,3,1,skin);
    oval(5,-6,4,3,wine); r(4,-5,4,1,rose);
    oval(2,-8,5,2,snow); oval(10,-7,3,2,cream);
    r(-5,-6,3,4,ice); r(-2,-3,4,3,snow); r(1,-1,5,3,cream);
    // Red cap, folded point, bobble
    r(-10,-20,23,5,edge); r(-8,-24,18,6,edge); r(-6,-26,12,4,edge);
    r(-13,-23,7,5,edge); r(-16,-20,5,5,edge);
    r(-9,-21,20,4,crimson); r(-7,-23,16,4,red); r(-5,-25,10,3,red);
    r(-13,-22,7,3,crimson); r(-15,-19,5,3,wine); r(-3,-24,7,1,rose);
    r(-9,-20,22,5,ice); r(-8,-20,20,3,snow); r(9,-17,4,1,cream);
    oval(-14,-15+wave,3,3,edge); oval(-14,-15+wave,2,2,snow);
    // Swept red hull and curled prow
    for(int i=0;i<11;++i)
    {
      const int a=-32+i/2, b=29-i;
      r(a,3+i,b-a+1,1,edge); r(a+1,3+i,b-a-1,1,i>7 ? wine : crimson);
    }
    r(-33,-3,6,10,edge); r(-32,-2,3,8,red); r(-31,1,8,5,wine);
    r(-32,2,61,3,edge); r(-31,3,59,2,gold); r(-28,3,53,1,sun);
    r(23,-1,9,7,edge); r(25,-4,10,7,edge); r(27,-5,6,2,edge);
    r(24,0,6,5,red); r(26,-3,8,5,gold); r(28,-2,4,3,wine); r(27,-4,6,1,sun);
    r(-24,12,43,2,bronze); r(-23,12,42,1,gold);
    for(int j=0;j<required;j++)
    {
      const int a=-4-(required-1)*7/2+7*j;
      r(a-2,6,7,5,edge); r(a-1,5,5,7,edge);
      r(a-1,7,5,3,j<hits ? mint : 0xff462234);
      r(a,6,3,5,j<hits ? mint : wine); r(a,7,3,2,j<hits ? snow : bronze);
    }
    if (flash>0)
    {
      star(x+d*10,y-27,flash+1); star(x-d*25,y-19,flash); star(x+d*28,y+7,flash+1);
    }
  }
};

} // namespace christmas
