/* WORLD MAP: see m2_model.h */
#include "m2_model.h"
#include <cmath>
#include <cstring>

namespace world {

Box model2_box(const uint32_t *words, size_t count, size_t at, bool normals)
{
  Box box;
  constexpr int MAX_LINKS = 1 << 16;
  const auto point = [&](size_t i) {
    if (i + 3 > count) return false;
    float v[3];
    std::memcpy(v, words + i, sizeof v);
    for (float f : v)
      if (!std::isfinite(f) || std::fabs(f) > 1e5f) return true;   /* (left out, but the data goes on) */
    box.add({v[0], v[1], v[2]});
    return true;
  };
  size_t i = at;
  if (i + 6 > count) return box;
  point(i), point(i + 3);
  i += 6;
  for (int n = 0; n < MAX_LINKS && i < count; n++)
  {
    const uint32_t attr = words[i];
    i += 1 + (normals ? 3 : 0);
    if ((attr & 3) == 0) break;
    if (!point(i)) break;
    if (attr & 1 && !point(i + 3)) break;
    i += 6;
  }
  return box;
}

}  // namespace world
