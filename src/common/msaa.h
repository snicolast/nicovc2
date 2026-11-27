/* MSAA samples: what is drawn for a chosen count, shared by the renderer and the menu. */
#pragma once
#include <algorithm>

/* The samples per pixel drawn for `want`: the most the card does up to it, else the fewest
 * above it; 1 (no MSAA) when it does none. counts: bit n set when the card does n samples */
inline int msaa_samples(int want, unsigned counts)
{
  for (int n = std::clamp(want, 1, 64); n > 1; n /= 2) if (counts & unsigned(n)) return n;
  for (int n = 2; n <= 64; n *= 2) if (counts & unsigned(n)) return n;
  return 1;
}
