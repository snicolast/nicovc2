/* GpuCheck (gpu_check.h) */
#include "gpu_check.h"
#include <cstdio>
#include <cstdlib>
#include "model2_board.h"
#include "../video/video_host.h"
#include "../video/vk_renderer.h"
#include "../common/files.h"

void GpuCheck::compare(VkRenderer &vk, VideoHost &v, const Model2Board &b)
{
  constexpr int W = Model2Video::WIDTH, H = Model2Video::HEIGHT;
  vk.read_3d(gpu);
  cpu.assign(size_t(W) * H, 0x01000000);         /* a value no drawn pixel has */
  v.video->render_polygons(cpu.data());          /* rasterizes the same list on the CPU */
  uint64_t differ = 0, edge = 0;
  for (size_t i = 0; i < cpu.size(); i++)
  {
    const uint32_t g = gpu[i] & 0xffffff, c = cpu[i] & 0xffffff;
    const bool gd = (gpu[i] >> 24) != 0, cd = cpu[i] != 0x01000000;
    if (gd != cd) edge++, differ++;
    else if (gd)
    {
      const int dr = abs(int(g >> 16) - int(c >> 16)), dg = abs(int((g >> 8) & 255) - int((c >> 8) & 255)), db = abs(int(g & 255) - int(c & 255));
      if (dr > 8 || dg > 8 || db > 8) differ++;
    }
  }
  checked++; pixels += differ; cover += edge;
  static const int keep = getenv("VC2_CHECK_KEEP") ? atoi(getenv("VC2_CHECK_KEEP")) : 0;   /* tests: every so many frames the GPU's too, to set two runs side by side */
  if (keep > 0 && !dir.empty() && b.frames % uint64_t(keep) == 0)
    files::write_ppm(dir + "/gpu_" + std::to_string(b.frames) + ".ppm", W, H, [&](int x, int y) { return (gpu[y * W + x] >> 24) == 0 ? 0x400040u : gpu[y * W + x]; });
  if (differ > worst)
  {
    worst = differ;
    if (!dir.empty())                            /* GPU on the left, CPU on the right */
      if (files::write_ppm(dir + "/worst.ppm", W * 2, H, [&](int x, int y) {
            const uint32_t c = x < W ? gpu[y * W + x] : cpu[y * W + x - W];
            return (x < W ? (c >> 24) == 0 : c == 0x01000000) ? 0x400040u : c;    /* nothing drawn: purple */
          }))
      {
        printf("check: frame %llu differs in %llu pixels\n", (unsigned long long)b.frames, (unsigned long long)differ);
      }
  }
}

void GpuCheck::report() const
{
  if (checked)
    printf("check: %llu 3D pictures, %.1f pixels differ on average (%.1f at polygon edges), %llu in the worst\n",
           (unsigned long long)checked, double(pixels) / checked, double(cover) / checked, (unsigned long long)worst);
}
