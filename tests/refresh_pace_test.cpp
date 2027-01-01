/* SYNC TO MONITOR (src/runtime/refresh_pace.h): the window's loop against made-up monitors. By its
 * own clock a frame comes every 1/57.52 s, by the refreshes at the next one. No SDL, no ROM */
#include "../src/runtime/refresh_pace.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

static int failed = 0;
static void check(bool ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); failed += !ok; }

static constexpr double GAME = 57.52;

struct Loop
{
  double monitor, said;      /* the monitor's real rate, and the one Windows gives */
  bool vsync = true;         /* false: the driver lets every picture through */
  RefreshPace pace{};
  double now = 1.0, due = 1.0;
  int switches = 0;
  /* a game frame: its clock or the refreshes, then its picture */
  void frame(bool asked = true, bool can = true, double work = 0.004)
  {
    const bool was = pace.sync.on;
    now += work;
    if (!was) { due = std::max(due + 1.0 / GAME, now); now = due; }
    if (vsync) now = std::ceil(now * monitor - 1e-6) / monitor;
    if (pace.step(now, asked, can, said, GAME) > 0) due = now;
    switches += pace.sync.on != was;
  }
  double run(double seconds)                       /* the game's frames a second over them */
  {
    const double from = now;
    int n = 0;
    while (now - from < seconds) { frame(); n++; }
    return n / (now - from);
  }
};

int main()
{
  for (double said : {57.0, 57.5, 58.0})
  {
    Loop l{57.5, said};
    l.run(3);
    const double fps = l.run(20);
    check(l.pace.sync.on && l.switches == 1, "57.5 Hz, given as 57, 57.5 or 58: by the refreshes, once and for good");
    check(std::abs(fps - 57.5) < 0.06 && std::abs(l.pace.sync.rate() - 57.5) < 0.02, "a frame for each refresh, and the rate measured");
  }
  for (double hz : {50.0, 59.94, 60.0, 75.0, 115.0, 120.0, 144.0})
  {
    Loop l{hz, hz};
    l.run(10);
    check(l.switches == 0, "any other rate: the game's own clock");
  }
  {
    Loop l{58.9, 58.0};
    l.run(60);
    check(!l.pace.sync.on && l.switches <= 2, "58.9 Hz given as 58: too fast, tried once and no more");
    l.monitor = 57.5; l.said = 57.5;
    l.run(5);
    check(l.pace.sync.on, "the monitor set to 57.5 Hz then: by the refreshes");
  }
  {
    Loop l{57.5, 57.5, false};
    l.run(5);
    const double fps = l.run(60);
    check(!l.pace.sync.on && l.switches <= 2 && std::abs(fps - GAME) < 0.1, "VSYNC turned off in the driver: tried once, then the game's own clock");
    l.frame(false); l.vsync = true;
    l.run(5);
    check(l.pace.sync.on, "the option off and on again: another try");
  }
  {
    Loop l{57.5, 57.5};
    l.run(3);
    l.frame(true, false);
    check(!l.pace.sync.on, "the menu over the game: its own clock");
    l.frame(); l.frame();
    check(l.pace.sync.on, "closed: by the refreshes at once");
    for (int i = 0; i < 300; i++) l.frame(true, true, 0.020);
    check(!l.pace.sync.on && l.pace.refused == 0, "a PC that does not keep up: its own clock");
    l.run(10);
    check(l.pace.sync.on, "and back once it does");
  }
  return failed != 0;
}
