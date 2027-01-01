/* SYNC TO MONITOR: whether each game frame goes by a refresh of the monitor, and how many a second
 * there are (NicoEngine's frame/monitor_sync.h measures them). The engine's rule expects pictures
 * that wait for the monitor whether the game goes by it or not. Here a picture is a game frame,
 * shown by the game's own clock until the refreshes take over, so a monitor a little too fast, or
 * one whose VSYNC the driver has turned off, is only found out once they have: the game would run
 * too fast, go back to its clock, measure that as right and begin again. Found out once, it stays
 * on its own clock until the monitor's rate or the options change. No window, no game:
 * tests/refresh_pace_test.cpp */
#pragma once
#include "monitor_sync.h"
#include <cmath>

struct RefreshPace
{
  static constexpr double NEAR_SAID = 0.012;       /* a monitor at 57.5 Hz is given as 57, 57.5 or 58 */
  nico::MonitorSync sync;
  double refused = 0;                              /* the monitor's rate that turned out not to do (0: none) */

  /* the monitor's rate, as given, may be the game's */
  static bool fits(double said_hz, double game_hz) { return std::abs(said_hz / game_hz - 1.0) < NEAR_SAID; }

  /* at each picture shown. `asked`: the option is on, with VSYNC; `can`: and this picture is a
   * game frame that waits for the monitor. The rate the game goes at, a frame for each of these
   * calls; 0: its own clock */
  double step(double now, bool asked, bool can, double said_hz, double game_hz)
  {
    if (!asked || (refused > 0 && std::abs(said_hz / refused - 1.0) > 0.005)) refused = 0;
    const bool was = sync.on;
    can = asked && can && refused == 0 && fits(said_hz, game_hz);
    const double hz = sync.step(now, can, said_hz, game_hz);
    /* (fewer pictures than refreshes is a PC that does not keep up for a while: it may come back) */
    if (was && can && !sync.on && (sync.pictures > sync.refreshes || sync.rate() > game_hz * (1.0 + nico::MonitorSync::LEAVE_HZ)))
      refused = said_hz;
    return hz;
  }
};
