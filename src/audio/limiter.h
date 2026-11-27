/* The window's last step before the sound card: the mixed sound (game, menu tune) in floats, out
 * as 16-bit samples, its peaks brought down smoothly instead of cut flat at full scale.
 *
 * The board's output is low (the window plays it about 4 times louder, VOLUME), and loud moments
 * go over the top: the police cars blowing up on FILE 1's motorway reach 82% of full scale at
 * VOLUME 4 with nobody shooting, and a few more explosions at once, or a higher VOLUME, cut the
 * waves flat (a harsh, broken sound). Here the gain goes down just before such a peak (the sound
 * is held LOOKAHEAD samples, 1.5 ms, to see it coming) and comes back over RELEASE_S; below
 * CEILING nothing changes: every sample comes out as it went in, those 1.5 ms later. */
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

struct Limiter
{
  static constexpr int LOOKAHEAD = 64;                 /* stereo frames, at 44,100 a second */
  static constexpr float CEILING = 0.9f * 32767.f;     /* the highest sample let out, -0.9 dB */
  static constexpr float RELEASE_S = 0.15f;            /* to come back to full gain */

  float delay[LOOKAHEAD][2] = {};
  float want[LOOKAHEAD];                               /* the gain each held frame needs, 1: none */
  int pos = 0;
  float gain = 1.f;
  uint64_t limited = 0;                                /* frames let out at a lower gain (tests) */

  Limiter() { std::fill(want, want + LOOKAHEAD, 1.f); }
  void reset() { *this = Limiter(); }

  /* one stereo frame in (full scale 32767), the one LOOKAHEAD frames before it out */
  void run(float l, float r, int16_t &out_l, int16_t &out_r)
  {
    const float peak = std::max(std::fabs(l), std::fabs(r));
    const float need = peak > CEILING ? CEILING / peak : 1.f;
    float target = need;                               /* the lowest gain needed from the frame going */
    for (float w : want) target = std::min(target, w); /* out now to the one coming in */
    const float held_l = delay[pos][0], held_r = delay[pos][1];   /* the oldest frame, going out now */
    delay[pos][0] = l; delay[pos][1] = r; want[pos] = need;
    pos = (pos + 1) % LOOKAHEAD;
    /* down: within the lookahead (five time constants, 99.3% of the way); up: slowly */
    static const float attack = 1.f - std::exp(-5.f / LOOKAHEAD), release = 1.f - std::exp(-1.f / (RELEASE_S * 44100.f));
    gain += (target - gain) * (target < gain ? attack : release);
    if (gain > 0.99999f) gain = 1.f;
    if (gain < 1.f) limited++;
    out_l = clip(held_l * gain);
    out_r = clip(held_r * gain);
  }

  static int16_t clip(float v) { return int16_t(std::clamp(std::lrint(v), -32768L, 32767L)); }
};
