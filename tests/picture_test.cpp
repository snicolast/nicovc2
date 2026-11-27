/* Two small pieces of the picture: wide_hud::spread (src/video/wide_hud.h), the HUD's corners
 * moved out to a wide picture's edges, and msaa_samples (src/common/msaa.h), the MSAA samples
 * drawn for the count chosen in the menu. */
#include <cstdio>
#include <vector>
#include "../src/common/msaa.h"
#include "../src/video/wide_hud.h"

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

using namespace wide_hud;

/* a filled box of the front planes, columns [x0, x1] and rows [y0, y1] */
static void box(std::vector<uint32_t> &front, int x0, int x1, int y0, int y1, uint32_t c)
{
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) front[size_t(y) * W + x] = c;
}

static uint32_t at(const std::vector<uint32_t> &out, int x, int y) { return out[size_t(y) * WIDTH + MARGIN + x]; }

int main()
{
  const uint32_t A = 0xff0000ffu, B = 0xff00ff00u, C = 0xffff0000u, D = 0xffffffffu, E = 0xff808080u;
  std::vector<uint32_t> front(size_t(W) * H, 0u), out(size_t(WIDTH) * H, 0xdeadbeefu);
  box(front, 10, 40, 5, 20, A);         /* player 1's score, top left */
  box(front, 450, 480, 5, 20, B);       /* player 2's, top right */
  box(front, 220, 260, 300, 310, C);    /* CREDIT, the bottom band's middle */
  box(front, 20, 30, 280, 290, D);      /* player 1's lives, bottom left */
  box(front, 100, 110, 10, 100, E);     /* reaches out of the top band: a whole-screen picture */

  spread(front.data(), out.data(), 0, false);
  check(at(out, 10, 5) == A && at(out, 480, 20) == B && at(out, -1, 5) == 0u, "shift 0: the board's picture in the middle, as it is");

  spread(front.data(), out.data(), 100, false);
  check(at(out, -90, 5) == A && at(out, -60, 20) == A && at(out, 10, 5) == 0u, "the top left corner moves left");
  check(at(out, 550, 5) == B && at(out, 580, 20) == B && at(out, 450, 5) == 0u, "the top right corner moves right");
  check(at(out, 220, 300) == C && at(out, 260, 310) == C, "CREDIT in the bottom band's middle stays");
  check(at(out, -80, 280) == D && at(out, 20, 280) == 0u, "the bottom left corner moves left");
  check(at(out, 100, 10) == E && at(out, 110, 100) == E, "what reaches out of a band stays");

  spread(front.data(), out.data(), 10000, false);
  check(at(out, 10 - MARGIN, 5) == A, "the shift goes no further than the margin");

  spread(front.data(), out.data(), 100, true);
  check(at(out, -MARGIN, 0) == front[0] && at(out, W + MARGIN - 1, H - 1) == front[0], "the shot flash fills everything");

  const unsigned all = 2 | 4 | 8;
  check(msaa_samples(4, all) == 4 && msaa_samples(8, all) == 8 && msaa_samples(2, all) == 2, "a count the card does is drawn");
  check(msaa_samples(8, 2 | 4) == 4, "above what the card does: the most it does");
  check(msaa_samples(2, 4 | 8) == 4, "below what the card does: the fewest above it");
  check(msaa_samples(1, 4 | 8) == 4, "1 asked of a card that does MSAA: still its fewest (the menu asks 2 or more)");
  check(msaa_samples(4, 0) == 1 && msaa_samples(4, 1) == 1, "a card without MSAA: none");
  check(msaa_samples(1000, 64) == 64, "the count is clamped to 64");

  if (failures) return 1;
  printf("picture: all checks passed\n");
  return 0;
}
