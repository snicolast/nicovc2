#pragma once
#include "street_decor.h"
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
  if(!game.active() && StreetDecor::time>=0.f)
  {
    // No rings or hit flash during the drive in. Reuse their 12 floats.
    look[6]=-1.f;
    look[18]=StreetDecor::time;
    look[19]=-0.75f;
    std::copy_n(StreetDecor::camera.begin(),12,look+20);
    return;
  }
  if(!game.active() || game.mode==Rush::Farewell) return;
  look[18]=game.light_time;
  // Negative hit values skip rings. The checkpoint uses the same eight
  // beats as the dancers and the interlude, with no extra push constants.
  if(game.mode!=Rush::Play)
  {
    look[19]=game.mode==Rush::Party ? -1.f-dance.beat : -0.5f;
    return;
  }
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
