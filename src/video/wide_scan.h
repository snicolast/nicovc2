/* WIDE SCAN (tests; the WORLD MAP plan's phase 0): how the sides of a wide picture hold up,
 * frame by frame, without a window. vcop2_headless --wide-scan FILE runs the game with a wide
 * picture (Model2Video::m_wide from --aim-side) and writes one line a frame:
 *
 *   frame stage route stretch  holeL holeR  emptyL emptyR  edgeL edgeR  jumpL jumpR jumpC
 *
 * from the scene's polygons as export_polygons gives them (the window's picture, before
 * textures), drawn here as their nearest 1/z at half the board's resolution:
 *   holeL/R   the share of the left/right side with no polygon where the sky cannot be: below
 *             the horizon the 4:3 screen shows beside it (its sky's lowest row), or, with no sky
 *             on the 4:3 screen, under something in its column (a building, a ceiling);
 *   emptyL/R  the share of the side with no polygon at all (the sky, or a hole);
 *   edgeL/R   the share of the 4:3 screen's 16 columns next to that side with a polygon (a side
 *             empty beside an edge all covered: a room the game never built beyond what the 4:3
 *             screen sees, as FILE 2's monitors);
 *   jumpL/R/C the share of the side's / the 4:3 middle's pixels whose nearest thing changed
 *             since the frame before (gone, come, or its 1/z off by a third): a side that jumps
 *             while the middle does not is a pop at the side.
 * tools/wide_scan.py sums the lines up. */
#pragma once
#include <cstdio>
#include <vector>

class Model2Video;

class WideScan
{
public:
  explicit WideScan(FILE *out) : m_out(out) {}
  /* after a frame: the picture of `video`'s last list, and the game's stage, route, stretch */
  void frame(const Model2Video &video, unsigned long long frame, unsigned stage, unsigned route, unsigned stretch);

private:
  FILE *m_out;
  std::vector<float> m_depth, m_last;   /* nearest 1/z per pixel, 0 none */
  int m_w = 0;
};
