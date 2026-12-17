#pragma once
#include <cstdlib>
#include <cstring>

namespace christmas {

// The main menu, the board and the synchronous Rush renderer share this
// thread. The background painter never needs to switch games.
struct Session
{
  enum Mode { Normal, FileOne, Arcade };
  Mode mode=Normal;
  bool supported=false, disabled=false, play_menu=false;
  int intro_frames=0;
  // File 1 enters state 6 before the first complete 3D picture. Keep the
  // loading backdrop over the flash and first two lists, then show the car.
  bool arriving() const { return intro_frames>=3; }
  void intro(bool loading, unsigned state, unsigned stage)
  {
    // State 7 and the first state 8 list bridge the car and Ready. Keep
    // feeding the same music stream until the jump hands over to Rush.
    if(mode==Arcade && loading && stage==0 &&
       (state==6 || (arriving() && (state==7 || state==8)))) ++intro_frames;
    else intro_frames=0;
  }
  static constexpr int rush_row=1; // second PLAY variant in Frontend::Item::index

  void configure(bool menu, const char *holiday, const char *standalone)
  {
    disabled=holiday && !std::strcmp(holiday,"0");
    play_menu=false;
    intro_frames=0;
    mode=Normal;
    if(menu || disabled) return;
    if(standalone && !std::strcmp(standalone,"1")) mode=Arcade;
    else if(holiday && !std::strcmp(holiday,"1")) mode=FileOne;
  }
  void select(int row)
  {
    play_menu=false;
    intro_frames=0;
    mode=!disabled && supported && row==rush_row ? Arcade : Normal;
  }
};
inline thread_local Session session;

} // namespace christmas
