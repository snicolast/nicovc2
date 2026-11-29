/* WIDE SCAN: see wide_scan.h */
#include "wide_scan.h"
#include "model2_video.h"
#include "../common/screen.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

constexpr int SCALE = 2;                    /* half the board's pixels */
constexpr int EDGE = 16;                    /* the 4:3 columns next to a side, board pixels */
constexpr float JUMP = 1.f / 3.f;           /* 1/z off by this much: another thing */

}  // namespace

void WideScan::frame(const Model2Video &video, unsigned long long frame, unsigned stage, unsigned route, unsigned stretch)
{
  const int wide = video.m_wide, across = screen::WIDTH + 2 * wide;
  const int w = across / SCALE, h = screen::HEIGHT / SCALE;
  if (w != m_w) m_w = w, m_depth.assign(size_t(w) * h, 0.f), m_last.assign(size_t(w) * h, 0.f);
  std::swap(m_depth, m_last);
  std::fill(m_depth.begin(), m_depth.end(), 0.f);
  std::vector<Model2Video::GpuVertex> tri;
  video.export_polygons(tri);
  const float unfit = float(across) / float(screen::WIDTH);   /* export's x back to the picture's pixels */
  for (size_t t = 0; t + 2 < tri.size(); t += 3)
  {
    const Model2Video::GpuVertex *v = &tri[t];
    if (!(v[0].sun & Model2Video::GpuVertex::SCENE)) continue;   /* the sights, the revolvers */
    float x[3], y[3], z[3];
    for (int k = 0; k < 3; k++) x[k] = v[k].x * unfit / SCALE, y[k] = v[k].y / SCALE, z[k] = v[k].ooz;
    const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (std::fabs(area) < 1e-6f) continue;
    const int vx0 = std::max<int>(v[0].viewport[0] / SCALE, 0), vx1 = std::min<int>(v[0].viewport[1] / SCALE, w - 1);
    const int vy0 = std::max<int>(v[0].viewport[2] / SCALE, 0), vy1 = std::min<int>(v[0].viewport[3] / SCALE, h - 1);
    const int x0 = std::max(vx0, int(std::floor(std::min({x[0], x[1], x[2]})))), x1 = std::min(vx1, int(std::ceil(std::max({x[0], x[1], x[2]}))));
    const int y0 = std::max(vy0, int(std::floor(std::min({y[0], y[1], y[2]})))), y1 = std::min(vy1, int(std::ceil(std::max({y[0], y[1], y[2]}))));
    for (int py = y0; py <= y1; py++)
      for (int px = x0; px <= x1; px++)
      {
        const float cx = px + 0.5f, cy = py + 0.5f;
        const float b0 = ((x[1] - cx) * (y[2] - cy) - (x[2] - cx) * (y[1] - cy)) / area;
        const float b1 = ((x[2] - cx) * (y[0] - cy) - (x[0] - cx) * (y[2] - cy)) / area;
        const float b2 = 1.f - b0 - b1;
        if (b0 < 0.f || b1 < 0.f || b2 < 0.f) continue;
        const float ooz = b0 * z[0] + b1 * z[1] + b2 * z[2];
        float &d = m_depth[size_t(py) * w + px];
        if (ooz > d) d = ooz;
      }
  }
  /* tests: VC2_SCAN_AT=F1,F2,... VC2_SCAN_DIR=DIR: those frames' nearest things as pictures
   * (DIR/scan_FRAME.ppm: grey by distance, near light; nothing blue; changed since the frame
   * before magenta; the 4:3 edges red) */
  if (const char *at = getenv("VC2_SCAN_AT"))
    for (const char *p = at; *p; p += strcspn(p, ",") + (p[strcspn(p, ",")] ? 1 : 0))
      if (strtoull(p, nullptr, 0) == frame)
      {
        const char *dir = getenv("VC2_SCAN_DIR");
        const std::string name = std::string(dir ? dir : ".") + "/scan_" + std::to_string(frame) + ".ppm";
        if (FILE *f = fopen(name.c_str(), "wb"))
        {
          fprintf(f, "P6 %d %d 255\n", w, h);
          std::vector<float> l;
          for (float d : m_depth) if (d > 0.f) l.push_back(std::log(d));
          std::sort(l.begin(), l.end());
          const float lo = l.empty() ? 0.f : l[l.size() / 50], hi = l.empty() ? 1.f : l[l.size() - 1 - l.size() / 50];
          for (int py = 0; py < h; py++)
            for (int px = 0; px < w; px++)
            {
              const size_t i = size_t(py) * w + px;
              const float d = m_depth[i], e = m_last[i];
              unsigned char c[3] = {0, 0, 110};
              if (d > 0.f) c[0] = c[1] = c[2] = (unsigned char)(30 + 225 * std::clamp((std::log(d) - lo) / std::max(hi - lo, 1e-3f), 0.f, 1.f));
              if ((d > 0.f) != (e > 0.f) || (d > 0.f && std::fabs(d - e) > JUMP * std::max(d, e))) c[0] = 255, c[1] = 0, c[2] = 255;
              if (px == wide / SCALE || px == w - wide / SCALE - 1) c[0] = 255, c[1] = c[2] = 0;
              fwrite(c, 1, 3, f);
            }
          fclose(f);
        }
      }
  /* the shares */
  const int side = wide / SCALE, edge = EDGE / SCALE;
  const auto share = [&](int c0, int c1, auto test) {
    if (c1 <= c0) return 0.f;
    int n = 0;
    for (int py = 0; py < h; py++)
      for (int px = c0; px < c1; px++) n += test(size_t(py) * w + px);
    return float(n) / float((c1 - c0) * h);
  };
  const auto empty = [&](size_t i) { return m_depth[i] <= 0.f; };
  const auto covered = [&](size_t i) { return m_depth[i] > 0.f; };
  const auto jumped = [&](size_t i) {
    const float a = m_depth[i], b = m_last[i];
    if ((a > 0.f) != (b > 0.f)) return true;
    return a > 0.f && std::fabs(a - b) > JUMP * std::max(a, b);
  };
  /* a hole: nothing at a pixel where the sky cannot be. The sky's lowest row on the 4:3 screen
   * beside that side (its EDGE columns; else the whole 4:3 screen) is the horizon as the game
   * shows it: nothing below it at the side is a hole. With no sky on the 4:3 screen, nothing
   * under something THICK rows tall in its column (not under a wire, a lamp's arm) */
  const auto sky_line = [&](int c0, int c1) {
    int low = -1;
    for (int py = 0; py < h; py++)
      for (int px = c0; px < c1; px++)
        if (m_depth[size_t(py) * w + px] <= 0.f) { low = py; break; }
    return low;
  };
  const int middle_sky = sky_line(side, w - side);
  const auto hole = [&](int c0, int c1, int e0, int e1) {
    if (c1 <= c0) return 0.f;
    int line = sky_line(e0, e1);
    if (line < 0) line = middle_sky;
    constexpr int THICK = 4;
    int n = 0;
    for (int px = c0; px < c1; px++)
    {
      int run = 0;
      bool under = false;
      for (int py = 0; py < h; py++)
      {
        const bool on = m_depth[size_t(py) * w + px] > 0.f;
        run = on ? run + 1 : 0;
        if (run >= THICK) under = true;
        if (!on) n += line >= 0 ? py > line + 2 : under;
      }
    }
    return float(n) / float((c1 - c0) * h);
  };
  fprintf(m_out, "%llu %u %u %u  %.4f %.4f  %.4f %.4f  %.4f %.4f  %.4f %.4f %.4f\n", frame, stage, route, stretch,
          hole(0, side, side, side + edge), hole(w - side, w, w - side - edge, w - side), share(0, side, empty), share(w - side, w, empty),
          share(side, side + edge, covered), share(w - side - edge, w - side, covered),
          share(0, side, jumped), share(w - side, w, jumped), share(side, w - side, jumped));
}
