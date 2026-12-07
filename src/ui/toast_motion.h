/* The achievement notice's movement (after Lost World's, Star Wars Trilogy's and Sega Rally 2's
 * AchievementToast): in from the right edge with a little overshoot, five seconds in the bottom
 * right corner, out again with a run up; the accent bar flashes white as it lands, and a band of
 * light sweeps across once it is still. The panel's picture is drawn once (Frontend::draw_toast);
 * the window places it and adds the flash and the light at every picture from these */
#pragma once
#include <algorithm>
#include <cmath>

namespace toast_motion {

constexpr double SHOW = 5.0, SLIDE_IN = 0.5, SLIDE_OUT = 0.4;
constexpr double SHINE_AT = 0.4, SHINE_TIME = 0.55;   /* the light, once it has landed */

struct State
{
  float off = 1.f;       /* how far right of its place, in slide lengths (0: in place) */
  float alpha = 0.f;     /* faded in over its first 0.12 s */
  float flash = 0.f;     /* the accent bar towards white */
  float shine = -1.f;    /* the light's place across the panel, 0..1 (-1: none) */
  bool done = false;     /* gone: the next notice */
};

inline double ease_out_back(double t) { const double c = 1.9; t -= 1; return 1 + (c + 1) * t * t * t + c * t * t; }
inline double ease_in_back(double t) { const double c = 1.7; return (c + 1) * t * t * t - c * t * t; }

/* t: seconds since it appeared */
inline State at(double t)
{
  State s;
  if (t < 0) return s;
  if (t >= SHOW) { s.done = true; return s; }
  if (t < SLIDE_IN) s.off = float(1 - ease_out_back(t / SLIDE_IN));
  else if (t > SHOW - SLIDE_OUT) s.off = float(ease_in_back(std::min(1.0, (t - (SHOW - SLIDE_OUT)) / SLIDE_OUT)));
  else s.off = 0.f;
  s.alpha = float(std::clamp(t / 0.12, 0.0, 1.0));
  s.flash = float(std::clamp(1.0 - std::fabs(t - SLIDE_IN * 0.7) / 0.25, 0.0, 1.0));
  if (t > SHINE_AT && t < SHINE_AT + SHINE_TIME) s.shine = float((t - SHINE_AT) / SHINE_TIME);
  return s;
}

/* Where the panel's picture is drawn and how it moves (window pixels), from Frontend::draw_toast */
struct Box
{
  int w = 0, h = 0;                       /* the picture */
  int px0 = 0, py0 = 0, px1 = 0, py1 = 0; /* the panel inside it (the rest: its shadows) */
  int bar = 0;                            /* the accent bar's width, at the panel's left edge */
  int rest_x = 0, rest_y = 0;             /* the picture's top left when in place */
  int slide = 0;                          /* how far right it starts: off the window */
  bool operator==(const Box &) const = default;
};

}  // namespace toast_motion
