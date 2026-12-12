/* VkRenderer (vk_renderer.h) */
#include "vk_renderer.h"
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <system_error>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_vulkan.h>
#include "../common/files.h"
#include "../common/msaa.h"

/* the shaders as SPIR-V, made from shaders/ by the build: spv_poly_vert and so on */
namespace vk_spirv
{
#include "poly.vert.h"
#include "poly.frag.h"
#include "join.vert.h"
#include "join.frag.h"
#include "overlay.frag.h"
#include "backdrop.frag.h"
#include "shadow.vert.h"
#include "shadow.frag.h"
#include "bloom.frag.h"
#include "measure.frag.h"
#include "toast.frag.h"
#include "scene.vert.h"
#include "scene.frag.h"
#include "scene_near.frag.h"
#include "scene_exact.frag.h"
#include "scene_shadow.frag.h"
}

bool VkRenderer::ok(VkResult r, const char *what)
{
  if (r == VK_SUCCESS) return true;
  printf("vulkan: %s failed (%d)\n", what, int(r));
  return false;
}

uint32_t VkRenderer::memory_type(uint32_t bits, VkMemoryPropertyFlags flags) const
{
  VkPhysicalDeviceMemoryProperties p;
  vkGetPhysicalDeviceMemoryProperties(gpu, &p);
  for (uint32_t i = 0; i < p.memoryTypeCount; i++)
    if ((bits & (1u << i)) && (p.memoryTypes[i].propertyFlags & flags) == flags) return i;
  return UINT32_MAX;
}

bool VkRenderer::make_image(Image &im, int w, int h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, int image_samples, int levels)
{
  im = Image{};
  im.format = format; im.w = w; im.h = h; im.aspect = aspect;
  VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ci.imageType = VK_IMAGE_TYPE_2D; ci.format = format; ci.extent = {uint32_t(w), uint32_t(h), 1};
  ci.mipLevels = uint32_t(levels); ci.arrayLayers = 1; ci.samples = VkSampleCountFlagBits(image_samples); ci.tiling = VK_IMAGE_TILING_OPTIMAL;
  ci.usage = usage; ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (!ok(vkCreateImage(device, &ci, nullptr, &im.image), "vkCreateImage")) return false;
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(device, im.image, &req);
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = req.size; ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (ai.memoryTypeIndex == UINT32_MAX) ai.memoryTypeIndex = memory_type(req.memoryTypeBits, 0);
  if (!ok(vkAllocateMemory(device, &ai, nullptr, &im.memory), "vkAllocateMemory")) return false;
  vkBindImageMemory(device, im.image, im.memory, 0);
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  vi.image = im.image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = format; vi.subresourceRange = {aspect, 0, uint32_t(levels), 0, 1};
  return ok(vkCreateImageView(device, &vi, nullptr, &im.view), "vkCreateImageView");
}

void VkRenderer::free_image(Image &im)
{
  if (im.view) vkDestroyImageView(device, im.view, nullptr);
  if (im.image) vkDestroyImage(device, im.image, nullptr);
  if (im.memory) vkFreeMemory(device, im.memory, nullptr);
  im = Image{};
}

bool VkRenderer::make_buffer(Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage)
{
  b = Buffer{};
  b.size = size;
  VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  ci.size = size; ci.usage = usage; ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (!ok(vkCreateBuffer(device, &ci, nullptr, &b.buffer), "vkCreateBuffer")) return false;
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(device, b.buffer, &req);
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = req.size;
  ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (ai.memoryTypeIndex == UINT32_MAX) { printf("vulkan: no memory the CPU can write\n"); return false; }
  if (!ok(vkAllocateMemory(device, &ai, nullptr, &b.memory), "vkAllocateMemory")) return false;
  vkBindBufferMemory(device, b.buffer, b.memory, 0);
  void *p = nullptr;
  if (!ok(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &p), "vkMapMemory")) return false;
  b.data = static_cast<uint8_t *>(p);
  return true;
}

void VkRenderer::free_buffer(Buffer &b)
{
  if (b.buffer) vkDestroyBuffer(device, b.buffer, nullptr);
  if (b.memory) vkFreeMemory(device, b.memory, nullptr);       /* unmaps it too */
  b = Buffer{};
}

void VkRenderer::wait_gpu()
{
  if (!busy) return;
  vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
  vkResetFences(device, 1, &fence);
  busy = false;
}

void VkRenderer::begin()
{
  wait_gpu();
  vkResetCommandBuffer(cmd, 0);
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cmd, &bi);
}

bool VkRenderer::submit(VkSemaphore wait, VkSemaphore signal)
{
  vkEndCommandBuffer(cmd);
  const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
  if (wait) { si.waitSemaphoreCount = 1; si.pWaitSemaphores = &wait; si.pWaitDstStageMask = &stage; }
  if (signal) { si.signalSemaphoreCount = 1; si.pSignalSemaphores = &signal; }
  if (!ok(vkQueueSubmit(queue, 1, &si, fence), "vkQueueSubmit")) return false;
  return busy = true;
}

