/* Crosshairs (crosshairs.h) */
#include "crosshairs.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../ui/frontend.h"

std::string Crosshairs::path(int player)
{
  const char *base = SDL_GetBasePath();
  return std::string(base ? base : "") + (player ? "crosshair_p2.png" : "crosshair.png");
}

void Crosshairs::load(bool custom)
{
  for (int p = 0; p < 2; p++)
  {
    Picture &c = pic[p];
    own[p] = Frontend::load_image(path(p), c.px, c.w, c.h);
    if (own[p]) printf("crosshair: player %d's picture, %dx%d\n", p + 1, c.w, c.h);
  }
  if (!own[1] && own[0]) pic[1] = pic[0];          /* player 2 without one: player 1's */
  file[0] = pic[0]; file[1] = pic[1];
  if (!custom) pic[0] = pic[1] = Picture();
}

Crosshairs::Picture Crosshairs::scaled(const Picture &p, float k)
{
  Picture out;
  if (p.empty() || !(k > 0.f)) return out;
  out.w = std::max(1, int(std::lround(float(p.w) * k)));
  out.h = std::max(1, int(std::lround(float(p.h) * k)));
  out.px.resize(size_t(out.w) * out.h);
  const float sx = float(p.w) / float(out.w), sy = float(p.h) / float(out.h);
  /* each output pixel: the source over its own footprint (at least one source pixel wide,
   * so enlarging is bilinear), premultiplied */
  auto texel = [&](int x, int y, float wgt, float acc[4]) {
    const uint32_t c = p.px[size_t(std::clamp(y, 0, p.h - 1)) * p.w + size_t(std::clamp(x, 0, p.w - 1))];
    const float a = float(c >> 24) / 255.f * wgt;
    acc[0] += a; acc[1] += float((c >> 16) & 255) * a; acc[2] += float((c >> 8) & 255) * a; acc[3] += float(c & 255) * a;
  };
  const float fw = std::max(sx, 1.f), fh = std::max(sy, 1.f);
  for (int y = 0; y < out.h; y++)
    for (int x = 0; x < out.w; x++)
    {
      const float cx = (float(x) + 0.5f) * sx, cy = (float(y) + 0.5f) * sy;   /* the footprint's centre in source pixels */
      const float x0 = cx - fw * 0.5f, x1 = cx + fw * 0.5f, y0 = cy - fh * 0.5f, y1 = cy + fh * 0.5f;
      float acc[4] = {0.f, 0.f, 0.f, 0.f}, total = 0.f;
      for (int ty = int(std::floor(y0 - 0.5f)); ty <= int(std::floor(y1 - 0.5f)) + 1; ty++)
      {
        /* how much of texel ty (a box from ty to ty + 1, as a tent when enlarging) the footprint covers */
        const float wy = sy >= 1.f ? std::max(0.f, std::min(y1, float(ty + 1)) - std::max(y0, float(ty)))
                                   : std::max(0.f, 1.f - std::fabs(float(ty) + 0.5f - cy));
        if (wy <= 0.f) continue;
        for (int tx = int(std::floor(x0 - 0.5f)); tx <= int(std::floor(x1 - 0.5f)) + 1; tx++)
        {
          const float wx = sx >= 1.f ? std::max(0.f, std::min(x1, float(tx + 1)) - std::max(x0, float(tx)))
                                     : std::max(0.f, 1.f - std::fabs(float(tx) + 0.5f - cx));
          if (wx <= 0.f) continue;
          texel(tx, ty, wx * wy, acc);
          total += wx * wy;
        }
      }
      if (total > 0.f) for (float &v : acc) v /= total;
      auto byte = [](float v) { return uint32_t(std::clamp(int(std::lround(v)), 0, 255)); };
      out.px[size_t(y) * out.w + x] = byte(acc[0] * 255.f) << 24 | byte(acc[1]) << 16 | byte(acc[2]) << 8 | byte(acc[3]);
    }
  return out;
}

void Crosshairs::pick(SDL_Window *window, int player)
{
  static const SDL_DialogFileFilter FILTER[] = {{"PNG pictures", "png"}};
  {
    std::lock_guard<std::mutex> g(lock);
    chosen_for = player;
    chosen.clear();
  }
  SDL_ShowOpenFileDialog(answer, this, window, FILTER, 1, nullptr, false);
}

void Crosshairs::answer(void *self, const char *const *files, int)
{
  Crosshairs &c = *static_cast<Crosshairs *>(self);
  std::lock_guard<std::mutex> g(c.lock);
  if (!files) printf("crosshair: no file dialog: %s\n", SDL_GetError());
  if (files && files[0]) c.chosen = files[0];      /* (none: cancelled) */
  else c.chosen_for = -1;
}

int Crosshairs::picked()
{
  std::string from;
  int player;
  {
    std::lock_guard<std::mutex> g(lock);
    if (chosen.empty() || chosen_for < 0) return 0;
    from.swap(chosen);
    player = chosen_for;
    chosen_for = -1;
  }
  picked_for = player;
  /* through a copy beside the program, so the game finds it on the next start too; only
   * a picture that loads takes the place of the one there */
  const std::string to = path(player), tmp = to + ".new";
  Picture test;
  if (!SDL_CopyFile(from.c_str(), tmp.c_str()) || !Frontend::load_image(tmp, test.px, test.w, test.h) || !SDL_RenamePath(tmp.c_str(), to.c_str()))
  {
    printf("crosshair: %s is not a picture that can be used (%s)\n", from.c_str(), SDL_GetError());
    SDL_RemovePath(tmp.c_str());
    return -1;
  }
  printf("crosshair: %s copied as %s\n", from.c_str(), to.c_str());
  return 1;
}
