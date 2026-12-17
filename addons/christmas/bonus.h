#pragma once
#include "hat.h"
#include "sleigh.h"
#include "showtime.h"

namespace christmas {

// The game thread samples both players, draws the HUD and feeds SDL audio.
// No work RAM writes and no extra render or audio thread.
static Sleigh bonus;
static bool visible = false;

template<class Board, class Guns>
void bonus_frame(Board &b, const Guns &guns, bool edition, int side, const uint8_t *work,
                 uint32_t seed)
{
  visible = edition && active(work);
  if (!visible)
  {
    // Keep the tally across area changes and continues in the same File.
    if (!edition || !work || (read(work,vc2::STATE-0x500000)&255) <= 3 || read(work,vc2::STAGE-0x500000) != 0)
      bonus.reset();
    else bonus.sounds.stop();
    return;
  }
  static const bool quick = []{
    const char *value = std::getenv("VC2_SANTA_TEST");
    return value && std::strcmp(value,"1")==0;
  }();
  // The pointer was sampled against the previous picture. Resolve both
  // players' clicks before advancing the sleigh by another board tick.
  for (int p : {0,1})
  {
    const uint8_t mask = p ? Board::TRIGGER2 : Board::TRIGGER1;
    const bool live = read(work,vc2::PLAYING[p]-0x500000) == 1;
    if (bonus.press(p, (b.in1 & mask)==0, live && !b.offscreen[p],
                    guns.sight[p].x*495.f, guns.sight[p].y*383.f)) b.in1 |= mask;
  }
  const bool first = !bonus.playing;
  bonus.advance(side,seed,quick);
  if (first && quick)
  {
    const auto *preview = std::getenv("VC2_DANCE_TEST");
    if (preview && std::strcmp(preview,"1")==0)
    {
      bonus.gifts = Sleigh::goal-1;
      bonus.wait = 205; // let the first enemy come into view
    }
  }
}

} // namespace christmas
