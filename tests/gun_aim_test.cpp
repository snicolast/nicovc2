/* Model2Board::aim (the engine's model2_board.h) with this game's guns (vc2_board.h): a screen position into the gun board's values,
 * as the game reads them. Off the screen (and NaN) is the reload; a wide picture's sides
 * (aim_side) are on the screen too, with x going on past the 4:3 screen's values within the
 * board's 10 bits. */
#include <cmath>
#include <cstdio>
#include "vc2_board.h"

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

int main()
{
  static Model2Board b;
  vc2::wire_board(b);
  /* gun[]: P1_Y, P1_X, P2_Y, P2_X */
  b.aim(0, 0.f, 0.f);
  check(!b.offscreen[0] && b.gun[1] == 137 && b.gun[0] == 36, "player 1, top left: the calibration's minimum");
  b.aim(0, 1.f, 1.f);
  check(!b.offscreen[0] && b.gun[1] == 630 && b.gun[0] == 425, "player 1, bottom right: the calibration's maximum");
  b.aim(0, 0.5f, 0.5f);
  check(b.gun[1] == 384 && b.gun[0] == 231, "player 1, the middle");
  b.aim(1, 0.f, 1.f);
  check(!b.offscreen[1] && b.gun[3] == 134 && b.gun[2] == 425, "player 2 has its own calibration");
  check(b.gun[1] == 384 && b.gun[0] == 231, "aiming player 2 leaves player 1 where it was");

  b.aim(0, -0.01f, 0.5f);
  check(b.offscreen[0] && b.gun[1] == 137 && b.gun[0] == 36, "4:3, left of the screen: off (reload)");
  b.aim(0, 0.5f, 1.01f);
  check(b.offscreen[0], "below the screen: off");
  b.aim(0, NAN, 0.5f);
  check(b.offscreen[0], "x NaN: off");
  b.aim(0, 0.5f, NAN);
  check(b.offscreen[0], "y NaN: off");

  /* the board's off-screen flag (port 0x0c with the mux at 8): only off the screen, not MAME's
   * 5 % border, so a shot near the top or the HUD is a shot in 4:3 too (issue #34) */
  auto off_flag = [&]() { return (b.offscreen_bits() & 1) != 0; };
  b.aim(0, 0.5f, 0.02f);
  check(!off_flag(), "4:3, near the top: on the screen");
  b.aim(0, 0.98f, 0.98f);
  check(!off_flag(), "4:3, near the bottom right: on the screen");
  b.aim(0, 0.5f, 1.01f);
  check(off_flag(), "4:3, below the screen: off");

  b.aim_side = 0.5f;   /* a 32:9-like picture: half a screen at each side */
  b.aim(0, -0.25f, 0.5f);
  check(!b.offscreen[0] && b.gun[1] == 14, "wide: on the left side band, x below the screen's minimum");
  b.aim(0, -0.5f, 0.5f);
  check(!b.offscreen[0] && b.gun[1] == 0, "wide: the left edge is clamped to 0");
  b.aim(0, 1.5f, 0.5f);
  check(!b.offscreen[0] && b.gun[1] == 877, "wide: the right edge, past the screen's maximum");
  b.aim(0, 1.51f, 0.5f);
  check(b.offscreen[0], "wide: past the side band is off");
  b.aim(0, 0.5f, -0.01f);
  check(b.offscreen[0], "wide: above the screen is still off");

  b.aim_side = 2.f;    /* more than the 10 bits can hold */
  b.aim(0, 2.f, 0.5f);
  check(!b.offscreen[0] && b.gun[1] == 1023, "x is clamped to the board's 10 bits");

  if (failures) return 1;
  printf("gun aim: all checks passed\n");
  return 0;
}
