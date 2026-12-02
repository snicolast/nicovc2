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

/* a triangle (picture pixels, 1/z) into a nearest-1/z buffer w x h, inside x0..x1, y0..y1 */
static void raster(std::vector<float> &buf, int w, const float *x, const float *y, const float *z, int vx0, int vx1, int vy0, int vy1)
{
  const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
  if (std::fabs(area) < 1e-6f) return;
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
      float &d = buf[size_t(py) * w + px];
      if (ooz > d) d = ooz;
    }
}

void WideScan::frame(const Model2Video &video, unsigned long long frame, unsigned stage, unsigned route, unsigned stretch)
{
  const int wide = video.m_wide, across = screen::WIDTH + 2 * wide;
  const int w = across / SCALE, h = screen::HEIGHT / SCALE;
  if (w != m_w) m_w = w, m_depth.assign(size_t(w) * h, 0.f), m_last.assign(size_t(w) * h, 0.f), m_wdepth = m_depth, m_wlast = m_depth, m_world.clear();
  std::swap(m_depth, m_last);
  std::swap(m_wdepth, m_wlast);
  std::fill(m_depth.begin(), m_depth.end(), 0.f);
  std::fill(m_wdepth.begin(), m_wdepth.end(), 0.f);
  std::vector<Model2Video::GpuVertex> tri;
  video.export_polygons(tri);
  const float unfit = float(across) / float(screen::WIDTH);   /* export's x back to the picture's pixels */
  /* the camera (SUN's, exact from the scenery) and the projection, fitted to the corners: x = ax +
   * bx * cx / cz, y = ay + by * cy / cz, 1/z = k / cz */
  Model2Video::Camera cam;
  bool cam_ok = video.scenery_camera(cam);
  double sx[5] = {}, sy[5] = {}, sk = 0.0;
  int nk = 0;
  std::vector<Tri> world;
  for (size_t t = 0; t + 2 < tri.size(); t += 3)
  {
    const Model2Video::GpuVertex *v = &tri[t];
    if (!(v[0].sun & Model2Video::GpuVertex::SCENE)) continue;   /* the sights, the revolvers */
    float x[3], y[3], z[3];
    for (int k = 0; k < 3; k++) x[k] = v[k].x * unfit / SCALE, y[k] = v[k].y / SCALE, z[k] = v[k].ooz;
    const int vp[4] = {std::max<int>(v[0].viewport[0] / SCALE, 0), std::min<int>(v[0].viewport[1] / SCALE, w - 1),
                       std::max<int>(v[0].viewport[2] / SCALE, 0), std::min<int>(v[0].viewport[3] / SCALE, h - 1)};
    raster(m_depth, w, x, y, z, vp[0], vp[1], vp[2], vp[3]);
    const bool piece = (v[0].sun & Model2Video::GpuVertex::WORLD) != 0;   /* a piece of the world */
    if (piece) raster(m_wdepth, w, x, y, z, vp[0], vp[1], vp[2], vp[3]);
    for (int k = 0; k < 3; k++)
      if (v[k].view[2] > 0.05f)
      {
        const double u = v[k].view[0] / v[k].view[2], q = v[k].view[1] / v[k].view[2];
        sx[0] += 1, sx[1] += u, sx[2] += u * u, sx[3] += x[k], sx[4] += u * x[k];
        sy[0] += 1, sy[1] += q, sy[2] += q * q, sy[3] += y[k], sy[4] += q * y[k];
        sk += double(z[k]) * v[k].view[2], nk++;
      }
    if (cam_ok && piece)
    {
      Tri &o = world.emplace_back();
      std::copy(vp, vp + 4, o.vp);
      for (int k = 0; k < 3; k++) Model2Video::to_world(cam, v[k].view, o.p[k]);
    }
  }
  Fit fit;
  const auto fit_line = [](const double *s, float &a, float &b) {
    const double d = s[0] * s[2] - s[1] * s[1];
    if (std::fabs(d) < 1e-9) return false;
    b = float((s[0] * s[4] - s[1] * s[3]) / d), a = float((s[3] - b * s[1]) / s[0]);
    return true;
  };
  fit.ok = cam_ok && nk > 30 && fit_line(sx, fit.ax, fit.bx) && fit_line(sy, fit.ay, fit.by) && std::fabs(fit.bx) > 1e-3f && std::fabs(fit.by) > 1e-3f;
  fit.k = nk ? float(sk / nk) : 1.f;
  /* the frame before's triangles as this camera sees them: what the picture would be if nothing
   * came or went (m_pred) */
  const bool reproject = fit.ok && m_fit.ok && !m_world.empty();
  m_pred.assign(size_t(w) * h, 0.f);
  if (reproject)
    for (const Tri &o : m_world)
    {
      float c[3][3], x[3], y[3], z[3];
      bool front = true;
      for (int k = 0; k < 3 && front; k++)
      {
        Model2Video::to_camera(cam, o.p[k], c[k]);
        front = c[k][2] > 0.05f;
        if (front) x[k] = fit.ax + fit.bx * c[k][0] / c[k][2], y[k] = fit.ay + fit.by * c[k][1] / c[k][2], z[k] = fit.k / c[k][2];
      }
      if (front) raster(m_pred, w, x, y, z, o.vp[0], o.vp[1], o.vp[2], o.vp[3]);   /* (its viewport: one cut to the sides stays there, one taken out stays out) */
    }
  /* a pixel of this picture that the frame before's could not see (beyond its screen) */
  const auto unseen_before = [&](int px, int py, float d) {
    if (d <= 0.f) return false;
    const float cz = fit.k / d;
    const float c[3] = {(px + 0.5f - fit.ax) / fit.bx * cz, (py + 0.5f - fit.ay) / fit.by * cz, cz};
    float p[3], b[3];
    Model2Video::to_world(cam, c, p);
    Model2Video::to_camera(m_cam, p, b);
    if (b[2] <= 0.05f) return true;
    const float bx = m_fit.ax + m_fit.bx * b[0] / b[2], by = m_fit.ay + m_fit.by * b[1] / b[2];
    return bx < 0.f || bx >= float(w) || by < 0.f || by >= float(h);
  };
  /* a pixel jumped: of the world's pieces alone (not what moves: enemies, cars, props), nothing
   * like it (nothing where it has nothing, or a 1/z within a third of its own) near it in the frame before as this camera sees it (reprojected: m_pred), unless that
   * frame could not see it; with no camera, nothing like it within NEAR_UNMOVED pixels of it
   * in the frame before as it was (an edge that moved a few pixels is not a jump) */
  constexpr int NEAR = 1, NEAR_UNMOVED = 4;
  const auto like = [&](float a, float b) { return (a > 0.f) == (b > 0.f) && (a <= 0.f || std::fabs(a - b) <= JUMP * std::max(a, b)); };
  const auto jumped = [&](size_t i) {
    const int px = int(i % size_t(w)), py = int(i / size_t(w));
    const float a = m_wdepth[i];
    const std::vector<float> &before = reproject ? m_pred : m_wlast;
    const int r = reproject ? NEAR : NEAR_UNMOVED;
    for (int y = std::max(0, py - r); y <= std::min(h - 1, py + r); y++)
      for (int x = std::max(0, px - r); x <= std::min(w - 1, px + r); x++)
        if (like(a, before[size_t(y) * w + x])) return false;
    return !(reproject && unseen_before(px, py, a));
  };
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
              const float d = m_depth[i];
              unsigned char c[3] = {0, 0, 110};
              if (d > 0.f) c[0] = c[1] = c[2] = (unsigned char)(30 + 225 * std::clamp((std::log(d) - lo) / std::max(hi - lo, 1e-3f), 0.f, 1.f));
              if (jumped(i)) c[0] = 255, c[1] = 0, c[2] = 255;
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
  m_world = std::move(world), m_cam = cam, m_fit = fit;
}
