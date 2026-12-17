#pragma once
#include "rush.h"
#include <cstring>

namespace christmas {

// The private join pass has 14 unused 32-bit push constants after the
// original 18. Keep ring centres subpixel-accurate at the final resolution.
inline void rush_view(const Rush &game,float (&look)[32])
{
  // Negative hud_k selects the full pixel-art layer in the private join
  // shader. Keep the game's own HD atlas and filtering outside Rush.
  if(game.active()) look[6]=-1.f;
  look[18]=-1.f;
  if(game.mode!=Rush::Play) return;
  look[18]=float(game.tick)/Rush::hz;
  look[19]=std::max(0.f,1.f-float(Rush::loss_ticks-game.loss_left)/Rush::pulse_ticks);
  look[30]=game.shot_x;
  look[31]=game.shot_y;
  uint32_t rings[5][2]{};
  static_assert(sizeof(rings)==10*sizeof(float));
  int i=0;
  for(const auto &a:game.actors)
  {
    if(!a.alive() || !a.exposed) continue;
    const auto fixed=[](float v,int limit){return uint32_t(std::clamp(int(std::lround(v)),0,limit));};
    const auto x=fixed((a.x+512)*16,65535);
    const auto y=fixed((a.y-0.15f*a.size)*16,65535);
    const auto size=fixed(a.size*8,1023);
    const auto foot=fixed(a.feet*2,1023);
    const auto progress=a.age<0 ? 0u : 1u+fixed(4094.f*a.age/a.life,4094);
    rings[i][0]=x|(y<<16);
    rings[i][1]=size|(foot<<10)|(progress<<20);
    ++i;
  }
  std::memcpy(look+20,rings,sizeof rings);
}
} // namespace christmas
