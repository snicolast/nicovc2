#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>

namespace christmas {

// While the street is held, only the existing effects board needs a clock.
// Keep the UART spacing even when two players shoot in the same audio block.
struct RushGun
{
  enum Shot { Silent, Fire, High, LowLeft, LowRight };
  static constexpr int spacing=14;  // 44.1 kHz, 31.25 kbaud
  static constexpr int delay=2267;  // File 1 gun report to enemy reaction, in samples
  struct Command { uint64_t at; uint8_t kind, id; };
  std::deque<Command> pending;
  uint64_t next=0;
  int byte=0;

  void fire(Shot shot,uint64_t now)
  {
    if(shot==Silent) return;
    // A new report can precede a queued reaction, never split a MIDI packet.
    auto pos=pending.begin();
    if(byte) ++pos;
    while(pos!=pending.end() && pos->at<=now) ++pos;
    pending.insert(pos,{now,0x13,0x28});
    if(shot!=Fire)
    {
      const uint8_t reaction=shot==LowLeft ? 0x0f : shot==LowRight ? 0x15 : 0x10;
      pending.push_back({now+delay,0x12,reaction});
    }
  }

  template<class Board>
  void render(Board &fx,int frames)
  {
    const auto end=fx.generated+frames;
    while(!pending.empty())
    {
      const auto &cmd=pending.front();
      const auto at=std::max({next,cmd.at,fx.generated});
      if(at>=end) break;
      fx.run_to(at);
      fx.midi(byte==0 ? 0xa0 : byte==1 ? cmd.kind : cmd.id);
      next=at+spacing;
      if(++byte==3) { pending.pop_front(); byte=0; }
    }
    fx.run_to(end);
  }
};
} // namespace christmas