void VkRenderer::barrier(VkImage image, VkImageLayout from, VkImageLayout to, VkImageAspectFlags aspect)
{
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
  b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  b.oldLayout = from; b.newLayout = to;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = image; b.subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void VkRenderer::to_layout(Image &im, VkImageLayout layout, bool keep_contents)
{
  if (im.layout == layout && keep_contents) return;
  barrier(im.image, keep_contents ? im.layout : VK_IMAGE_LAYOUT_UNDEFINED, layout, im.aspect);
  im.layout = layout;
}

void VkRenderer::upload_levels(Image &im, const std::vector<VkDeviceSize> &at, VkBuffer from)
{
  to_layout(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, false);
  std::vector<VkBufferImageCopy> c(at.size());
  for (size_t l = 0; l < at.size(); l++)
  {
    c[l].bufferOffset = at[l]; c[l].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, uint32_t(l), 0, 1};
    c[l].imageExtent = {uint32_t(std::max(1, im.w >> l)), uint32_t(std::max(1, im.h >> l)), 1};
  }
  vkCmdCopyBufferToImage(cmd, from, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(c.size()), c.data());
  to_layout(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkRenderer::upload(Image &im, VkDeviceSize at, VkBuffer from)
{
  to_layout(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, false);
  VkBufferImageCopy c{};
  c.bufferOffset = at; c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; c.imageExtent = {uint32_t(im.w), uint32_t(im.h), 1};
  vkCmdCopyBufferToImage(cmd, from ? from : staging.buffer, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
  to_layout(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkRenderer::set_area(int x, int y, int w, int h, int clip_w, int clip_h)
{
  const VkViewport vp{float(x), float(y), float(w), float(h), 0.f, 1.f};
  const VkRect2D sc{{0, 0}, {uint32_t(clip_w), uint32_t(clip_h)}};
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdSetScissor(cmd, 0, 1, &sc);
}

bool VkRenderer::start(SDL_Window *w)
{
  window = w;
  const auto loader = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
  if (!loader) { printf("vulkan: %s\n", SDL_GetError()); return false; }
  volkInitializeCustom(loader);
  Uint32 count = 0;
  const char *const *extensions = SDL_Vulkan_GetInstanceExtensions(&count);
  if (!extensions) { printf("vulkan: %s\n", SDL_GetError()); return false; }
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "Virtua Cop 2"; app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ici.pApplicationInfo = &app; ici.enabledExtensionCount = count; ici.ppEnabledExtensionNames = extensions;
  if (!ok(vkCreateInstance(&ici, nullptr, &instance), "vkCreateInstance")) return false;
  volkLoadInstance(instance);
  if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) { printf("vulkan: %s\n", SDL_GetError()); return false; }
  if (!pick_gpu() || !make_device() || !make_pipeline_cache() || !make_resources()) return false;
  /* The pipelines last, once the window can show the wait (make_swapchain calls start_wait): the
   * game's mark, and "Compiling shaders" with a bar while the ones the file does not hold are
   * compiled, which takes a while (make_graphics) */
  starting = true;
  const bool made = make_swapchain() && make_pipeline(POLYGONS, COLOR_FORMAT) && make_pipeline(BLOOM, GLOW_FORMAT) && make_pipeline(MEASURE, EXPOSURE_FORMAT);
  starting = false;
  if (wait_of) show_wait();                        /* (compiled: the mark alone until the first picture) */
  wait_of = 0;
  return made;
}

bool VkRenderer::pick_gpu()
{
  uint32_t n = 0;
  vkEnumeratePhysicalDevices(instance, &n, nullptr);
  std::vector<VkPhysicalDevice> all(n);
  vkEnumeratePhysicalDevices(instance, &n, all.data());
  int best = -1;
  std::string name;                              /* the chosen GPU, printed for reports */
  for (VkPhysicalDevice d : all)
  {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(d, &p);
    if (p.apiVersion < VK_API_VERSION_1_3) continue;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(d, &f2);
    if (!f13.dynamicRendering) continue;
    uint32_t qn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> q(qn);
    vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, q.data());
    for (uint32_t i = 0; i < qn; i++)
    {
      VkBool32 shows = VK_FALSE;
      vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface, &shows);
      if (!(q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !shows) continue;
      const int rank = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
      if (rank > best) { best = rank; gpu = d; queue_family = i; name = p.deviceName; }
      break;
    }
  }
  if (best < 0) printf("vulkan: no GPU with Vulkan 1.3 for this window\n");
  else printf("vulkan: %s\n", name.c_str());
  return best >= 0;
}

bool VkRenderer::make_device()
{
  const float priority = 1.f;
  VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  qi.queueFamilyIndex = queue_family; qi.queueCount = 1; qi.pQueuePriorities = &priority;
  VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  f13.dynamicRendering = VK_TRUE;
  const char *const extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkPhysicalDeviceFeatures features{};
  VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  di.pNext = &f13; di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi; di.pEnabledFeatures = &features;
  di.enabledExtensionCount = 1; di.ppEnabledExtensionNames = extensions;
  if (!ok(vkCreateDevice(gpu, &di, nullptr, &device), "vkCreateDevice")) return false;
  volkLoadDevice(device);
  vkGetDeviceQueue(device, queue_family, 0, &queue);
  VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = queue_family;
  if (!ok(vkCreateCommandPool(device, &pi, nullptr, &pool), "vkCreateCommandPool")) return false;
  VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ai.commandPool = pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
  if (!ok(vkAllocateCommandBuffers(device, &ai, &cmd), "vkAllocateCommandBuffers")) return false;
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  return ok(vkCreateFence(device, &fi, nullptr, &fence), "vkCreateFence") && ok(vkCreateSemaphore(device, &si, nullptr, &acquired), "vkCreateSemaphore");
}

/* ---- compiled pipelines kept between runs (as Nico Engine's render/vk_presenter) ---- */

/* What vkGetPipelineCacheData wrote for this very GPU and driver (header version one: size,
 * version, vendor, device, cache UUID); anything else, a file from another card or an older
 * driver, is left out */
static bool cache_matches(const std::vector<uint8_t> &data, const VkPhysicalDeviceProperties &props)
{
  if (data.size() < 16 + VK_UUID_SIZE) return false;
  uint32_t head[4];
  memcpy(head, data.data(), sizeof(head));
  return head[0] >= 16 + VK_UUID_SIZE && head[0] <= data.size() && head[1] == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
         head[2] == props.vendorID && head[3] == props.deviceID && !memcmp(data.data() + 16, props.pipelineCacheUUID, VK_UUID_SIZE);
}

/* Pipelines compiled in earlier runs (where the owner names a file for them,
 * set_pipeline_cache_file): the drivers of NVIDIA and AMD keep their own disk cache, others do
 * not and recompile every shader at start-up; and NVIDIA's is per program, so a new build
 * compiled everything again */
bool VkRenderer::make_pipeline_cache()
{
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(gpu, &props);
  std::vector<uint8_t> data;
  if (!pipeline_cache_file.empty()) files::read(pipeline_cache_file, data);
  if (!data.empty() && !cache_matches(data, props))
  {
    printf("vulkan: %s is from another GPU or driver: compiling the pipelines again\n", pipeline_cache_file.c_str());
    data.clear();
  }
  VkPipelineCacheCreateInfo cci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  cci.initialDataSize = data.size();
  cci.pInitialData = data.empty() ? nullptr : data.data();
  if (vkCreatePipelineCache(device, &cci, nullptr, &pipeline_cache) != VK_SUCCESS && !data.empty())
  {
    cci.initialDataSize = 0;                       /* the driver refused the file: an empty cache */
    cci.pInitialData = nullptr;
    vkCreatePipelineCache(device, &cci, nullptr, &pipeline_cache);
  }
  else pipeline_cache_saved = data.size();
  return true;                                     /* (without a cache the pipelines are made all the same) */
}

void VkRenderer::save_pipeline_cache()
{
  if (!device || !pipeline_cache || pipeline_cache_file.empty()) return;
  size_t size = 0;
  if (vkGetPipelineCacheData(device, pipeline_cache, &size, nullptr) != VK_SUCCESS || size == 0) return;
  if (size != pipeline_cache_saved)                /* (the same size: nothing new compiled since it was loaded or written) */
  {
    std::vector<uint8_t> data(size);
    if (vkGetPipelineCacheData(device, pipeline_cache, &size, data.data()) != VK_SUCCESS) return;
    namespace fs = std::filesystem;
    std::error_code e;
    /* (its folder, if it is not there yet: one level, as the game's save/) */
    const fs::path file(pipeline_cache_file);
    if (file.has_parent_path()) fs::create_directory(file.parent_path(), e);
    /* written aside and then moved over: a run cut short leaves the old file whole */
    const std::string tmp = pipeline_cache_file + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    bool written = fwrite(data.data(), 1, size, f) == size;
    written = fclose(f) == 0 && written;
    if (written) fs::rename(tmp, pipeline_cache_file, e);
    if (!written || e)
    {
      fs::remove(tmp, e);
      return;
    }
    pipeline_cache_saved = size;
  }
  /* the shaders the file now holds the pipelines of (pipelines_kept) */
  if (shaders_now && shaders_now != shaders_kept && pipeline_cache_saved)
    if (FILE *f = fopen((pipeline_cache_file + ".for").c_str(), "w"))
    {
      fprintf(f, "%016llx\n", static_cast<unsigned long long>(shaders_now));
      fclose(f);
      shaders_kept = shaders_now;
    }
}

bool VkRenderer::pipelines_kept(uint64_t shaders)
{
  shaders_now = shaders;
  if (!shaders_kept && !pipeline_cache_file.empty())
    if (FILE *f = fopen((pipeline_cache_file + ".for").c_str(), "r"))
    {
      unsigned long long kept = 0;
      if (fscanf(f, "%llx", &kept) == 1) shaders_kept = kept;
      fclose(f);
    }
  /* (pipeline_cache_saved: the file was there and the driver took it) */
  return shaders && shaders == shaders_kept && pipeline_cache_saved > 0;
}

uint64_t VkRenderer::shaders_hash() const
{
  using namespace vk_spirv;
  uint64_t h = 1469598103934665603ull;
  auto mix = [&](const void *data, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) h = (h ^ static_cast<const uint8_t *>(data)[i]) * 1099511628211ull;
  };
#define VC2_MIX(spv) mix(spv, sizeof spv)
  VC2_MIX(spv_poly_vert); VC2_MIX(spv_poly_frag); VC2_MIX(spv_join_vert); VC2_MIX(spv_join_frag); VC2_MIX(spv_overlay_frag);
  VC2_MIX(spv_backdrop_frag); VC2_MIX(spv_shadow_vert); VC2_MIX(spv_shadow_frag); VC2_MIX(spv_bloom_frag); VC2_MIX(spv_measure_frag);
  VC2_MIX(spv_toast_frag); VC2_MIX(spv_scene_vert); VC2_MIX(spv_scene_frag); VC2_MIX(spv_scene_near_frag); VC2_MIX(spv_scene_exact_frag);
  VC2_MIX(spv_scene_shadow_frag);
#undef VC2_MIX
  const uint32_t made_for[2] = {uint32_t(samples), uint32_t(swap_format)};
  mix(made_for, sizeof made_for);
  return h;
}

bool VkRenderer::make_graphics(const VkGraphicsPipelineCreateInfo &ci, VkPipeline &p)
{
  const bool made = ok(vkCreateGraphicsPipelines(device, pipeline_cache, 1, &ci, nullptr, &p), "vkCreateGraphicsPipelines");
  if (wait_of)
  {
    wait_made++;
    if (!in_wait) show_wait(WAIT_LINE, std::min(1.f, float(wait_made) / float(wait_of)));   /* (not from inside it: a swapchain made again there) */
  }
  return made;
}

/* ---- the window while it waits (as Nico Engine's render/vk_presenter) ---- */

void VkRenderer::start_wait()
{
  wait_started = true;
  /* pipelines the file does not hold are compiled now, which takes a while: the window says so,
   * with a bar that fills as they are made (make_graphics) */
  wait_made = 0;
  wait_of = pipelines_kept(shaders_hash()) ? 0 : START_PIPELINES;
  if (wait_of) show_wait(WAIT_LINE, 0.f);
  else show_wait();
}

void VkRenderer::show_wait_again()
{
  if (!waiting) return;
  const std::string line = wait_line;
  show_wait(line.empty() ? nullptr : line.c_str(), wait_done);
}

void VkRenderer::show_wait(const char *line, float done)
{
  if (!device || !swapchain) return;
  wait_line = line ? line : "";
  wait_done = done;
  waiting = true;
  /* the picture's bytes go to the window's image as they are */
  const bool bgra = swap_format == VK_FORMAT_B8G8R8A8_UNORM || swap_format == VK_FORMAT_B8G8R8A8_SRGB;
  const bool rgba = swap_format == VK_FORMAT_R8G8B8A8_UNORM || swap_format == VK_FORMAT_R8G8B8A8_SRGB;
  if ((!bgra && !rgba) || !swap_writable) return;
  bool shown = false;
  in_wait = true;
  /* (acquire() makes the swapchain again first if the window's size changed) */
  if (acquire() > 0 && swapchain)
  {
    const uint32_t index = swap_index;
    std::vector<uint32_t> px = nico::wait_picture(int(extent.width), int(extent.height), line, done);
    if (rgba)
      for (uint32_t &c : px) c = (c & 0xFF00FF00u) | ((c >> 16) & 255u) | ((c & 255u) << 16);
    Buffer from;
    const bool filled = !px.empty() && make_buffer(from, VkDeviceSize(px.size()) * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (filled) memcpy(from.data, px.data(), px.size() * 4);
    begin();
    barrier(swap_images[index], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (filled)
    {
      VkBufferImageCopy c{};
      c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      c.imageExtent = {extent.width, extent.height, 1};
      vkCmdCopyBufferToImage(cmd, from.buffer, swap_images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    }
    else                                           /* (no buffer for it: the dark ground alone, not what the image held) */
    {
      const VkClearColorValue ground{{14.f / 255.f, 15.f / 255.f, 18.f / 255.f, 1.f}};
      const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdClearColorImage(cmd, swap_images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &ground, 1, &all);
    }
    barrier(swap_images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    if (submit(acquired, rendered[index]))
    {
      VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
      pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &rendered[index]; pi.swapchainCount = 1; pi.pSwapchains = &swapchain; pi.pImageIndices = &index;
      const VkResult r = vkQueuePresentKHR(queue, &pi);
      if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) swap_stale = true;
      shown = filled && (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR);
    }
    wait_gpu();                                    /* (the copy done before its buffer goes) */
    free_buffer(from);
  }
  in_wait = false;
  nico::wait_peek_messages();
  /* No line (start-up's mark alone, or the compile done): the spinner says the program is still
   * at work; with a line, its bar says it instead */
  if (shown)
    spinner.show(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr), wait_line.empty());
}

VkShaderModule VkRenderer::shader(const uint32_t *code, size_t bytes)
{
  VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  ci.codeSize = bytes; ci.pCode = code;
  VkShaderModule m = VK_NULL_HANDLE;
  ok(vkCreateShaderModule(device, &ci, nullptr, &m), "vkCreateShaderModule");
  return m;
}

bool VkRenderer::make_layout(uint32_t images, Pass &p)
{
  VkDescriptorSetLayoutBinding b[16]{};
  for (uint32_t i = 0; i < images; i++) b[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  li.bindingCount = images; li.pBindings = b;
  if (!ok(vkCreateDescriptorSetLayout(device, &li, nullptr, &p.set_layout), "vkCreateDescriptorSetLayout")) return false;
  VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  ai.descriptorPool = descriptors; ai.descriptorSetCount = 1; ai.pSetLayouts = &p.set_layout;
  if (!ok(vkAllocateDescriptorSets(device, &ai, &p.set), "vkAllocateDescriptorSets")) return false;
  const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32 * sizeof(float)};
  VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pi.setLayoutCount = 1; pi.pSetLayouts = &p.set_layout; pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &push;
  return ok(vkCreatePipelineLayout(device, &pi, nullptr, &p.layout), "vkCreatePipelineLayout");
}

void VkRenderer::bind_image(VkDescriptorSet set, uint32_t binding, const Image &im, VkSampler sampler)
{
  const VkDescriptorImageInfo info{sampler, im.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  w.dstSet = set; w.dstBinding = binding; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &info;
  vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
}

void VkRenderer::use(int kind, const void *push, uint32_t bytes)
{
  const Pass &p = passes[kind];
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &p.set, 0, nullptr);
  if (bytes) vkCmdPushConstants(cmd, p.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, bytes, push);
}

bool VkRenderer::make_pipeline(int kind, VkFormat color_format)
{
  Pass &pass = passes[kind];
  for (VkPipeline *made : {&pass.pipeline, &pass.checker_depth, &pass.checker_blend, &pass.shadow, &pass.real, &pass.edges})
  {
    if (*made) vkDestroyPipeline(device, *made, nullptr);
    *made = VK_NULL_HANDLE;
  }
  using namespace vk_spirv;
  const bool polygons = kind == POLYGONS;
  VkShaderModule vs = polygons ? shader(spv_poly_vert, sizeof spv_poly_vert) : shader(spv_join_vert, sizeof spv_join_vert);
  VkShaderModule fs = polygons ? shader(spv_poly_frag, sizeof spv_poly_frag)
                      : kind == JOIN ? shader(spv_join_frag, sizeof spv_join_frag)
                      : kind == BLOOM ? shader(spv_bloom_frag, sizeof spv_bloom_frag)
                      : kind == MEASURE ? shader(spv_measure_frag, sizeof spv_measure_frag)
                      : kind == BACKDROP ? shader(spv_backdrop_frag, sizeof spv_backdrop_frag)
                      : kind == TOAST ? shader(spv_toast_frag, sizeof spv_toast_frag) : shader(spv_overlay_frag, sizeof spv_overlay_frag);
  if (!vs || !fs) return false;
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr};
  stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr};
  /* poly.frag's SAMPLES: translucent HD HUD textures drawn on as many samples as their alpha says */
  const int32_t poly_samples = polygons ? this->samples : 1;
  const VkSpecializationMapEntry samples_entry{0, 0, sizeof(int32_t)};
  const VkSpecializationInfo samples_info{1, &samples_entry, sizeof poly_samples, &poly_samples};
  if (polygons) stages[1].pSpecializationInfo = &samples_info;
  using V = Model2Video::GpuVertex;
  const VkVertexInputBindingDescription binding{0, sizeof(V), VK_VERTEX_INPUT_RATE_VERTEX};
  const VkVertexInputAttributeDescription attributes[8] = {
    {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(V, x)}, {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(V, ooz)},
    {2, 0, VK_FORMAT_R32_SFLOAT, offsetof(V, order)}, {3, 0, VK_FORMAT_R32G32B32A32_SINT, offsetof(V, header)},
    {4, 0, VK_FORMAT_R16G16B16A16_SINT, offsetof(V, viewport)}, {5, 0, VK_FORMAT_R32_SINT, offsetof(V, hud)},
    {6, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(V, view)}, {7, 0, VK_FORMAT_R32_SINT, offsetof(V, sun)}};
  VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  if (polygons)
  {
    vertex.vertexBindingDescriptionCount = 1; vertex.pVertexBindingDescriptions = &binding;
    vertex.vertexAttributeDescriptionCount = 8; vertex.pVertexAttributeDescriptions = attributes;
  }
  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1; viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.polygonMode = VK_POLYGON_MODE_FILL; raster.cullMode = VK_CULL_MODE_NONE; raster.lineWidth = 1.f;
  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = polygons ? VkSampleCountFlagBits(this->samples) : VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo depth_state{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth_state.depthTestEnable = polygons; depth_state.depthWriteEnable = polygons; depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  if (kind == OVERLAY || kind == SIGHT || kind == TOAST)   /* colours already multiplied by their alpha */
  {
    blend.blendEnable = VK_TRUE; blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.srcColorBlendFactor = blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  }
  /* the polygons: their colour, and BLOOM's glow (poly.frag's o_glow) blended alike */
  VkPipelineColorBlendAttachmentState blends[2] = {blend, blend};
  VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blending.attachmentCount = polygons ? 2 : 1; blending.pAttachments = blends;
  const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = dynamic_states;
  const VkFormat formats[2] = {color_format, GLOW_FORMAT};
  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = polygons ? 2 : 1; rendering.pColorAttachmentFormats = formats;
  if (polygons) rendering.depthAttachmentFormat = DEPTH_FORMAT;
  VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  ci.pNext = &rendering; ci.stageCount = 2; ci.pStages = stages; ci.pVertexInputState = &vertex; ci.pInputAssemblyState = &assembly;
  ci.pViewportState = &viewport; ci.pRasterizationState = &raster; ci.pMultisampleState = &multisample; ci.pDepthStencilState = &depth_state;
  ci.pColorBlendState = &blending; ci.pDynamicState = &dynamic; ci.layout = pass.layout;
  bool made = make_graphics(ci, pass.pipeline);
  if (polygons && made)                            /* ALPHA BLENDING (record_3d) */
  {
    /* the checkerboard polygons' depth alone: the nearest of them in front of the rest keeps each pixel */
    blends[0].colorWriteMask = blends[1].colorWriteMask = 0;
    made = make_graphics(ci, pass.checker_depth);
    /* then that one's colour, half of it over half of what is behind; where nothing of the 3D is
     * behind, half of it with half the alpha (the join takes the picture as premultiplied) */
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blend.blendEnable = VK_TRUE; blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.srcColorBlendFactor = blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_CONSTANT_ALPHA;
    blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    blends[0] = blends[1] = blend;
    for (float &k : blending.blendConstants) k = 0.5f;
    depth_state.depthWriteEnable = VK_FALSE; depth_state.depthCompareOp = VK_COMPARE_OP_EQUAL;
    made = made && make_graphics(ci, pass.checker_blend);
    /* SMOOTH CUTOUTS: the see-through textures' edges over the picture, behind what is in front of
     * them, their colour by their alpha over what is behind (the picture's alpha alike:
     * premultiplied), their glow added; with their depth (drawn farthest first, the next edge is
     * nearer), so that ALPHA BLENDING's glass after them goes over or behind them as it should */
    {
      VkPipelineColorBlendAttachmentState over = blend, glow_add = blend;
      over.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; over.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      over.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; over.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      glow_add.srcColorBlendFactor = glow_add.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
      glow_add.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; glow_add.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      blends[0] = over; blends[1] = glow_add;
      depth_state.depthWriteEnable = VK_TRUE; depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
      made = made && make_graphics(ci, pass.edges);
    }
    /* SUN shadows: the casters' depth alone, one sample a pixel, pushed back a little from the
     * surfaces they cover so that these do not shadow themselves */
    VkShaderModule svs = shader(spv_shadow_vert, sizeof spv_shadow_vert), sfs = shader(spv_shadow_frag, sizeof spv_shadow_frag);
    VkPipelineShaderStageCreateInfo only[2] = {stages[0], stages[1]};
    only[0].module = svs; only[1].module = sfs; only[1].pSpecializationInfo = nullptr;
    VkPipelineRenderingCreateInfo depth_only{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    depth_only.depthAttachmentFormat = DEPTH_FORMAT;
    VkPipelineMultisampleStateCreateInfo one{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    one.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    raster.depthBiasEnable = VK_TRUE; raster.depthBiasConstantFactor = 2.f; raster.depthBiasSlopeFactor = 2.5f;
    depth_state.depthWriteEnable = VK_TRUE; depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendStateCreateInfo none{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    ci.pNext = &depth_only; ci.stageCount = 2; ci.pStages = only; ci.pMultisampleState = &one; ci.pColorBlendState = &none;
    made = made && svs && sfs && make_graphics(ci, pass.shadow);
    if (svs) vkDestroyShaderModule(device, svs, nullptr);
    if (sfs) vkDestroyShaderModule(device, sfs, nullptr);
    /* REAL DEPTH: the scene's nearest depth, one sample a pixel, the greater the nearer, pushed
     * back by record_3d's depth bias (the fragment shader leaves out the see-through texels) */
    ci.stageCount = 2; ci.pStages = stages;
    depth_state.depthCompareOp = VK_COMPARE_OP_GREATER;
    const VkDynamicState with_bias[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS};
    VkPipelineDynamicStateCreateInfo biased{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    biased.dynamicStateCount = 3; biased.pDynamicStates = with_bias;
    ci.pDynamicState = &biased;
    made = made && make_graphics(ci, pass.real);
  }
  vkDestroyShaderModule(device, vs, nullptr);
  vkDestroyShaderModule(device, fs, nullptr);
  if (polygons && made) made = make_scene_pipelines();
  return made;
}

/* SCENE DRAWN: the polygons' images (set 0, as poly.frag has them) and the scene's four buffers
 * for the vertex shader (set 1) */
bool VkRenderer::make_scene_layout()
{
  VkDescriptorSetLayoutBinding b[SCENE_BUFFERS]{};
  for (uint32_t i = 0; i < SCENE_BUFFERS; i++) b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  li.bindingCount = SCENE_BUFFERS; li.pBindings = b;
  if (!ok(vkCreateDescriptorSetLayout(device, &li, nullptr, &scene_set_layout), "vkCreateDescriptorSetLayout")) return false;
  VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  ai.descriptorPool = descriptors; ai.descriptorSetCount = 1; ai.pSetLayouts = &scene_set_layout;
  if (!ok(vkAllocateDescriptorSets(device, &ai, &scene_set), "vkAllocateDescriptorSets")) return false;
  const VkDescriptorSetLayout sets[2] = {passes[POLYGONS].set_layout, scene_set_layout};
  const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32 * sizeof(float)};
  VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pi.setLayoutCount = 2; pi.pSetLayouts = sets; pi.pushConstantRangeCount = 1; pi.pPushConstantRanges = &push;
  if (!ok(vkCreatePipelineLayout(device, &pi, nullptr, &scene_layout), "vkCreatePipelineLayout")) return false;
  for (int i = 0; i < SCENE_BUFFERS; i++)          /* something in each from the start */
    if (!scene_upload(i, nullptr, 0)) return false;
  return true;
}

bool VkRenderer::scene_upload(int which, const void *from, size_t bytes, size_t at, size_t keep)
{
  Buffer &b = scene_buffer[which];
  if (!b.buffer || at + bytes > b.size)
  {
    Buffer old = b;
    const size_t size = std::max<size_t>((at + bytes) + (at + bytes) / 2, 4096);
    if (!make_buffer(b, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) return false;
    memset(b.data, 0, size);
    if (old.data && keep) memcpy(b.data, old.data, std::min<size_t>(keep, size_t(old.size)));
    free_buffer(old);
    const VkDescriptorBufferInfo info{b.buffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = scene_set; w.dstBinding = uint32_t(which); w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w.pBufferInfo = &info;
    vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
  }
  if (bytes) memcpy(b.data + at, from, bytes);
  return true;
}

/* SCENE DRAWN: as the polygons' pipelines (make_pipeline), with scene.vert and no vertex buffer.
 * The depth is the board's order within a window, written by the fragment shader */
bool VkRenderer::make_scene_pipelines()
{
  for (VkPipeline &made : scene_pipeline)
  {
    if (made) vkDestroyPipeline(device, made, nullptr);
    made = VK_NULL_HANDLE;
  }
  using namespace vk_spirv;
  VkShaderModule vs = shader(spv_scene_vert, sizeof spv_scene_vert), fs = shader(spv_scene_frag, sizeof spv_scene_frag);
  VkShaderModule near_fs = shader(spv_scene_near_frag, sizeof spv_scene_near_frag);
  VkShaderModule exact_fs = shader(spv_scene_exact_frag, sizeof spv_scene_exact_frag);
  VkShaderModule cast_fs = shader(spv_scene_shadow_frag, sizeof spv_scene_shadow_frag);
  if (!vs || !fs || !near_fs || !exact_fs || !cast_fs) return false;
  const int32_t poly_samples = this->samples;
  const VkSpecializationMapEntry samples_entry{0, 0, sizeof(int32_t)};
  const VkSpecializationInfo samples_info{1, &samples_entry, sizeof poly_samples, &poly_samples};
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr};
  stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", &samples_info};
  VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.viewportCount = 1; viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.polygonMode = VK_POLYGON_MODE_FILL; raster.cullMode = VK_CULL_MODE_NONE; raster.lineWidth = 1.f;
  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = VkSampleCountFlagBits(this->samples);
  VkPipelineDepthStencilStateCreateInfo depth_state{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth_state.depthTestEnable = VK_TRUE; depth_state.depthWriteEnable = VK_TRUE; depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendAttachmentState blends[2] = {blend, blend};
  VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blending.attachmentCount = 2; blending.pAttachments = blends;
  const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = dynamic_states;
  const VkFormat formats[2] = {COLOR_FORMAT, GLOW_FORMAT};
  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = 2; rendering.pColorAttachmentFormats = formats; rendering.depthAttachmentFormat = DEPTH_FORMAT;
  VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  ci.pNext = &rendering; ci.stageCount = 2; ci.pStages = stages; ci.pVertexInputState = &vertex; ci.pInputAssemblyState = &assembly;
  ci.pViewportState = &viewport; ci.pRasterizationState = &raster; ci.pMultisampleState = &multisample; ci.pDepthStencilState = &depth_state;
  ci.pColorBlendState = &blending; ci.pDynamicState = &dynamic; ci.layout = scene_layout;
  bool made = make_graphics(ci, scene_pipeline[SCENE_PICTURE]);
  /* ALPHA BLENDING: the checkered faces' depth alone, then the one that kept each pixel, half over what is behind */
  blends[0].colorWriteMask = blends[1].colorWriteMask = 0;
  made = made && make_graphics(ci, scene_pipeline[SCENE_CHECKER_DEPTH]);
  blend.blendEnable = VK_TRUE; blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_ADD;
  blend.srcColorBlendFactor = blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_CONSTANT_ALPHA;
  blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
  blends[0] = blends[1] = blend;
  for (float &k : blending.blendConstants) k = 0.5f;
  depth_state.depthWriteEnable = VK_FALSE; depth_state.depthCompareOp = VK_COMPARE_OP_EQUAL;
  made = made && make_graphics(ci, scene_pipeline[SCENE_CHECKER_BLEND]);
  /* SMOOTH CUTOUTS: the see-through textures' edges over the picture (make_pipeline's `edges`) */
  {
    VkPipelineColorBlendAttachmentState over = blend, glow_add = blend;
    over.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; over.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    over.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; over.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    glow_add.srcColorBlendFactor = glow_add.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    glow_add.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; glow_add.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blends[0] = over; blends[1] = glow_add;
    depth_state.depthWriteEnable = VK_TRUE; depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
    made = made && make_graphics(ci, scene_pipeline[SCENE_EDGES]);
  }
  /* REAL DEPTH: the scene's nearest depth alone (make_pipeline's `real`), its own depth and not the board's order */
  stages[1].module = near_fs;
  VkPipelineRenderingCreateInfo depth_only{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  depth_only.depthAttachmentFormat = DEPTH_FORMAT;
  VkPipelineMultisampleStateCreateInfo one{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  one.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendStateCreateInfo none{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  raster.depthBiasEnable = VK_TRUE;
  depth_state.depthWriteEnable = VK_TRUE; depth_state.depthCompareOp = VK_COMPARE_OP_GREATER;
  dynamic.dynamicStateCount = 3;
  ci.pNext = &depth_only; ci.pMultisampleState = &one; ci.pColorBlendState = &none;
  made = made && make_graphics(ci, scene_pipeline[SCENE_NEAR]);
  /* REAL DEPTH between pieces: the same depth, and the group and the facing of the face that has it */
  {
    stages[1].module = exact_fs;
    VkPipelineRenderingCreateInfo with_group = depth_only;
    with_group.colorAttachmentCount = 1; with_group.pColorAttachmentFormats = &GROUP_FORMAT;
    VkPipelineColorBlendAttachmentState group{};
    group.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo one_group{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    one_group.attachmentCount = 1; one_group.pAttachments = &group;
    ci.pNext = &with_group; ci.pColorBlendState = &one_group;
    made = made && make_graphics(ci, scene_pipeline[SCENE_EXACT]);
    ci.pNext = &depth_only; ci.pColorBlendState = &none;
  }
  /* SUN shadows: the depth alone of what casts one, seen from the sun (make_pipeline's `shadow`) */
  stages[1].module = cast_fs; stages[1].pSpecializationInfo = nullptr;
  raster.depthBiasConstantFactor = 2.f; raster.depthBiasSlopeFactor = 2.5f;
  depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
  dynamic.dynamicStateCount = 2;
  made = made && make_graphics(ci, scene_pipeline[SCENE_CASTERS]);
  for (VkShaderModule m : {vs, fs, near_fs, exact_fs, cast_fs}) vkDestroyShaderModule(device, m, nullptr);
  return made;
}

bool VkRenderer::make_resources()
{
  VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  si.magFilter = si.minFilter = VK_FILTER_NEAREST;
  if (!ok(vkCreateSampler(device, &si, nullptr, &nearest), "vkCreateSampler")) return false;
  si.magFilter = si.minFilter = VK_FILTER_LINEAR;
  if (!ok(vkCreateSampler(device, &si, nullptr, &linear), "vkCreateSampler")) return false;

  const VkImageUsageFlags sampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (!make_image(sheet[0], 256, 2048, VK_FORMAT_R32_UINT, sampled) || !make_image(sheet[1], 256, 2048, VK_FORMAT_R32_UINT, sampled) ||
      !make_image(luma_image, 256, 128, VK_FORMAT_R8_UINT, sampled) || !make_image(color_image, 64, 96, VK_FORMAT_R8_UNORM, sampled) ||
      !make_image(back_image, wide_hud::WIDTH, H, COLOR_FORMAT, sampled) || !make_image(front_image, wide_hud::WIDTH, H, COLOR_FORMAT, sampled) ||
      !make_image(ref_image, wide_hud::WIDTH, H, VK_FORMAT_R32_UINT, sampled) || !make_image(palette_image, 64, 64, COLOR_FORMAT, sampled) ||
      !make_image(hud_pens_image, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, sampled) || !make_image(hud_rest_image, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, sampled) ||
      !make_image(hud_table_image, 1, 1, VK_FORMAT_R32_UINT, sampled)) return false;
  if (!make_buffer(staging, STAGING_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return false;
  memset(staging.data, 0, size_t(STAGING_BYTES));

  const VkDescriptorPoolSize size[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 48}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, SCENE_BUFFERS}};
  VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pi.maxSets = PASSES + 2; pi.poolSizeCount = 2; pi.pPoolSizes = size;   /* (SIGHT's second set, SCENE DRAWN's buffers) */
  if (!ok(vkCreateDescriptorPool(device, &pi, nullptr, &descriptors), "vkCreateDescriptorPool")) return false;
  /* SUN shadows: the map, read with the comparison (1 where nothing is nearer the sun); beyond
   * its edges, no shadow */
  if (!make_image(shadow_map, SHADOW_SIZE, SHADOW_SIZE, DEPTH_FORMAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT)) return false;
  si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  si.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
  si.compareEnable = VK_TRUE; si.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
  if (!ok(vkCreateSampler(device, &si, nullptr, &shadow_sampler), "vkCreateSampler")) return false;
  /* REAL DEPTH: its nearest depth, 1x1 until resize() */
  if (!make_image(near_depth, 1, 1, DEPTH_FORMAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT)) return false;
  if (!make_image(exact_depth, 1, 1, DEPTH_FORMAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT) ||
      !make_image(exact_group, 1, 1, GROUP_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) return false;
  /* HDR LIGHTING: the two exposures, 1 to start with; BLOOM: its images, 1x1 until resize() */
  const VkImageUsageFlags to_draw = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  for (Image &im : exposure) if (!make_image(im, 1, 1, EXPOSURE_FORMAT, to_draw | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return false;
  if (!make_image(glow, 1, 1, GLOW_FORMAT, to_draw)) return false;
  for (Image &im : bloom_image) if (!make_image(im, 1, 1, GLOW_FORMAT, to_draw)) return false;
  if (!make_layout(13, passes[POLYGONS]) || !make_layout(13, passes[JOIN]) || !make_layout(1, passes[OVERLAY]) ||
      !make_layout(2, passes[BACKDROP]) || !make_layout(4, passes[BLOOM]) || !make_layout(3, passes[MEASURE]) ||
      !make_layout(1, passes[SIGHT]) || !make_layout(1, passes[TOAST]) || !make_scene_layout()) return false;
  {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = descriptors; ai.descriptorSetCount = 1; ai.pSetLayouts = &passes[SIGHT].set_layout;
    if (!ok(vkAllocateDescriptorSets(device, &ai, &sight_set2), "vkAllocateDescriptorSets")) return false;
  }
  for (int i = 0; i < 2; i++)
  {
    bind_image(passes[POLYGONS].set, 8 + i, exposure[i], nearest); bind_image(passes[JOIN].set, 11 + i, exposure[i], nearest);
    bind_image(passes[MEASURE].set, 1 + i, exposure[i], nearest);
  }
  bind_glow();
  bind_image(passes[POLYGONS].set, 0, sheet[0], nearest); bind_image(passes[POLYGONS].set, 1, sheet[1], nearest);
  bind_image(passes[POLYGONS].set, 7, shadow_map, shadow_sampler);
  bind_image(passes[POLYGONS].set, 10, near_depth, nearest); bind_image(passes[POLYGONS].set, 11, exact_depth, nearest); bind_image(passes[POLYGONS].set, 12, exact_group, nearest);
  bind_image(passes[POLYGONS].set, 2, luma_image, nearest); bind_image(passes[POLYGONS].set, 3, color_image, nearest);
  bind_image(passes[JOIN].set, 0, back_image, stretch()); bind_image(passes[JOIN].set, 2, front_image, stretch());
  bind_image(passes[JOIN].set, 3, ref_image, nearest); bind_image(passes[JOIN].set, 4, palette_image, nearest);
  for (VkDescriptorSet set : {passes[JOIN].set, passes[POLYGONS].set})
  {
    const uint32_t first = set == passes[JOIN].set ? 5 : 4;
    bind_image(set, first, hud_pens_image, nearest); bind_image(set, first + 1, hud_rest_image, nearest);
    bind_image(set, first + 2, hud_table_image, nearest);
  }
  /* the HUD's images ready for the shaders before anything is put in them */
  begin();
  for (Image *im : {&ref_image, &palette_image, &hud_pens_image, &hud_rest_image, &hud_table_image, &shadow_map, &near_depth, &exact_depth, &exact_group, &glow, &bloom_image[0], &bloom_image[1], &bloom_image[2]})
    to_layout(*im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, false);
  for (Image &im : exposure)
  {
    to_layout(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, false);
    const VkClearColorValue one{{1.f, 1.f, 1.f, 1.f}};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1, &all);
    to_layout(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  }
  if (!submit()) return false;
  wait_gpu();
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(gpu, &props);
  const VkSampleCountFlags counts = props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts;
  sample_counts = unsigned(counts & (VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT)) | 1u;
  max_samples = (counts & VK_SAMPLE_COUNT_8_BIT) ? 8 : (counts & VK_SAMPLE_COUNT_4_BIT) ? 4 : (counts & VK_SAMPLE_COUNT_2_BIT) ? 2 : 1;
  printf("vulkan: MSAA%s%s%s\n", (sample_counts & 2) ? " 2x" : "", (sample_counts & 4) ? " 4x" : "", (sample_counts & 8) ? " 8x" : "");
  /* the polygons' pipelines are made for the samples MSAA asks for (want_samples set before
   * start()), not for none and then again at the first picture (resize) */
  samples = want_samples > 1 ? msaa_samples(want_samples, sample_counts) : 1;
  return true;                                     /* (the pipelines: start()) */
}

void VkRenderer::bind_glow()
{
  bind_image(passes[JOIN].set, 8, glow, linear);
  bind_image(passes[JOIN].set, 9, bloom_image[2], linear); bind_image(passes[JOIN].set, 10, bloom_image[0], linear);
  bind_image(passes[BLOOM].set, 0, glow, linear);
  for (int i = 0; i < 3; i++) bind_image(passes[BLOOM].set, 1 + i, bloom_image[i], linear);
}

void VkRenderer::set_smooth(bool on)
{
  if (on == smooth) return;
  smooth = on;
  if (!device) return;
  vkDeviceWaitIdle(device);
  bind_image(passes[JOIN].set, 0, back_image, stretch()); bind_image(passes[JOIN].set, 2, front_image, stretch());
  if (target.view) bind_image(passes[JOIN].set, 1, target, stretch());
}

void VkRenderer::set_vsync(bool on)
{
  if (on != vsync) swap_stale = true;
  vsync = on;
}

void VkRenderer::set_lean_queue(bool on)
{
  if (on != lean_queue && vsync) swap_stale = true;
  lean_queue = on;
}

bool VkRenderer::set_overlay(const uint32_t *px, int w, int h, int from, int to)
{
  overlay_on = px != nullptr && w > 0 && h > 0;
  if (!overlay_on) return true;
  wait_gpu();
  if (overlay_image.w != w || overlay_image.h != h)
  {
    from = -1;
    vkDeviceWaitIdle(device);
    free_image(overlay_image); free_buffer(overlay_staging);
    if (!make_image(overlay_image, w, h, COLOR_FORMAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !make_buffer(overlay_staging, VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return overlay_on = false;
    bind_image(passes[OVERLAY].set, 0, overlay_image, nearest);
  }
  if (from < 0 || to > h || from > to) from = 0, to = h;
  memcpy(static_cast<uint8_t *>(overlay_staging.data) + size_t(from) * w * 4, px + size_t(from) * w, size_t(to - from) * w * 4);
  return overlay_new = true;
}

bool VkRenderer::set_sight(int player, const uint32_t *px, int w, int h)
{
  player &= 1;
  sight_ok[player] = false;
  if (!px || w <= 0 || h <= 0 || !device) return true;
  if (sight_image[player].w != w || sight_image[player].h != h)
  {
    vkDeviceWaitIdle(device);
    free_image(sight_image[player]); free_buffer(sight_staging[player]);
    if (!make_image(sight_image[player], w, h, COLOR_FORMAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !make_buffer(sight_staging[player], VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return false;
    bind_image(player ? sight_set2 : passes[SIGHT].set, 0, sight_image[player], nearest);
  }
  else wait_gpu();                                 /* (the staging buffer may still be read) */
  memcpy(sight_staging[player].data, px, size_t(w) * h * 4);
  sight_new[player] = true;
  return sight_ok[player] = true;
}

bool VkRenderer::set_toast(const uint32_t *px, const toast_motion::Box &box, double from)
{
  toast_ok = false;
  if (!px || box.w <= 0 || box.h <= 0 || !device) return true;
  if (toast_image.w != box.w || toast_image.h != box.h)
  {
    vkDeviceWaitIdle(device);
    free_image(toast_image); free_buffer(toast_staging);
    if (!make_image(toast_image, box.w, box.h, COLOR_FORMAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !make_buffer(toast_staging, VkDeviceSize(box.w) * box.h * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return false;
    bind_image(passes[TOAST].set, 0, toast_image, nearest);
  }
  else wait_gpu();                                 /* (the staging buffer may still be read) */
  memcpy(toast_staging.data, px, size_t(box.w) * box.h * 4);
  toast_box = box; toast_from = from;
  toast_new = true;
  return toast_ok = true;
}

bool VkRenderer::set_hud(const hud_pack::Pack &pack)
{
  if (!device || pack.empty()) return false;
  vkDeviceWaitIdle(device);
  free_image(hud_pens_image); free_image(hud_rest_image); free_image(hud_table_image);
  hud_levels = 0;
  const int levels = pack.levels(), tw = 256, th = int((pack.table().size() + 255) / 256);
  const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  std::vector<VkDeviceSize> at_pens, at_rest;
  VkDeviceSize bytes = 0;
  for (int l = 0; l < levels; l++)
  {
    const VkDeviceSize n = VkDeviceSize(pack.width(l)) * VkDeviceSize(pack.height(l)) * 4;
    at_pens.push_back(bytes); at_rest.push_back(bytes + n); bytes += 2 * n;
  }
  const VkDeviceSize at_table = bytes;
  bytes += VkDeviceSize(tw) * VkDeviceSize(th) * 4;
  Buffer up;
  bool fine = make_image(hud_pens_image, pack.width(0), pack.height(0), VK_FORMAT_R8G8B8A8_UNORM, usage, VK_IMAGE_ASPECT_COLOR_BIT, 1, levels) &&
              make_image(hud_rest_image, pack.width(0), pack.height(0), VK_FORMAT_R8G8B8A8_UNORM, usage, VK_IMAGE_ASPECT_COLOR_BIT, 1, levels) &&
              make_image(hud_table_image, tw, th, VK_FORMAT_R32_UINT, usage) && make_buffer(up, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
  if (fine)
  {
    for (int l = 0; l < levels; l++)
    {
      memcpy(up.data + at_pens[size_t(l)], pack.pens(l).data(), pack.pens(l).size() * 4);
      memcpy(up.data + at_rest[size_t(l)], pack.rest(l).data(), pack.rest(l).size() * 4);
    }
    memset(up.data + at_table, 0, size_t(tw) * size_t(th) * 4);
    memcpy(up.data + at_table, pack.table().data(), pack.table().size() * 4);
    begin();
    upload_levels(hud_pens_image, at_pens, up.buffer); upload_levels(hud_rest_image, at_rest, up.buffer);
    upload(hud_table_image, at_table, up.buffer);
    fine = submit();
    wait_gpu();
  }
  free_buffer(up);
  if (!fine)
  {
    printf("vulkan: the HD HUD's pictures do not fit\n");
    free_image(hud_pens_image); free_image(hud_rest_image); free_image(hud_table_image);
    make_image(hud_pens_image, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, usage); make_image(hud_rest_image, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, usage);
    make_image(hud_table_image, 1, 1, VK_FORMAT_R32_UINT, usage);
    begin();
    for (Image *im : {&hud_pens_image, &hud_rest_image, &hud_table_image}) to_layout(*im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, false);
    submit(); wait_gpu();
  }
  for (VkDescriptorSet set : {passes[JOIN].set, passes[POLYGONS].set})
  {
    const uint32_t first = set == passes[JOIN].set ? 5 : 4;
    bind_image(set, first, hud_pens_image, nearest); bind_image(set, first + 1, hud_rest_image, nearest);
    bind_image(set, first + 2, hud_table_image, nearest);
  }
  if (!fine) return false;
  hud_levels = levels; hud_scale = pack.scale(); hud_atlas_w = float(pack.width(0)) / pack.scale();
  return true;
}

bool VkRenderer::set_backdrop(const uint32_t *px, int w, int h)
{
  if (!device || !px || w < 8 || h < 8) return false;
  vkDeviceWaitIdle(device);
  free_image(backdrop_image); free_image(backdrop_small); free_buffer(backdrop_staging);
  const int sw = w / 8, sh = h / 8;
  const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (!make_image(backdrop_image, w, h, COLOR_FORMAT, usage) || !make_image(backdrop_small, sw, sh, COLOR_FORMAT, usage) ||
      !make_buffer(backdrop_staging, VkDeviceSize(w) * h * 4 + VkDeviceSize(sw) * sh * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return false;
  memcpy(backdrop_staging.data, px, size_t(w) * h * 4);
  uint32_t *small = reinterpret_cast<uint32_t *>(backdrop_staging.data + size_t(w) * h * 4);
  for (int y = 0; y < sh; y++)
    for (int x = 0; x < sw; x++)
    {
      uint32_t sum[3] = {0, 0, 0};
      for (int v = 0; v < 8; v++)
        for (int u = 0; u < 8; u++)
        {
          const uint32_t c = px[size_t(y * 8 + v) * w + x * 8 + u];
          for (int m = 0; m < 3; m++) sum[m] += (c >> (16 - 8 * m)) & 0xff;
        }
      small[size_t(y) * sw + x] = 0xff000000u | (sum[0] / 64) << 16 | (sum[1] / 64) << 8 | sum[2] / 64;
    }
  bind_image(passes[BACKDROP].set, 0, backdrop_image, linear);
  bind_image(passes[BACKDROP].set, 1, backdrop_small, linear);
  return backdrop_new = true;
}

void VkRenderer::free_swapchain()
{
  for (VkImageView v : swap_views) vkDestroyImageView(device, v, nullptr);
  for (VkSemaphore s : rendered) vkDestroySemaphore(device, s, nullptr);
  swap_views.clear(); rendered.clear(); swap_images.clear();
  if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
  swapchain = VK_NULL_HANDLE;
}

bool VkRenderer::make_swapchain()
{
  vkDeviceWaitIdle(device);
  busy = false; vkResetFences(device, 1, &fence);
  swap_stale = false;
  VkSurfaceCapabilitiesKHR caps;
  if (!ok(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR")) return false;
  VkExtent2D want = caps.currentExtent;
  if (want.width == UINT32_MAX)
  {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    want.width = std::clamp(uint32_t(w), caps.minImageExtent.width, caps.maxImageExtent.width);
    want.height = std::clamp(uint32_t(h), caps.minImageExtent.height, caps.maxImageExtent.height);
  }
  if (want.width == 0 || want.height == 0) { free_swapchain(); extent = {}; return true; }

  uint32_t n = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(n);
  vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, formats.data());
  if (formats.empty()) { printf("vulkan: the window has no picture format\n"); return false; }
  VkSurfaceFormatKHR format = formats[0];
  for (const VkSurfaceFormatKHR &f : formats)                  /* colours go out as the board made them: no sRGB conversion */
    if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) { format = f; break; }
  vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &n, nullptr);
  std::vector<VkPresentModeKHR> modes(n);
  vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &n, modes.data());
  /* the sound card paces the game, not the monitor: show at once, without waiting for it,
   * unless VSYNC asks for whole pictures */
  VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
  if (!vsync)
  {
    for (VkPresentModeKHR m : modes) if (m == VK_PRESENT_MODE_MAILBOX_KHR) mode = m;
    for (VkPresentModeKHR m : modes) if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = m;
  }

  VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  ci.surface = surface;
  ci.minImageCount = std::max(caps.minImageCount + (vsync && lean_queue ? 0u : 1u), 2u);
  if (caps.maxImageCount && ci.minImageCount > caps.maxImageCount) ci.minImageCount = caps.maxImageCount;
  ci.imageFormat = format.format; ci.imageColorSpace = format.colorSpace; ci.imageExtent = want; ci.imageArrayLayers = 1;
  swap_readable = caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT;          /* for pictures of the window */
  swap_writable = caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT;          /* for the wait picture (show_wait) */
  ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (swap_readable ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0) | (swap_writable ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : 0);
  ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; ci.preTransform = caps.currentTransform;
  ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (!(caps.supportedCompositeAlpha & ci.compositeAlpha))
    for (uint32_t bit = 1; bit <= 8; bit <<= 1) if (caps.supportedCompositeAlpha & bit) { ci.compositeAlpha = VkCompositeAlphaFlagBitsKHR(bit); break; }
  ci.presentMode = mode; ci.clipped = VK_TRUE; ci.oldSwapchain = swapchain;
  VkSwapchainKHR made = VK_NULL_HANDLE;
  if (!ok(vkCreateSwapchainKHR(device, &ci, nullptr, &made), "vkCreateSwapchainKHR")) return false;
  free_swapchain();
  swapchain = made; swap_format = format.format; extent = want;

  vkGetSwapchainImagesKHR(device, swapchain, &n, nullptr);
  swap_images.resize(n);
  vkGetSwapchainImagesKHR(device, swapchain, &n, swap_images.data());
  for (VkImage image : swap_images)
  {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = swap_format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    VkSemaphore sem = VK_NULL_HANDLE;
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (!ok(vkCreateImageView(device, &vi, nullptr, &view), "vkCreateImageView") || !ok(vkCreateSemaphore(device, &si, nullptr, &sem), "vkCreateSemaphore")) return false;
    swap_views.push_back(view); rendered.push_back(sem);
  }
  if (starting && !wait_started) start_wait();     /* (start-up: the window can show the wait now) */
  if (join_format != swap_format)
  {
    for (int kind : {JOIN, OVERLAY, BACKDROP, SIGHT, TOAST})
      if (!make_pipeline(kind, swap_format)) return false;
    join_format = swap_format;
  }
  return true;
}

bool VkRenderer::resize(int s, int sides)
{
  const int n = want_samples > 1 ? msaa_samples(want_samples, sample_counts) : 1;
  const bool sized = bloom > 0.f;                  /* BLOOM: its glow the picture's size */
  if (s == scale && n == samples && sides == wide && sized == glow_sized) return true;
  wide = sides;
  const int across = W + 2 * wide;                 /* wide screen: the sides too */
  vkDeviceWaitIdle(device);
  free_image(target); free_image(depth); free_image(target_ms); free_image(near_depth); free_image(exact_depth); free_image(exact_group);
  free_image(glow); free_image(glow_ms);
  for (Image &im : bloom_image) free_image(im);
  glow_sized = false; glow_now = false;
  scale = 0; have_3d = false; pending_3d = false;
  if (n != samples)                                /* the polygons' pipeline is made for a number of samples */
  {
    samples = n;
    if (!make_pipeline(POLYGONS, COLOR_FORMAT)) return false;
  }
  if (!make_image(target, across * s, H * s, COLOR_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ||
      !make_image(depth, across * s, H * s, DEPTH_FORMAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, samples) ||
      (samples > 1 && !make_image(target_ms, across * s, H * s, COLOR_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, samples))) return false;
  if (!make_image(near_depth, across * s, H * s, DEPTH_FORMAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT)) return false;
  if (!make_image(exact_depth, across * s, H * s, DEPTH_FORMAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT) ||
      !make_image(exact_group, across * s, H * s, GROUP_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) return false;
  bind_image(passes[POLYGONS].set, 10, near_depth, nearest); bind_image(passes[POLYGONS].set, 11, exact_depth, nearest); bind_image(passes[POLYGONS].set, 12, exact_group, nearest);
  bind_image(passes[JOIN].set, 1, target, stretch());
  bind_image(passes[MEASURE].set, 0, target, linear);
  /* BLOOM: the glow as the polygons write it, and the half size images it is blurred in */
  const VkImageUsageFlags to_draw = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  if (!make_image(glow, sized ? across * s : 1, sized ? H * s : 1, GLOW_FORMAT, to_draw) ||
      (sized && samples > 1 && !make_image(glow_ms, across * s, H * s, GLOW_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, samples))) return false;
  for (Image &im : bloom_image)
    if (!make_image(im, sized ? (across + 1) / 2 : 1, sized ? H / 2 : 1, GLOW_FORMAT, to_draw)) return false;
  begin();
  for (Image *im : {&glow, &bloom_image[0], &bloom_image[1], &bloom_image[2]}) to_layout(*im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, false);
  if (!submit()) return false;
  wait_gpu();
  bind_glow();
  glow_sized = sized;
  scale = s;
  return true;
}

void VkRenderer::stage_sheets(const Model2Video &v, const uint32_t *tex0, const uint32_t *tex1, const uint8_t *luma)
{
  sheets_new = true;
  memcpy(staging.data + AT_SHEET0, tex0, size_t(SHEET_BYTES));
  memcpy(staging.data + AT_SHEET1, tex1, size_t(SHEET_BYTES));
  memcpy(staging.data + AT_LUMA, luma, 256 * 128);
  uint8_t *lut = staging.data + AT_COLOR;          /* colour level and luma to gamma-corrected intensity */
  for (int ch = 0; ch < 3; ch++)
    for (int level = 0; level < 32; level++)
      for (int l = 0; l < 64; l++)
        lut[(ch * 32 + level) * 64 + l] = v.m_gamma_table[v.m_colorxlat[ch * 0x2000 + level * 256 + l] & 0xff];
}

/* SCENE DRAWN: the list as objects, and the faces of the models not yet on the card */
bool VkRenderer::draw_scene(const Model2Video &v, const uint32_t *tex0, const uint32_t *tex1, const uint8_t *luma, float t, bool again)
{
  /* MOTION SMOOTH: a picture between two lists is the list's objects again, another part of the
   * way from where they were (scene.vert, sc.y): nothing to make or to send for it */
  scene_t = t;
  measure_now = !again;
  const bool listed = again && have_3d && scene_listed && (scene.between || !(t < 1.f));
  if (!listed)
  {
    v.export_scene(scene, t < 1.f);
    /* SMOOTH CUTOUTS: the objects with see-through textures from the farthest to the nearest, as
     * a renderer of today sorts what it blends (the usual path: polygon by polygon, in the
     * board's order) */
    scene_far_first.clear();
    if (soft_edges && scene.cutouts)
    {
      for (uint32_t i = 0; i < scene.instances.size(); i++)
        if (scene.instances[i].flags & scene::GpuInstance::CUTOUTS) scene_far_first.push_back(i);
      std::stable_sort(scene_far_first.begin(), scene_far_first.end(), [this](uint32_t a, uint32_t b) { return scene.instances[a].matrix[3][2] > scene.instances[b].matrix[3][2]; });
    }
  }
  scene_listed = true;
  const std::vector<scene::GpuFace> &faces = v.scene_faces();
  drawn = scene.gone_from;                         /* (after them: objects of which only the shadow is left) */
  checker_from = drawn; shadow_from = near_from = near_to = edge_from = edge_to = 0;
  shadow_now = false;
  near_now = real_depth;
  have_3d = drawn != 0;
  pending_3d = false;
  /* SUN shadows: what the map has to cover and what casts them are the list's objects themselves
   * (fit_shadow; record_3d: seen from the sun, each where it is at that moment): no polygon to
   * make or to send for them */
  vertices.clear();
  shadow_first = shadow_from = 0;
  if (!have_3d) return true;
  shadow_now = sun_shadows && fit_shadow(v, t, 0, 0);
  if (listed) return pending_3d = true;
  wait_gpu();
  if (faces.size() < scene_faces_up) scene_faces_up = 0;   /* (another game's: all again) */
  if (faces.size() > scene_faces_up)
  {
    const size_t each = sizeof(scene::GpuFace);
    if (!scene_upload(SCENE_FACES, faces.data() + scene_faces_up, (faces.size() - scene_faces_up) * each, scene_faces_up * each, scene_faces_up * each)) return false;
    scene_faces_up = faces.size();
  }
  if (!scene_upload(SCENE_INSTANCES, scene.instances.data(), scene.instances.size() * sizeof(scene::GpuInstance)) ||
      !scene_upload(SCENE_FRAME, scene.frame.data(), scene.frame.size() * sizeof(float)) ||
      !scene_upload(SCENE_TABLES, scene.tables.data(), scene.tables.size() * sizeof(uint32_t))) return false;
  if (!again) stage_sheets(v, tex0, tex1, luma);
  return pending_3d = true;
}

bool VkRenderer::draw_3d(const Model2Video &v, const uint32_t *tex0, const uint32_t *tex1, const uint8_t *luma, float t, bool again)
{
  scene_now = scene_draw && v.m_scene_listed;
  if (scene_now) return draw_scene(v, tex0, tex1, luma, t, again);
  scene_listed = false;
  shadow_first = 0;
  v.export_polygons(vertices, t);
  drawn = vertices.size();
  checker_from = drawn;
  if (smooth_checker)                              /* ALPHA BLENDING: the checkerboard polygons after the rest */
  {
    /* (the depth is the draw order, so the order they are given in does not change the picture) */
    using V = Model2Video::GpuVertex;
    std::vector<V> &later = checker_vertices;
    later.clear();
    size_t kept = 0;
    for (size_t i = 0; i + 3 <= drawn; i += 3)
    {
      const bool checker = (vertices[i].header & 0x8000) != 0;
      for (size_t k = i; k < i + 3; k++)
        if (checker) later.push_back(vertices[k]); else vertices[kept++] = vertices[k];
    }
    checker_from = kept;
    std::copy(later.begin(), later.end(), vertices.begin() + std::ptrdiff_t(kept));
  }
  shadow_from = drawn;
  if (sun_shadows) { v.export_casters(vertices, t); shadow_from = vertices.size(); }
  near_from = near_to = vertices.size();           /* REAL DEPTH: the scene's polygons but its sprites, again */
  if (real_depth)
  {
    for (size_t i = 0; i + 3 <= drawn; i += 3)
      if ((vertices[i].sun & Model2Video::GpuVertex::REAL) != 0 && (vertices[i].header & 0x8000) == 0)
        for (size_t k = i; k < i + 3; k++) vertices.push_back(vertices[k]);
    near_to = vertices.size();
  }
  edge_from = edge_to = vertices.size();           /* SMOOTH CUTOUTS: the scene's see-through textures, farthest first */
  if (soft_edges)
  {
    using V = Model2Video::GpuVertex;
    std::vector<size_t> &soft = edge_triangles;
    soft.clear();
    for (size_t i = 0; i + 3 <= checker_from; i += 3)
    {
      const V &p = vertices[i];
      if ((p.header & 0xe000) == 0x6000 && (p.sun & V::SCENE) != 0 && p.hud == 0) soft.push_back(i);
    }
    std::stable_sort(soft.begin(), soft.end(), [this](size_t a, size_t b) { return vertices[a].order > vertices[b].order; });
    for (size_t i : soft)
      for (size_t k = i; k < i + 3; k++) vertices.push_back(vertices[k]);
    edge_to = vertices.size();
  }
  near_now = near_to > near_from;
  shadow_now = sun_shadows && fit_shadow(v, t, drawn, drawn);
  measure_now = !again;                            /* HDR LIGHTING: a new list's picture is measured */
  have_3d = drawn != 0;
  pending_3d = false;
  if (!have_3d) return true;                       /* as the rasterizer: an empty list leaves no 3D picture */
  wait_gpu();
  const VkDeviceSize bytes = vertices.size() * sizeof(vertices[0]);
  if (bytes > vertex_buffer.size)
  {
    free_buffer(vertex_buffer);
    if (!make_buffer(vertex_buffer, bytes + bytes / 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) return false;
  }
  memcpy(vertex_buffer.data, vertices.data(), size_t(bytes));
  if (again) return pending_3d = true;
  stage_sheets(v, tex0, tex1, luma);
  return pending_3d = true;
}

void VkRenderer::record_scene(int pipeline, const float *push, size_t first, size_t end, int32_t only)
{
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, scene_pipeline[pipeline]);
  const VkDescriptorSet sets[2] = {passes[POLYGONS].set, scene_set};
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, scene_layout, 0, 2, sets, 0, nullptr);
  vkCmdPushConstants(cmd, scene_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32 * sizeof(float), push);
  const auto draw = [&](size_t i) {
    vkCmdDraw(cmd, uint32_t(scene.instances[i].faces) * FACE_VERTICES, 1, uint32_t(scene.instances[i].first_face) * FACE_VERTICES, uint32_t(i));
  };
  if (pipeline == SCENE_CASTERS)   /* SUN shadows: what casts one, those of which only the shadow is left too */
  {
    for (size_t i = first; i < end; i++)
      if (scene.instances[i].cast > 0.f) draw(i);
  }
  else if (!only)
  {
    for (size_t i = first; i < end; i++)
      if (!(scene.instances[i].flags & scene::GpuInstance::GONE)) draw(i);
  }
  else   /* SMOOTH CUTOUTS: farthest first (scene_far_first), the next one's edges over them */
    for (uint32_t i : scene_far_first)
      if (i >= first && i < end && (scene.instances[i].flags & only) != 0) draw(i);
}

bool VkRenderer::fit_shadow(const Model2Video &v, float t, size_t receivers, size_t casters)
{
  float f[3], up[3], origin[3];
  if (!v.sun_shadow_direction(f, t) || !v.sun_shadow_world(up, origin, t)) return false;
  /* the map's axes: across the sun's light (r level with the ground, u) and along it (f, away
   * from the sun); all three fixed in the world, as the sun is */
  float r[3] = {up[1] * f[2] - up[2] * f[1], up[2] * f[0] - up[0] * f[2], up[0] * f[1] - up[1] * f[0]};
  const float lr = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
  if (!(lr > 1e-3f)) return false;   /* (the sun straight overhead) */
  for (float &c : r) c /= lr;
  const float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
  float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
  const auto map = [&](const float *p, float *q) {
    q[0] = r[0] * p[0] + r[1] * p[1] + r[2] * p[2], q[1] = u[0] * p[0] + u[1] * p[1] + u[2] * p[2], q[2] = f[0] * p[0] + f[1] * p[1] + f[2] * p[2];
  };
  for (size_t i = 0; i < receivers; i++)           /* what receives the shadows, near enough */
  {
    const Model2Video::GpuVertex &d = vertices[i];
    if (!(d.sun & 0x100) || d.view[2] > shadow_range) continue;
    float q[3];
    map(d.view, q);
    for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], q[k]), hi[k] = std::max(hi[k], q[k]);
  }
  /* SCENE DRAWN: what the map has to cover is what the camera sees of the lit objects as far as
   * the shadows reach: its window's pyramid from the eye to shadow_range, and no more of it than
   * the boxes around those objects hold. From the list's objects alone, no polygon placed */
  if (scene_now)
  {
    float box_lo[3] = {1e30f, 1e30f, 1e30f}, box_hi[3] = {-1e30f, -1e30f, -1e30f};
    float x0 = 0.f, x1 = 0.f, y0 = 0.f, y1 = 0.f;   /* the pyramid's sides: x and y over z */
    bool lit = false;
    for (size_t i = 0; i < scene.gone_from && i < scene.instances.size() && i < scene.boxes.size(); i++)
    {
      const scene::GpuInstance &g = scene.instances[i];
      if (!(g.flags & scene::GpuInstance::SUN_WINDOW) || (g.flags & scene::GpuInstance::GONE) || !(g.cast > 0.f)) continue;
      if (g.view_focus[0] == 0.f || g.view_focus[1] == 0.f || g.side[0] == 0.f || g.side[1] == 0.f || g.side[2] == 0.f || g.side[3] == 0.f) continue;
      const float left = g.side_z[0] / g.side[0] / g.view_focus[0], right = -g.side_z[1] / g.side[1] / g.view_focus[0];
      const float top = -g.side_z[2] / g.side[2] / g.view_focus[1], bottom = g.side_z[3] / g.side[3] / g.view_focus[1];
      x0 = lit ? std::min(x0, -left) : -left, x1 = lit ? std::max(x1, right) : right;
      y0 = lit ? std::min(y0, -bottom) : -bottom, y1 = lit ? std::max(y1, top) : top;
      lit = true;
      const std::array<float, 6> &b = scene.boxes[i];
      for (int c = 0; c < 8; c++)
      {
        const float p[3] = {b[c & 1 ? 3 : 0], b[c & 2 ? 4 : 1], b[c & 4 ? 5 : 2]};
        float at[3], q[3];
        for (int k = 0; k < 3; k++) at[k] = p[0] * g.matrix[0][k] + p[1] * g.matrix[1][k] + p[2] * g.matrix[2][k] + g.matrix[3][k];
        map(at, q);
        for (int k = 0; k < 3; k++) box_lo[k] = std::min(box_lo[k], q[k]), box_hi[k] = std::max(box_hi[k], q[k]);
      }
    }
    if (!lit) return false;
    for (int k = 0; k < 3; k++) lo[k] = 1e30f, hi[k] = -1e30f;
    for (int c = 0; c < 5; c++)
    {
      const float z = c < 4 ? shadow_range : 0.f;
      const float at[3] = {(c & 1 ? x1 : x0) * z, (c & 2 ? y1 : y0) * z, z};
      float q[3];
      map(at, q);
      for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], q[k]), hi[k] = std::max(hi[k], q[k]);
    }
    for (int k = 0; k < 3; k++) lo[k] = std::max(lo[k], box_lo[k]), hi[k] = std::min(hi[k], box_hi[k]);
  }
  /* the casters over it, nearer the sun (those out of the picture too) */
  float cast_lo = 1e30f;
  for (size_t i = casters; i + 3 <= shadow_from; i += 3)
  {
    float t0[2] = {1e30f, 1e30f}, t1[2] = {-1e30f, -1e30f}, near_sun = 1e30f;
    bool caster = true;
    for (size_t k = i; k < i + 3; k++)
    {
      caster = caster && (vertices[k].sun & 0x200);
      float q[3];
      map(vertices[k].view, q);
      for (int j = 0; j < 2; j++) t0[j] = std::min(t0[j], q[j]), t1[j] = std::max(t1[j], q[j]);
      near_sun = std::min(near_sun, q[2]);
    }
    if (caster && t1[0] >= lo[0] && t0[0] <= hi[0] && t1[1] >= lo[1] && t0[1] <= hi[1]) cast_lo = std::min(cast_lo, near_sun);
  }
  /* SCENE DRAWN: the objects that cast, by the box around each one's faces (where it is, and
   * between two lists where it was too) */
  if (scene_now)
    for (size_t i = 0; i < scene.instances.size() && i < scene.boxes.size(); i++)
    {
      const scene::GpuInstance &g = scene.instances[i];
      if (!(g.cast > 0.f)) continue;
      const std::array<float, 6> &b = scene.boxes[i];
      const bool moved = t < 1.f && (int(g.motion) == scene::GpuInstance::BETWEEN || int(g.motion) == scene::GpuInstance::SHADOW_BETWEEN) && g.view_focus_was[0] != 0.f && g.view_focus_was[1] != 0.f;
      float t0[2] = {1e30f, 1e30f}, t1[2] = {-1e30f, -1e30f}, near_sun = 1e30f;
      for (int c = 0; c < 8; c++)
      {
        const float p[3] = {b[c & 1 ? 3 : 0], b[c & 2 ? 4 : 1], b[c & 4 ? 5 : 2]};
        for (int when = 0; when < (moved ? 2 : 1); when++)
        {
          float at[3], q[3];
          if (when == 0)
            for (int k = 0; k < 3; k++) at[k] = p[0] * g.matrix[0][k] + p[1] * g.matrix[1][k] + p[2] * g.matrix[2][k] + g.matrix[3][k];
          else
            for (int k = 0; k < 3; k++)
              at[k] = (p[0] * g.was[k][0] + p[1] * g.was[k][1] + p[2] * g.was[k][2] + g.was[k][3]) / (k < 2 ? g.view_focus_was[k] : 1.f);
          map(at, q);
          for (int j = 0; j < 2; j++) t0[j] = std::min(t0[j], q[j]), t1[j] = std::max(t1[j], q[j]);
          near_sun = std::min(near_sun, q[2]);
        }
      }
      if (t1[0] >= lo[0] && t0[0] <= hi[0] && t1[1] >= lo[1] && t0[1] <= hi[1]) cast_lo = std::min(cast_lo, near_sun);
    }
  if (!(lo[0] < hi[0] && lo[1] < hi[1])) return false;
  /* steady in the world: a square map of one size (one that changed with what is seen, from one
   * step to the next, drew every shadow's edge anew when it did), larger only when what is seen
   * needs more (a wider picture), with its texels on a grid fixed in the world (from its origin):
   * a shadow's edge falls on the same texels while the camera moves and turns, instead of
   * crawling over them */
  const float need = std::max(hi[0] - lo[0], hi[1] - lo[1]);
  if (shadow_size < shadow_range * SHADOW_SPAN) shadow_size = shadow_range * SHADOW_SPAN;
  if (shadow_size < need) shadow_size = need * 1.1f;
  float o[3];
  map(origin, o);
  const float texel = shadow_size / float(SHADOW_SIZE);
  for (int k = 0; k < 2; k++)
  {
    const float mid = o[k] + std::round(((lo[k] + hi[k]) * 0.5f - o[k]) / texel) * texel;
    lo[k] = mid - shadow_size * 0.5f, hi[k] = mid + shadow_size * 0.5f;
  }
  /* along the light: from the casters nearest the sun to the receivers farthest from it, in
   * steps of 16 from the origin, so that the depth's steps stay put too */
  lo[2] = std::min(lo[2], cast_lo) - 1.f;
  lo[2] = o[2] + std::floor((lo[2] - o[2]) / 16.f) * 16.f;
  hi[2] = o[2] + std::ceil((hi[2] + 1.f - o[2]) / 16.f) * 16.f;
  const float thick = std::max(hi[2] - lo[2], 16.f);
  const float sx = 2.f / (hi[0] - lo[0]), sy = 2.f / (hi[1] - lo[1]), sz = 1.f / thick;
  float *m = shadow_matrix;
  for (int k = 0; k < 3; k++) m[k] = r[k] * sx, m[4 + k] = u[k] * sy, m[8 + k] = f[k] * sz;
  /* a receiver a tenth of a unit nearer the sun than it is: its own depth does not shade it */
  m[3] = -(lo[0] + hi[0]) * 0.5f * sx; m[7] = -(lo[1] + hi[1]) * 0.5f * sy; m[11] = -lo[2] * sz + 0.1f * sz;
  return true;
}

void VkRenderer::record_3d()
{
  pending_3d = false;
  /* (the sheets as draw_3d() staged them: the same ones for the pictures between two lists) */
  if (sheets_new) { upload(sheet[0], AT_SHEET0); upload(sheet[1], AT_SHEET1); upload(luma_image, AT_LUMA); upload(color_image, AT_COLOR); }
  sheets_new = false;
  const bool hdr_now = hdr && fx_scene;
  glow_now = glow_sized && bloom > 0.f && fx_scene;
  exposure_drawn = exposure_slot;
  /* (SCENE DRAWN: the shader tells the checkered faces from the rest, there may be none) */
  const bool see_through = scene_now ? smooth_checker : checker_from < drawn;
  float push[32] = {float(scale), hud_on && hud_levels ? hud_scale : 0.f, hud_atlas_w, see_through ? 1.f : 0.f,
                    shadow_now ? 1.f : 0.f, shadow_strength, 1.f / float(SHADOW_SIZE), shadow_range};
  std::copy(shadow_matrix, shadow_matrix + 12, push + 8);
  push[20] = hdr_now ? 1.f : 0.f; push[21] = glow_now ? 1.f : 0.f; push[22] = float(exposure_slot);
  push[24] = near_now ? 2.f : 0.f;                 /* REAL DEPTH: its nearest depth first */
  push[29] = scene_now ? scene_t : 1.f;            /* SCENE DRAWN: how far from the previous list */
  push[25] = texture_filter ? 1.f : 0.f;           /* TEXTURE FILTERING */
  /* SMOOTH CUTOUTS: the picture first, only what is wholly drawn of them (SCENE DRAWN: the shader picks them) */
  const bool edges_now = scene_now ? !scene_far_first.empty() : edge_to > edge_from;
  push[26] = edges_now ? 1.f : 0.f;
  push[27] = edge_width;
  const uint32_t push_bytes = 28 * sizeof(float);  /* (the last 4: SCENE DRAWN's, record_scene) */
  const VkDeviceSize zero = 0;
  if (shadow_now)                                  /* SUN shadows: the casters seen from the sun */
  {
    to_layout(shadow_map, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, false);
    VkRenderingAttachmentInfo sz{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    sz.imageView = shadow_map.view; sz.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    sz.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; sz.storeOp = VK_ATTACHMENT_STORE_OP_STORE; sz.clearValue.depthStencil = {1.f, 0};
    VkRenderingInfo si{VK_STRUCTURE_TYPE_RENDERING_INFO};
    si.renderArea = {{0, 0}, {uint32_t(SHADOW_SIZE), uint32_t(SHADOW_SIZE)}}; si.layerCount = 1; si.pDepthAttachment = &sz;
    vkCmdBeginRendering(cmd, &si);
    set_area(0, 0, SHADOW_SIZE, SHADOW_SIZE, SHADOW_SIZE, SHADOW_SIZE);
    if (scene_now)                                 /* SCENE DRAWN: the objects' faces themselves (scene.vert) */
    {
      push[28] = 3.f;
      record_scene(SCENE_CASTERS, push, 0, scene.instances.size());
      push[28] = 0.f;
    }
    else
    {
      const Pass &p = passes[POLYGONS];
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.shadow);
      vkCmdPushConstants(cmd, p.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, push_bytes, push);
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertex_buffer.buffer, &zero);
      vkCmdDraw(cmd, uint32_t(shadow_from - shadow_first), 1, uint32_t(shadow_first), 0);
    }
    vkCmdEndRendering(cmd);
    to_layout(shadow_map, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  }
  if (near_now)                                    /* REAL DEPTH: the scene's nearest depth, pushed back a little */
  {
    to_layout(near_depth, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, false);
    VkRenderingAttachmentInfo nz{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    nz.imageView = near_depth.view; nz.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    nz.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; nz.storeOp = VK_ATTACHMENT_STORE_OP_STORE; nz.clearValue.depthStencil = {0.f, 0};
    VkRenderingInfo ni{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ni.renderArea = {{0, 0}, {uint32_t(near_depth.w), uint32_t(near_depth.h)}}; ni.layerCount = 1; ni.pDepthAttachment = &nz;
    vkCmdBeginRendering(cmd, &ni);
    set_area(0, 0, near_depth.w, near_depth.h, near_depth.w, near_depth.h);
    if (scene_now)
    {
      vkCmdSetDepthBias(cmd, -REAL_CONSTANT, 0.f, -REAL_SLOPE * float(scale));
      record_scene(SCENE_NEAR, push, 0, scene.gone_from);
    }
    else
    {
      use(POLYGONS, push, push_bytes);
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, passes[POLYGONS].real);
      vkCmdSetDepthBias(cmd, -REAL_CONSTANT, 0.f, -REAL_SLOPE * float(scale));
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertex_buffer.buffer, &zero);
      vkCmdDraw(cmd, uint32_t(near_to - near_from), 1, uint32_t(near_from), 0);
    }
    vkCmdEndRendering(cmd);
    to_layout(near_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (scene_now)                                 /* REAL DEPTH between pieces: the same once more, not pushed back, and whose it is */
    {
      to_layout(exact_depth, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, false);
      to_layout(exact_group, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false);
      nz.imageView = exact_depth.view;
      VkRenderingAttachmentInfo ng{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      ng.imageView = exact_group.view; ng.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      ng.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; ng.storeOp = VK_ATTACHMENT_STORE_OP_STORE;   /* (cleared to 0: no group) */
      ni.colorAttachmentCount = 1; ni.pColorAttachments = &ng;
      vkCmdBeginRendering(cmd, &ni);
      set_area(0, 0, exact_depth.w, exact_depth.h, exact_depth.w, exact_depth.h);
      vkCmdSetDepthBias(cmd, 0.f, 0.f, 0.f);
      record_scene(SCENE_EXACT, push, 0, scene.gone_from);
      vkCmdEndRendering(cmd);
      to_layout(exact_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      to_layout(exact_group, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    push[24] = 1.f;                                /* then the picture, tested against it */
  }
  to_layout(target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false);
  to_layout(depth, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, false);
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = target.view; color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;      /* cleared to nothing drawn: alpha 0 */
  if (samples > 1)                                 /* drawn with several samples a pixel, their average kept in `target` */
  {
    to_layout(target_ms, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false);
    color.imageView = target_ms.view; color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT; color.resolveImageView = target.view;
    color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  }
  /* BLOOM: the glow beside the colour, cleared to nothing (none written without it: no image) */
  VkRenderingAttachmentInfo colors[2] = {color, {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}};
  VkRenderingAttachmentInfo &g = colors[1];
  if (glow_now)
  {
    to_layout(glow, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false);
    g.imageView = glow.view; g.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    g.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; g.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (samples > 1)
    {
      to_layout(glow_ms, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false);
      g.imageView = glow_ms.view; g.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      g.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT; g.resolveImageView = glow.view;
      g.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
  }
  VkRenderingAttachmentInfo z{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  z.imageView = depth.view; z.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
  z.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; z.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; z.clearValue.depthStencil = {1.f, 0};
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, {uint32_t(target.w), uint32_t(target.h)}}; ri.layerCount = 1;
  ri.colorAttachmentCount = 2; ri.pColorAttachments = colors; ri.pDepthAttachment = &z;
  vkCmdBeginRendering(cmd, &ri);
  set_area(0, 0, target.w, target.h, target.w, target.h);
  if (scene_now)
  {
    /* window by window, each over the ones before: the board draws a later window's polygons
     * over all of an earlier one's (the depth, their order within a window, starts again) */
    for (size_t first = 0, end; first < scene.gone_from; first = end)
    {
      for (end = first + 1; end < scene.gone_from && scene.instances[end].window == scene.instances[first].window;) end++;
      if (first)
      {
        VkClearAttachment clear{};
        clear.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT; clear.clearValue.depthStencil = {1.f, 0};
        const VkClearRect all{{{0, 0}, {uint32_t(target.w), uint32_t(target.h)}}, 0, 1};
        vkCmdClearAttachments(cmd, 1, &clear, 1, &all);
      }
      push[28] = 0.f;
      push[26] = edges_now ? 1.f : 0.f;
      record_scene(SCENE_PICTURE, push, first, end);
      if (edges_now)                               /* SMOOTH CUTOUTS: then their edges, blended over it */
      {
        push[26] = 2.f, push[28] = 2.f;
        record_scene(SCENE_EDGES, push, first, end, scene::GpuInstance::CUTOUTS);
      }
      if (see_through)                             /* ALPHA BLENDING: its checkered faces over the rest */
      {
        push[28] = 1.f;
        record_scene(SCENE_CHECKER_DEPTH, push, first, end);
        record_scene(SCENE_CHECKER_BLEND, push, first, end);
      }
    }
  }
  else
  {
  use(POLYGONS, push, push_bytes);
  vkCmdBindVertexBuffers(cmd, 0, 1, &vertex_buffer.buffer, &zero);
  vkCmdDraw(cmd, uint32_t(checker_from), 1, 0, 0);
  if (edge_to > edge_from)                         /* SMOOTH CUTOUTS: then their edges, blended over it (before ALPHA
                                                    * BLENDING's glass, which goes over them or behind them by their depth) */
  {
    push[26] = 2.f;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, passes[POLYGONS].edges);
    vkCmdPushConstants(cmd, passes[POLYGONS].layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, push_bytes, push);
    vkCmdDraw(cmd, uint32_t(edge_to - edge_from), 1, uint32_t(edge_from), 0);
  }
  if (see_through)                                 /* ALPHA BLENDING: the checkerboard polygons over the rest */
  {
    for (VkPipeline p : {passes[POLYGONS].checker_depth, passes[POLYGONS].checker_blend})
    {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
      vkCmdDraw(cmd, uint32_t(drawn - checker_from), 1, uint32_t(checker_from), 0);
    }
  }
  }
  vkCmdEndRendering(cmd);
  to_layout(target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  if (glow_now) to_layout(glow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  if (hdr && measure_now) record_measure();
  measure_now = false;
  if (glow_now) record_bloom();
}

void VkRenderer::draw_into(Image &to, int kind, const float *push, uint32_t bytes)
{
  to_layout(to, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, false);
  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = to.view; a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, {uint32_t(to.w), uint32_t(to.h)}}; ri.layerCount = 1;
  ri.colorAttachmentCount = 1; ri.pColorAttachments = &a;
  vkCmdBeginRendering(cmd, &ri);
  set_area(0, 0, to.w, to.h, to.w, to.h);
  use(kind, push, bytes);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRendering(cmd);
  to_layout(to, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkRenderer::record_measure()
{
  /* eased over about half a second of game frames; outside a stage back to 1 (the board's).
   * key: the mean brightness (geometric) aimed at, about a sunny street's, so that one keeps the
   * board's look, a dark tunnel opens up a little and a white wall closes down a little */
  static float tune[4] = {0.30f, 0.9f, 1.15f, 0.04f};
  static const bool tuned = [] {
    if (const char *e = getenv("VC2_EXPOSURE")) sscanf(e, "%f,%f,%f,%f", &tune[0], &tune[1], &tune[2], &tune[3]);   /* key,least,most,rate */
    return true;
  }();
  (void)tuned;
  const float push[6] = {float(exposure_slot), tune[3], fx_scene ? 1.f : 0.f, tune[0], tune[1], tune[2]};
  draw_into(exposure[1 - exposure_slot], MEASURE, push, sizeof push);
  exposure_slot = 1 - exposure_slot;
}

void VkRenderer::record_bloom()
{
  /* reduced to half the board's size, then blurred across and down: a little (the tight halo,
   * kept in bloom_image[2]) and then that much more widely (the wide glow, in bloom_image[0]) */
  const float taps = float(std::max(1, (glow.w + bloom_image[0].w / 2) / bloom_image[0].w / 2));
  const struct { int to; float source, mode, spread; } steps[5] = {
    {0, 0.f, 0.f, taps}, {1, 1.f, 1.f, 1.f}, {2, 2.f, 2.f, 1.f}, {1, 3.f, 1.f, 3.f}, {0, 2.f, 2.f, 3.f}};
  for (const auto &st : steps)
  {
    const float push[4] = {st.source, st.mode, st.mode > 0.f ? st.spread : 0.f, st.spread};
    draw_into(bloom_image[st.to], BLOOM, push, sizeof push);
  }
}

bool VkRenderer::need_readback(VkDeviceSize bytes)
{
  if (readback.size >= bytes) return true;
  free_buffer(readback);
  return make_buffer(readback, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
}

void VkRenderer::read_3d(std::vector<uint32_t> &out)
{
  const size_t pixels = size_t(target.w) * target.h;
  out.assign(pixels, 0);
  if (!have_3d) return;
  begin();                                         /* waits for the GPU, so the buffer can be replaced */
  if (!need_readback(pixels * 4)) { submit(); return; }
  if (pending_3d) record_3d();
  to_layout(target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkBufferImageCopy c{};
  c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; c.imageExtent = {uint32_t(target.w), uint32_t(target.h), 1};
  vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &c);
  to_layout(target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  if (!submit()) return;
  wait_gpu();
  memcpy(out.data(), readback.data, pixels * 4);
}

bool VkRenderer::present(const uint32_t *back, const uint32_t *front, int x, int y, int w, int h, const std::string *shot)
{
  if (acquire() <= 0) return false;
  stage_planes(back, front);
  return finish(x, y, w, h, shot);
}

int VkRenderer::acquire(bool remake, int ww, int wh)
{
  if (remake) SDL_GetWindowSizeInPixels(window, &ww, &wh);
  if (swap_stale || !swapchain || uint32_t(ww) != extent.width || uint32_t(wh) != extent.height)
  {
    if (!remake) return -1;
    if (!make_swapchain()) return 0;
  }
  const uint64_t wait_from = SDL_GetPerformanceCounter();
  wait_gpu();                                      /* `acquired` is free again, and the buffers the CPU writes */
  waited_gpu = SDL_GetPerformanceCounter() - wait_from;
  if (swapchain)
  {
    VkResult r = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &swap_index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR)
    {
      if (!remake) { swap_stale = true; return -1; }
      if (!make_swapchain()) return 0;
      if (swapchain) r = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &swap_index);
    }
    if (swapchain && r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return ok(r, "vkAcquireNextImageKHR") ? 1 : 0;
    if (r == VK_SUBOPTIMAL_KHR) swap_stale = true;
  }
  waited = SDL_GetPerformanceCounter() - wait_from;
  return 1;
}

void VkRenderer::stage_planes(const uint32_t *back, const uint32_t *front)
{
  memcpy(staging.data + AT_BACK, back, size_t(PLANE_BYTES));
  memcpy(staging.data + AT_FRONT, front, size_t(PLANE_BYTES));
  if (hud_on && hud_levels && hud_ref && hud_palette)
  {
    memcpy(staging.data + AT_REF, hud_ref, size_t(PLANE_BYTES));
    memcpy(staging.data + AT_PALETTE, hud_palette, 64 * 64 * 4);
  }
  planes_new = true;
}

bool VkRenderer::finish(int x, int y, int w, int h, const std::string *shot)
{
  const uint32_t index = swap_index;
  begin();
  if (pending_3d) record_3d();
  if (!swapchain) return submit();                 /* nothing to show it in: only the 3D picture is kept up to date */

  const bool hd_hud = hud_on && hud_levels && hud_ref && hud_palette;
  if (planes_new)                                  /* (the same planes for every picture of a game frame) */
  {
    upload(back_image, AT_BACK); upload(front_image, AT_FRONT);
    if (hd_hud) { upload(ref_image, AT_REF); upload(palette_image, AT_PALETTE); }
    planes_new = false;
  }
  to_layout(target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);       /* also before its first picture */
  const bool menu = overlay_on && overlay_image.view;
  if (menu && overlay_new) { upload(overlay_image, 0, overlay_staging.buffer); overlay_new = false; }
  const bool backdrop = backdrop_mode >= 0 && backdrop_image.view && passes[BACKDROP].pipeline;
  for (int p = 0; p < 2; p++)
    if (sight_ok[p] && sight_new[p]) { upload(sight_image[p], 0, sight_staging[p].buffer); sight_new[p] = false; }
  if (toast_ok && toast_new) { upload(toast_image, 0, toast_staging.buffer); toast_new = false; }
  if (backdrop_image.view && backdrop_new)
  {
    upload(backdrop_image, 0, backdrop_staging.buffer);
    upload(backdrop_small, VkDeviceSize(backdrop_image.w) * backdrop_image.h * 4, backdrop_staging.buffer);
    backdrop_new = false;
  }
  barrier(swap_images[index], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = swap_views[index]; color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  color.clearValue.color = {{0.f, 0.f, 0.f, 1.f}};                   /* black around the 4:3 picture */
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, extent}; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &color;
  vkCmdBeginRendering(cmd, &ri);
  if (backdrop)                                    /* the main menu's background over the whole window */
  {
    set_area(0, 0, int(extent.width), int(extent.height), int(extent.width), int(extent.height));
    const float params[8] = {std::fmod(backdrop_time, 7200.f), float(extent.width) / float(std::max(1u, extent.height)),
                             float(backdrop_image.w) / float(backdrop_image.h), float(backdrop_mode), float(extent.height)};
    use(BACKDROP, params, sizeof params);
    vkCmdDraw(cmd, 3, 1, 0, 0);
  }
  else
  {
    set_area(x, y, w, h, int(extent.width), int(extent.height));
    /* HDR LIGHTING: the sky behind the scene gets its exposure and tone too; BLOOM over both */
    const float look[18] = {have_3d ? 1.f : 0.f, saturation, 1.f / std::max(gamma, 0.1f), float(W + 2 * wide) / float(W), sharpen,
                            fxaa ? 1.f : 0.f, hd_hud ? hud_scale : 0.f, hud_atlas_w, float(h) / float(H), smooth ? 1.f : 0.f, sky_squeeze,
                            sky_wide ? 1.f : 0.f, have_3d && glow_now ? bloom : 0.f, hdr && fx_scene ? 1.f : 0.f, float(exposure_drawn),
                            sky_wide ? sky_shift[0] : 0.f, sky_wide ? sky_shift[1] : 0.f, sky_wide ? sky_zoom : 1.f};
    use(JOIN, look, sizeof look);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    /* the players' own crosshair pictures, pixel for pixel, kept within the game's picture */
    for (int p = 0; p < 2; p++)
    {
      if (!sight_ok[p] || !sight_at[p].shown || !passes[SIGHT].pipeline) continue;
      const Image &im = sight_image[p];
      const int x0 = std::max({x, 0, sight_at[p].x - im.w / 2}), y0 = std::max({y, 0, sight_at[p].y - im.h / 2});
      const int x1 = std::min({x + w, int(extent.width), sight_at[p].x - im.w / 2 + im.w});
      const int y1 = std::min({y + h, int(extent.height), sight_at[p].y - im.h / 2 + im.h});
      if (x1 <= x0 || y1 <= y0) continue;
      const VkViewport vp{float(sight_at[p].x - im.w / 2), float(sight_at[p].y - im.h / 2), float(im.w), float(im.h), 0.f, 1.f};
      const VkRect2D sc{{x0, y0}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}};
      vkCmdSetViewport(cmd, 0, 1, &vp);
      vkCmdSetScissor(cmd, 0, 1, &sc);
      use(SIGHT);
      if (p) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, passes[SIGHT].layout, 0, 1, &sight_set2, 0, nullptr);
      vkCmdDraw(cmd, 3, 1, 0, 0);
    }
  }
  if (menu)
  {
    set_area(0, 0, int(extent.width), int(extent.height), int(extent.width), int(extent.height));
    use(OVERLAY);
    vkCmdDraw(cmd, 3, 1, 0, 0);
  }
  if (toast_ok && passes[TOAST].pipeline)          /* the achievement notice, over everything */
  {
    const toast_motion::State st = toast_motion::at(double(SDL_GetTicksNS()) / 1e9 - toast_from);
    const toast_motion::Box &b = toast_box;
    const int tx = b.rest_x + int(std::lround(st.off * float(b.slide))), ty = b.rest_y;
    const int x0 = std::max(tx, 0), y0 = std::max(ty, 0);
    const int x1 = std::min(tx + b.w, int(extent.width)), y1 = std::min(ty + b.h, int(extent.height));
    if (!st.done && st.alpha > 0.f && x1 > x0 && y1 > y0)
    {
      const VkViewport vp{float(tx), float(ty), float(b.w), float(b.h), 0.f, 1.f};
      const VkRect2D sc{{x0, y0}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}};
      vkCmdSetViewport(cmd, 0, 1, &vp);
      vkCmdSetScissor(cmd, 0, 1, &sc);
      const float push[10] = {float(b.px0), float(b.py0), float(b.px1), float(b.py1), st.alpha, st.flash, st.shine, float(b.bar),
                              float(b.w), float(b.h)};
      use(TOAST, push, sizeof push);
      vkCmdDraw(cmd, 3, 1, 0, 0);
    }
  }
  if (gun_border > 0.f && extent.width >= 8 && extent.height >= 8)   /* WHITE BORDER (Sinden light guns), as The Lost World's: over everything */
  {
    const uint32_t ew = extent.width, eh = extent.height;
    const uint32_t band = std::clamp(uint32_t(gun_border * float(eh) + 0.5f), 1u, std::min(ew, eh) / 4);
    VkClearAttachment white{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
    white.clearValue.color = {{1.f, 1.f, 1.f, 1.f}};
    const VkClearRect bands[4] = {{{{0, 0}, {ew, band}}, 0, 1}, {{{0, int32_t(eh - band)}, {ew, band}}, 0, 1},
                                  {{{0, int32_t(band)}, {band, eh - 2 * band}}, 0, 1}, {{{int32_t(ew - band), int32_t(band)}, {band, eh - 2 * band}}, 0, 1}};
    vkCmdClearAttachments(cmd, 1, &white, 4, bands);
  }
  vkCmdEndRendering(cmd);
  const bool copy = shot && swap_readable && need_readback(VkDeviceSize(extent.width) * extent.height * 4);
  if (shot && !copy) printf("vulkan: this window's picture cannot be read back\n");
  if (copy)
  {
    barrier(swap_images[index], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; c.imageExtent = {extent.width, extent.height, 1};
    vkCmdCopyImageToBuffer(cmd, swap_images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &c);
    barrier(swap_images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  }
  else barrier(swap_images[index], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  if (!submit(acquired, rendered[index])) return false;
  if (copy)
  {
    wait_gpu();
    const bool bgr = swap_format == VK_FORMAT_B8G8R8A8_UNORM || swap_format == VK_FORMAT_B8G8R8A8_SRGB;
    files::write_ppm(*shot, int(extent.width), int(extent.height), [&](int px, int py) {
      const uint8_t *p = readback.data + (size_t(py) * extent.width + size_t(px)) * 4;
      return uint32_t(p[bgr ? 2 : 0]) << 16 | uint32_t(p[1]) << 8 | p[bgr ? 0 : 2];
    });
  }
  VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &rendered[index]; pi.swapchainCount = 1; pi.pSwapchains = &swapchain; pi.pImageIndices = &index;
  const uint64_t present_from = SDL_GetPerformanceCounter();
  const VkResult r = vkQueuePresentKHR(queue, &pi);
  presenting = SDL_GetPerformanceCounter() - present_from;
  if (waiting && !in_wait)                         /* the program's own picture: start-up's is gone, and its spinner */
  {
    waiting = false;
    spinner.stop();
  }
  if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) { swap_stale = true; return true; }
  return ok(r, "vkQueuePresentKHR");
}

void VkRenderer::stop()
{
  spinner.stop();
  waiting = false;
  if (device)
  {
    vkDeviceWaitIdle(device);
    free_swapchain();
    save_pipeline_cache();
    if (pipeline_cache) vkDestroyPipelineCache(device, pipeline_cache, nullptr);
    pipeline_cache = VK_NULL_HANDLE; pipeline_cache_saved = 0;
    for (Image *im : {&sheet[0], &sheet[1], &luma_image, &color_image, &back_image, &front_image, &target, &depth, &target_ms, &overlay_image, &backdrop_image, &backdrop_small, &sight_image[0], &sight_image[1], &toast_image,
                      &hud_pens_image, &hud_rest_image, &hud_table_image, &ref_image, &palette_image, &shadow_map, &near_depth, &exact_depth, &exact_group,
                      &exposure[0], &exposure[1], &glow, &glow_ms, &bloom_image[0], &bloom_image[1], &bloom_image[2]}) free_image(*im);
    for (Buffer *b : {&staging, &vertex_buffer, &readback, &overlay_staging, &backdrop_staging, &sight_staging[0], &sight_staging[1], &toast_staging}) free_buffer(*b);
    for (Buffer &b : scene_buffer) free_buffer(b);
    for (VkPipeline &made : scene_pipeline) { if (made) vkDestroyPipeline(device, made, nullptr); made = VK_NULL_HANDLE; }
    if (scene_layout) vkDestroyPipelineLayout(device, scene_layout, nullptr);
    if (scene_set_layout) vkDestroyDescriptorSetLayout(device, scene_set_layout, nullptr);
    scene_layout = VK_NULL_HANDLE; scene_set_layout = VK_NULL_HANDLE; scene_set = VK_NULL_HANDLE; scene_faces_up = 0;
    for (Pass &p : passes)
    {
      for (VkPipeline made : {p.pipeline, p.checker_depth, p.checker_blend, p.shadow, p.real, p.edges})
        if (made) vkDestroyPipeline(device, made, nullptr);
      if (p.layout) vkDestroyPipelineLayout(device, p.layout, nullptr);
      if (p.set_layout) vkDestroyDescriptorSetLayout(device, p.set_layout, nullptr);
      p = Pass{};
    }
    if (descriptors) vkDestroyDescriptorPool(device, descriptors, nullptr);
    if (nearest) vkDestroySampler(device, nearest, nullptr);
    if (linear) vkDestroySampler(device, linear, nullptr);
    if (shadow_sampler) vkDestroySampler(device, shadow_sampler, nullptr);
    if (acquired) vkDestroySemaphore(device, acquired, nullptr);
    if (fence) vkDestroyFence(device, fence, nullptr);
    if (pool) vkDestroyCommandPool(device, pool, nullptr);
    vkDestroyDevice(device, nullptr);
    device = VK_NULL_HANDLE;
  }
  if (surface) SDL_Vulkan_DestroySurface(instance, surface, nullptr);
  if (instance) vkDestroyInstance(instance, nullptr);
  surface = VK_NULL_HANDLE; instance = VK_NULL_HANDLE;
}
