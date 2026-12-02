/* --gpu-check [DIR]: every 3D picture the GPU draws (at scale 1) against the CPU rasterizer's,
 * pixel by pixel; the one that differs most is written to DIR/worst.ppm (GPU left, CPU right).
 * Env VC2_CHECK_KEEP=N: the GPU's picture of every Nth frame to DIR/gpu_FRAME.ppm as well */
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct VkRenderer;
struct VideoHost;
struct Model2Board;

struct GpuCheck
{
  bool on = false;
  std::string dir;                        /* where to write the picture that differs most */
  uint64_t checked = 0, pixels = 0, worst = 0, cover = 0;
  std::vector<uint32_t> gpu, cpu;

  /* the 3D picture just drawn against the CPU's of the same list */
  void compare(VkRenderer &vk, VideoHost &v, const Model2Board &b);
  void report() const;
};
