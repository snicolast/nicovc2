/* Vulkan 1.3 renderer for the Model 2 3D layer, and the picture's way to the window. It draws
 * the list that Model2Video exports, in the same order as the CPU rasterizer, with the depth
 * buffer playing the part of the rasterizer's fill buffer (the first polygon drawn on a pixel
 * keeps it). The fragment shader (shaders/poly.frag) is draw_scanline_tex/draw_scanline_solid
 * of model2_video.cpp (MAME's model2rd.ipp) with the same integer arithmetic, reading the
 * machine's texture RAM, luma RAM and colour tables from integer textures. The picture is drawn
 * at `scale` times the board's 496x384; the per-pixel tests of the board (viewport, checkerboard
 * transparency) stay on the board's pixel grid.
 * The 2D planes are still drawn by the CPU (VideoHost::compose) and joined here (shaders/join.frag):
 * back planes, 3D, front planes.
 *
 * The window is SDL's, which also finds the Vulkan library and makes the surface; volk loads
 * the functions, so nothing of a Vulkan SDK is needed to build or to run. One frame is one
 * command buffer: the game waits for the GPU to finish the previous one before it touches the
 * memory that frame read from. */
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "volk.h"
#include <SDL3/SDL.h>
#include "model2_video.h"
#include "wide_hud.h"
#include "hud_pack.h"
#include "wait_picture.h"
#include "../ui/toast_motion.h"

struct VkRenderer
{
  static constexpr int W = Model2Video::WIDTH, H = Model2Video::HEIGHT;
  static constexpr VkFormat COLOR_FORMAT = VK_FORMAT_B8G8R8A8_UNORM;      /* 0xAARRGGBB as the CPU stores it */
  static constexpr VkFormat DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;
  static constexpr VkFormat GLOW_FORMAT = VK_FORMAT_R16G16B16A16_SFLOAT;   /* BLOOM: light past white */
  static constexpr VkFormat EXPOSURE_FORMAT = VK_FORMAT_R32_SFLOAT;
  static constexpr VkFormat GROUP_FORMAT = VK_FORMAT_R32G32B32A32_UINT;   /* REAL DEPTH between pieces: a face's group, and which way it looks (three floats' bits) */

  struct Image
  {
    VkImage image = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkFormat format = VK_FORMAT_UNDEFINED; int w = 0, h = 0;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
  };
  struct Buffer
  {
    VkBuffer buffer = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE;
    uint8_t *data = nullptr; VkDeviceSize size = 0;
  };

  SDL_Window *window = nullptr;
  VkInstance instance = VK_NULL_HANDLE;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkPhysicalDevice gpu = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  uint32_t queue_family = 0;
  VkQueue queue = VK_NULL_HANDLE;

  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  VkFormat swap_format = VK_FORMAT_UNDEFINED;
  VkExtent2D extent{};
  bool swap_readable = false, swap_stale = false;
  bool swap_writable = false;                      /* the window's pictures take a copy (show_wait) */
  std::vector<VkImage> swap_images;
  std::vector<VkImageView> swap_views;
  std::vector<VkSemaphore> rendered;               /* one per swapchain image */
  VkSemaphore acquired = VK_NULL_HANDLE;
  uint32_t swap_index = 0;                         /* the window's picture acquire() got */

  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  bool busy = false;                               /* the GPU may still be running `cmd` */

  VkSampler nearest = VK_NULL_HANDLE, linear = VK_NULL_HANDLE;
  VkDescriptorPool descriptors = VK_NULL_HANDLE;
  /* the passes: the 3D picture (with depth), the join of the layers, the menu blended over
   * them and the main menu's moving background, BLOOM's reducing and blurring and HDR
   * LIGHTING's measure of the exposure, and the players' own crosshair pictures; each with its
   * images and its pipeline; and the achievement notice over everything */
  enum { POLYGONS, JOIN, OVERLAY, BACKDROP, BLOOM, MEASURE, SIGHT, TOAST, PASSES };
  struct Pass
  {
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    /* POLYGONS only, ALPHA BLENDING: the checkerboard polygons' depth, then their colour
     * blended half over what is behind (record_3d) */
    VkPipeline checker_depth = VK_NULL_HANDLE, checker_blend = VK_NULL_HANDLE;
    /* POLYGONS only, SMOOTH CUTOUTS: the see-through textures' edges blended over the picture */
    VkPipeline edges = VK_NULL_HANDLE;
    /* POLYGONS only, SUN shadows: the casters' depth seen from the sun, into shadow_map */
    VkPipeline shadow = VK_NULL_HANDLE;
    /* POLYGONS only, REAL DEPTH: the scene's nearest depth, into near_depth */
    VkPipeline real = VK_NULL_HANDLE;
  };
  Pass passes[PASSES];
  VkFormat join_format = VK_FORMAT_UNDEFINED;      /* the swapchain format the JOIN, OVERLAY and BACKDROP pipelines were made for */
  bool smooth = true;                              /* the picture stretched to the window smoothly (else sharp pixels) */
  float saturation = 1.f, gamma = 1.f;             /* of the picture shown (1: as the board made it) */
  float sharpen = 0.f;                             /* SHARPEN's strength (0: off) */
  float gun_border = 0.f;                          /* WHITE BORDER: a white frame round the window, this share of its height (0: none), over everything */
  bool fxaa = false;                               /* ANTI-ALIASING FXAA: the 3D picture's edges smoothed in the join */
  /* the smooth sky (PC EDITION): VideoHost::back_squeeze of the back planes shown (0: drawn as they are); the join
   * stretches them over the picture itself with a soft cubic filter, so the sky shows no pixels */
  float sky_squeeze = 0.f;
  bool sky_wide = false;           /* SKY TURN: the back planes drawn as wide as their buffer (VideoHost::back_wide) */
  /* SKY TURN with MOTION SMOOTH: board pixels (across, down) the back planes are shown moved
   * back, and their zoom about the picture's middle (join.frag sky_moved) */
  float sky_shift[2] = {0.f, 0.f}, sky_zoom = 1.f;
  /* ALPHA BLENDING: the polygons the board draws on every other pixel (checkerboard
   * transparency: shadows, glass, car windows) blended half over what is behind instead, so no
   * dots show at a higher 3D resolution; taken by the next draw_3d */
  bool smooth_checker = false;
  /* TEXTURE FILTERING: each pixel's own texture level, from how many texels it spans at the
   * picture's size, and up to 4 lookups along a slanted surface (poly.frag `filtered`), for the
   * board's one level per polygon's distance, made for its 496x384 pixels, which shimmers on fine
   * textures as the camera moves. False: the board's (ARCADE ORIGINAL, --gpu-check) */
  bool texture_filter = false;
  /* SMOOTH CUTOUTS: the board draws a see-through texture (a tree's leaves, a palm, a fence, a
   * sign, fire) on the pixels where its alpha, blended between 4 texels, is half or more: its
   * outline steps from pixel to pixel, sharp against what is behind, at any 3D resolution and
   * whatever the MSAA (one alpha per pixel). Here poly.frag makes that alpha as steep as
   * edge_width pixels around the same half, so the outline stays where the board has it: the
   * picture takes only what is wholly drawn of them (with its depth, as any polygon), and then
   * their edges are drawn again over it, farthest first, blended over what is behind, with
   * their depth (what is in front of them still hides them), before ALPHA BLENDING's glass. The scene's alone (not the
   * HUD, nor the checkered polygons, ALPHA BLENDING's). False: the board's (ARCADE ORIGINAL,
   * --gpu-check). Taken by the next draw_3d */
  bool soft_edges = false;
  float edge_width = 1.f;
  size_t edge_from = 0, edge_to = 0;               /* the vertices of their edges (copies of the scene's, farthest first) */
  /* REAL DEPTH: the board sorts each polygon by one depth and the first drawn on a pixel keeps
   * it, so what is behind a large face can show over it, or not, from one frame to the next (the
   * helicopter that flies behind a building in stage 2: over the building's front, gone, back
   * again as it comes out). Before the picture, the scene's polygons but its sprites and its
   * checkered ones (GpuVertex::REAL) draw their own depth on each pixel,
   * the nearest kept, pushed back a little (REAL_SLOPE board pixels of its slope, and
   * REAL_CONSTANT of the float's steps: near_depth, one sample a pixel); the picture is then
   * drawn in the board's order as ever, but a polygon of these is left out where it is behind
   * that. So what the game lays on a face (the letters on a car, the lines and the shadows on
   * the road) stays on it, and the sprites, the dotted shadows and the ground (what lies flat)
   * keep the board's order. False: the board's order
   * alone (--gpu-check). Taken by the next draw_3d */
  bool real_depth = true;
  static constexpr float REAL_SLOPE = 8.f, REAL_CONSTANT = 8000.f;
  Image near_depth;
  /* REAL DEPTH between pieces (SCENE DRAWN, poly.frag): the same nearest depth as it is, not
   * pushed back, and the group and the facing of the face that has it, to leave out a face just
   * behind another piece's */
  Image exact_depth, exact_group;
  size_t near_from = 0, near_to = 0;               /* the vertices it is drawn from (copies of the scene's) */
  bool near_now = false;
  /* SUN shadows (prototype): the polygons lit by Model2Video's sun darkened where another one is
   * between them and the sun: a map of the casters' depth seen from the sun (shadow_map, SHADOW_SIZE
   * square), fitted each list to what is lit by the sun nearer than shadow_range; shadow_strength 0-1 */
  bool sun_shadows = false;
  float shadow_range = 150.f, shadow_strength = 1.f;
  static constexpr int SHADOW_SIZE = 4096;
  static constexpr float SHADOW_SPAN = 1.2f;       /* the map's side, in shadow_range (at least: fit_shadow) */
  Image shadow_map;
  VkSampler shadow_sampler = VK_NULL_HANDLE;
  bool shadow_now = false;                         /* the next picture has a map */
  size_t shadow_from = 0;                          /* the casters' vertices (Model2Video::export_casters), from `drawn` to here */
  size_t shadow_first = 0;                         /* the first vertex the shadow map's pass draws (SCENE DRAWN: none, its casters are the objects' faces) */
  float shadow_matrix[12] = {};                    /* view -> the map: x, y in -1..1 and depth 0..1 */
  float shadow_size = 0.f;                         /* the map's side in the world (fit_shadow: it only grows) */
  /* ANTI-ALIASING: samples per pixel of the 3D picture (1: none). want_samples is taken by the
   * next resize(); max_samples is what this GPU can do */
  int want_samples = 1, samples = 1, max_samples = 1;
  unsigned sample_counts = 1;                      /* the counts this GPU can do (bit n: n samples), e.g. 1 and 4 only */
  Image target_ms;                                 /* the multisampled picture, resolved into `target` */
  /* HDR LIGHTING: the polygons of the scene lit past the board's white (as far as their light
   * goes), times an exposure that follows the scene's brightness gently, their highlights then
   * rolled off towards white (poly.frag, tone). The exposure is measured from each new 3D
   * picture (shaders/measure.frag) into one of two 1x1 images while the other is read. Only
   * while fx_scene (a stage is played: not the title, the menus, the attract) */
  bool hdr = false, fx_scene = false;
  Image exposure[2];
  int exposure_slot = 0;                           /* the one the next 3D picture reads */
  int exposure_drawn = 0;                          /* the one the last 3D picture read */
  bool measure_now = false;                        /* the next 3D picture is a new list's: measured */
  /* BLOOM: the glow the scene's polygons write besides their colour (what shines, and light
   * past white: `glow`, multisampled in glow_ms), reduced to half the board's size and blurred
   * a little (bloom_image[2], the tight halo) and much (bloom_image[0], the wide glow); the join
   * adds them over the 3D picture and the sky, under the 2D planes and not on the HUD's
   * polygons. bloom: its strength (0: off); with fx_scene too */
  float bloom = 0.f;
  Image glow, glow_ms, bloom_image[3];
  bool glow_sized = false;                         /* `glow` is the 3D picture's size (else 1x1: BLOOM off) */
  bool glow_now = false;                           /* the last 3D picture has its bloom */
  bool vsync = false;                              /* pictures wait for the monitor */
  /* VSYNC with a picture at every refresh (MOTION SMOOTH's own thread): as few pictures waiting
   * for the monitor as the driver allows. With one more, as otherwise, each picture is drawn two
   * refreshes before it is seen, not one: what the gun aims at arrives that much later */
  bool lean_queue = false;
  /* the menu (ui/frontend.h) over the whole window, premultiplied by its alpha */
  Image overlay_image;
  Buffer overlay_staging;
  bool overlay_on = false, overlay_new = false;
  /* the players' own crosshair pictures (runtime/crosshairs.h), already at the window's scale and
   * premultiplied, drawn pixel for pixel over the game's picture centred on sight_at (window
   * pixels) when shown; player 2's descriptor set is sight_set2 (player 1's the pass's own) */
  struct SightAt { bool shown = false; int x = 0, y = 0; };
  SightAt sight_at[2];
  Image sight_image[2];
  Buffer sight_staging[2];
  bool sight_new[2] = {}, sight_ok[2] = {};
  VkDescriptorSet sight_set2 = VK_NULL_HANDLE;
  /* the achievement notice (ui/toast_motion.h): its picture, premultiplied, and where it goes;
   * placed, faded and lit at each picture from the time since toast_from (SDL_GetTicksNS
   * seconds), over the game and the menu */
  Image toast_image;
  Buffer toast_staging;
  bool toast_new = false, toast_ok = false;
  toast_motion::Box toast_box;
  double toast_from = 0;
  /* the main menu's moving background (shaders/backdrop.frag), in place of the game: the picture
   * and a small blurred copy of it (behind the options) */
  Image backdrop_image, backdrop_small;
  Buffer backdrop_staging;
  bool backdrop_new = false;
  int backdrop_mode = -1;                          /* set each picture: -1 the game, 0 the background, 1 blurred */
  float backdrop_time = 0.f;                       /* seconds, for its movement */
  /* the last present()'s time spent waiting: for the GPU's previous picture and for a free
   * picture of the window (with VSYNC, the monitor), in performance counter ticks */
  uint64_t waited = 0;
  uint64_t waited_gpu = 0, presenting = 0;         /* of that, for the GPU to finish the picture before; and the last finish()'s wait to hand its picture over */
  bool sheets_new = false;                         /* draw_3d() staged the texture sheets: the next 3D picture takes them */
  bool planes_new = false;                         /* stage_planes() staged the planes: the next picture takes them */

  Image sheet[2], luma_image, color_image, back_image, front_image, target, depth;
  /* HD HUD (hud_pack.h): the pack's two pictures with their levels and its table (set_hud; 1x1
   * until then), and for each picture the front planes' tiles (VideoHost::front_ref spread as the
   * front planes, wide_hud::WIDTH x H) and the frame's 0x1000 pens. hud_on, hud_ref and
   * hud_palette are set before each present(); without them the HUD is the board's */
  Image hud_pens_image, hud_rest_image, hud_table_image, ref_image, palette_image;
  int hud_levels = 0;
  float hud_scale = 0.f, hud_atlas_w = 0.f;
  bool hud_on = false;
  const uint32_t *hud_ref = nullptr, *hud_palette = nullptr;
  Buffer staging, vertex_buffer, readback;
  /* where each texture's data sits in the staging buffer */
  static constexpr VkDeviceSize SHEET_BYTES = 256 * 2048 * 4, PLANE_BYTES = VkDeviceSize(wide_hud::WIDTH) * H * 4;   /* the back or the front planes with their sides */
  static constexpr VkDeviceSize AT_SHEET0 = 0, AT_SHEET1 = SHEET_BYTES, AT_BACK = 2 * SHEET_BYTES, AT_FRONT = AT_BACK + PLANE_BYTES,
                                AT_LUMA = AT_FRONT + PLANE_BYTES, AT_COLOR = AT_LUMA + 256 * 128, AT_REF = AT_COLOR + 64 * 96,
                                AT_PALETTE = AT_REF + PLANE_BYTES, STAGING_BYTES = AT_PALETTE + 64 * 64 * 4;

  int scale = 0;                                   /* of the current 3D picture */
  int wide = 0;                                    /* board pixels of scene at each side of it (Model2Video::m_wide) */
  std::vector<Model2Video::GpuVertex> vertices, checker_vertices;
  std::vector<size_t> edge_triangles;              /* SMOOTH CUTOUTS: draw_3d's, kept for its memory */
  size_t drawn = 0;                                /* vertices of the last 3D picture */
  size_t checker_from = 0;                         /* ALPHA BLENDING: its checkerboard polygons' vertices, from here to `drawn` */
  bool have_3d = false;
  bool pending_3d = false;                         /* a list waits in the buffers to be drawn */

  /* SCENE DRAWN (src/scene/gpu.h; the tests' VC2_SCENE=draw sets scene_draw): the 3D picture
   * from the models' faces, kept on the card, and each list's objects, placed and lit by
   * shaders/scene.vert; poly.frag paints them as it does the polygons the CPU places. One draw an
   * object; the board's order within a window is their depth (scene.vert, f_key), and the
   * windows are drawn one after another, each over the ones before. Not yet in it: MOTION SMOOTH's pictures between
   * two lists, STEADY COCKPIT, SUN and its shadows, SEAMS, SMOOTH CUTOUTS' blended edges */
  bool scene_draw = false;
  static constexpr uint32_t FACE_VERTICES = 18;    /* a face cut by its window: up to 8 corners, a fan of 6 triangles (scene.vert) */
  bool scene_now = false;                          /* the list taken by draw_3d is drawn so */
  bool scene_listed = false;                       /* `scene` is the present list's */
  float scene_t = 1.f;                             /* MOTION SMOOTH: the picture's part of the way from the previous list */
  Model2Video::ScenePicture scene;
  enum { SCENE_FACES, SCENE_INSTANCES, SCENE_FRAME, SCENE_TABLES, SCENE_BUFFERS };
  Buffer scene_buffer[SCENE_BUFFERS];
  size_t scene_faces_up = 0;                       /* the faces already in their buffer */
  bool scene_checkered = false;                    /* (ALPHA BLENDING: the picture may have checkered faces) */
  VkDescriptorSetLayout scene_set_layout = VK_NULL_HANDLE;
  VkDescriptorSet scene_set = VK_NULL_HANDLE;
  VkPipelineLayout scene_layout = VK_NULL_HANDLE;
  std::vector<uint32_t> scene_far_first;           /* SMOOTH CUTOUTS: the list's objects with see-through textures, farthest first */
  enum { SCENE_PICTURE, SCENE_CHECKER_DEPTH, SCENE_CHECKER_BLEND, SCENE_EDGES, SCENE_NEAR, SCENE_EXACT, SCENE_CASTERS, SCENE_PIPELINES };   /* SCENE_CASTERS: SUN shadows, the objects that cast one seen from the sun */
  VkPipeline scene_pipeline[SCENE_PIPELINES] = {};
  bool make_scene_layout();
  bool make_scene_pipelines();
  /* `bytes` at `from` into one of the scene's buffers from `at` on, made again larger when they do not fit (its first `keep` bytes kept) */
  bool scene_upload(int which, const void *from, size_t bytes, size_t at = 0, size_t keep = 0);
  bool draw_scene(const Model2Video &v, const uint32_t *tex0, const uint32_t *tex1, const uint8_t *luma, float t, bool again);
  void stage_sheets(const Model2Video &v, const uint32_t *tex0, const uint32_t *tex1, const uint8_t *luma);
  /* the scene's objects from `first` to before `end` with one of its pipelines */
  /* (only: the objects with this flag. SCENE_CASTERS: those that cast a shadow; the others: not those of which only the shadow is left) */
  void record_scene(int pipeline, const float *push, size_t first, size_t end, int32_t only = 0);

  static bool ok(VkResult r, const char *what);

  /* ---- memory, images, buffers ---- */

  uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags flags) const;

  bool make_image(Image &im, int w, int h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT, int image_samples = 1, int levels = 1);

  void free_image(Image &im);

  /* memory the CPU reads and writes directly, mapped for as long as it lives */
  bool make_buffer(Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage);

  void free_buffer(Buffer &b);

  /* ---- commands ---- */

  /* until the GPU is done with the last commands: their buffers and images are free again */
  void wait_gpu();

  void begin();

  /* wait: for the swapchain image to be ours; signal: when it can be shown */
  bool submit(VkSemaphore wait = VK_NULL_HANDLE, VkSemaphore signal = VK_NULL_HANDLE);

  void barrier(VkImage image, VkImageLayout from, VkImageLayout to, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT);

  /* keep_contents false: whatever the image held may be thrown away */
  void to_layout(Image &im, VkImageLayout layout, bool keep_contents = true);

  /* the whole image from the staging buffer; it is left ready for the shaders */
  void upload(Image &im, VkDeviceSize at, VkBuffer from = VK_NULL_HANDLE);
  /* each level of the image from `from`, level i at at[i] */
  void upload_levels(Image &im, const std::vector<VkDeviceSize> &at, VkBuffer from);

  void set_area(int x, int y, int w, int h, int clip_w, int clip_h);

  /* ---- start ---- */

  /* the window must have been made with SDL_WINDOW_VULKAN. The pipelines are made last, with
   * the window's wait picture shown (show_wait) */
  bool start(SDL_Window *w);

  /* ---- compiled pipelines kept between runs, and the window while it waits (as Nico Engine's
   * render/vk_presenter and render/wait_picture, and Sega Rally 2's) ---- */

  /* Compiled pipelines kept between runs, in the file the owner names before start() (none:
   * kept for this run alone): every vkCreateGraphicsPipelines goes through it (make_graphics).
   * save_pipeline_cache() writes the file if it grew (after start-up and from stop()) */
  void set_pipeline_cache_file(std::string path) { pipeline_cache_file = std::move(path); }
  VkPipelineCache pipeline_cache = VK_NULL_HANDLE;
  void save_pipeline_cache();
  /* the cache, with what the file holds when it was written on this GPU and driver */
  bool make_pipeline_cache();
  /* Whether the pipelines of these shaders were compiled in an earlier run and are in the file
   * (shaders: a number that changes when they do, shaders_hash()). The file is then kept for
   * them: the number goes beside it (<file>.for) the next time it is saved */
  bool pipelines_kept(uint64_t shaders);
  /* the shaders' own number: FNV-1a of their SPIR-V and of what else the pipelines are made
   * for (MSAA samples, the window's format) */
  uint64_t shaders_hash() const;
  /* one pipeline, through the cache; at start-up, a step of the bar */
  bool make_graphics(const VkGraphicsPipelineCreateInfo &ci, VkPipeline &p);
  std::string pipeline_cache_file;
  size_t pipeline_cache_saved = 0;                 /* bytes of the file as last loaded or written */
  uint64_t shaders_kept = 0, shaders_now = 0;      /* the shaders the file is for (<file>.for) and this run's (0: not told) */

  /* The window while the program has no picture of its own yet (wait_picture.h): the game's
   * mark on a dark ground; under it a line (null: none) and a bar filled up to `done` (0 to 1;
   * negative: none). start() shows the mark alone, or "Compiling shaders" with the bar while it
   * compiles the pipelines the file does not hold; it stays, with the spinner, until the first
   * picture finish() shows */
  void show_wait(const char *line = nullptr, float done = -1.f);
  /* again at the window's new size (MODE and RESOLUTION applied before the first picture) */
  void show_wait_again();
  /* start(): the wait begins, the bar's count chosen, once the window has a swapchain */
  void start_wait();
  static constexpr const char *WAIT_LINE = "Compiling shaders";
  /* the pipelines start() makes: the polygons' 6 and SCENE DRAWN's 7, BLOOM, MEASURE, and the
   * window's 5 (JOIN, OVERLAY, BACKDROP, SIGHT, TOAST) */
  static constexpr int START_PIPELINES = 20;
  bool starting = false, wait_started = false;     /* start() is running; start_wait() was called */
  int wait_of = 0, wait_made = 0;                  /* pipelines the bar counts (0: no bar) and made */
  bool waiting = false, in_wait = false;           /* show_wait's picture is in the window; it is being shown now */
  std::string wait_line;
  float wait_done = -1.f;
  nico::WaitSpinner spinner;                       /* going round under the mark while there is no line */

  /* a Vulkan 1.3 GPU that can draw to the window; a graphics card before one built into the CPU */
  bool pick_gpu();

  bool make_device();

  VkShaderModule shader(const uint32_t *code, size_t bytes);

  /* `images` (up to 16) combined image samplers for the fragment shader, and up to 32 floats pushed to it */
  bool make_layout(uint32_t images, Pass &p);

  void bind_image(VkDescriptorSet set, uint32_t binding, const Image &im, VkSampler sampler);

  /* pass `kind`'s pipeline and images for the draws that follow, and its floats (up to 16) */
  void use(int kind, const void *push = nullptr, uint32_t bytes = 0);

  /* the pipeline of pass `kind` drawing into `color_format`, in place of the one it had */
  bool make_pipeline(int kind, VkFormat color_format);

  /* everything that does not depend on the window's size or on the 3D resolution */
  bool make_resources();

  VkSampler stretch() const { return smooth ? linear : nearest; }

  /* FILTER: how the picture is stretched to the window */
  void set_smooth(bool on);

  /* VSYNC: taken by the next picture */
  void set_vsync(bool on);
  void set_lean_queue(bool on);

  /* The menu's picture for the frames from now on: w x h (the window's), 0xAARRGGBB with the
   * colours multiplied by the alpha. nullptr: none. Only call it when the picture changed. */
  /* rows from, to: only those changed since the last picture of the same size (-1: all) */
  bool set_overlay(const uint32_t *px, int w, int h, int from = -1, int to = -1);

  /* Player 0 or 1's own crosshair picture (0xAARRGGBB premultiplied, the size it is shown at);
   * nullptr: none (that player's sight stays drawn in the HUD). Only when it changed */
  bool set_sight(int player, const uint32_t *px, int w, int h);

  /* The achievement notice's picture (0xAARRGGBB premultiplied, box.w x box.h) from the time
   * `from` on (SDL_GetTicksNS in seconds); nullptr: none. Only when it changed */
  bool set_toast(const uint32_t *px, const toast_motion::Box &box, double from);

  /* HD HUD: the pack's pictures on the GPU, once (the game's frames wait meanwhile). False when
   * they do not fit; the HUD then stays the board's */
  bool set_hud(const hud_pack::Pack &pack);

  /* The main menu's background picture (0xAARRGGBB, opaque), once; a copy an eighth of its
   * size, box-filtered, is the blurred one */
  bool set_backdrop(const uint32_t *px, int w, int h);

  /* ---- the window's images ---- */

  void free_swapchain();

  /* for the window as it is now; true with no swapchain while the window has no area (minimized) */
  bool make_swapchain();

  /* ---- the 3D picture ---- */

  /* the 3D picture's images, `s` times the board's resolution */
  bool resize(int s, int sides = 0);

  /* Takes the list just parsed for the next 3D picture, drawn with the frame it is shown in.
   * tex0/tex1: texture RAM packed as MAME's (0x80000 words each); luma: 0x8000 bytes. Call it
   * before anything rasterizes the list on the CPU, which projects it in place. */
  /* t: MOTION SMOOTH's place between the previous list and this one (1: this one); again:
   * the same list once more, its textures already uploaded */
  bool draw_3d(const Model2Video &v, const uint32_t *tex0, const uint32_t *tex1, const uint8_t *luma, float t = 1.f, bool again = false);

  /* SUN shadows: shadow_matrix for the list taken by draw_3d; false with no sun or nothing lit by it */
  bool fit_shadow(const Model2Video &v, float t, size_t receivers, size_t casters);

  /* the commands that draw the list taken by draw_3d */
  void record_3d();
  /* HDR LIGHTING: the exposure from the picture record_3d just drew */
  void record_measure();
  /* BLOOM: the glow record_3d just drew, reduced and blurred */
  void record_bloom();
  /* one full-picture triangle of pass `kind` into `to` (left ready for the shaders) */
  void draw_into(Image &to, int kind, const float *push, uint32_t bytes);
  /* BLOOM's images to the passes that read them (again after resize() makes them) */
  void bind_glow();

  bool need_readback(VkDeviceSize bytes);

  /* the 3D picture as the CPU rasterizer stores it: W*scale x H*scale, first row at the top,
   * 0xffRRGGBB or 0 where nothing was drawn */
  void read_3d(std::vector<uint32_t> &out);

  /* ---- a frame ---- */

  /* Draws the pending 3D picture, joins back planes, 3D picture and front planes (back planes
   * W x H, front planes wide_hud::WIDTH x H as wide_hud::spread lays them out; 0xAARRGGBB, alpha 0
   * where a front plane has nothing) into the rectangle x, y, w, h of
   * the window (from its top left corner) and shows it. shot: a file to write the window's
   * picture to (PPM). False when Vulkan fails for good. */
  bool present(const uint32_t *back, const uint32_t *front, int x, int y, int w, int h, const std::string *shot = nullptr);
  /* present() in its three steps, for whoever has other work between them (the pictures' own
   * thread: only the middle one reads what the game writes):
   * acquire(): waits for the GPU and for a picture of the window to draw in (VSYNC: the monitor);
   * 1 got, 0 Vulkan failed for good. With remake false the swapchain is never made here (that is
   * left to the window's own thread; ww x wh: the window's pixels as that thread last saw them):
   * -1 when it has to be made again first, by a present() there;
   * stage_planes(): takes the planes' pixels (after acquire(): the GPU is idle);
   * finish(): draws and shows */
  int acquire(bool remake = true, int ww = 0, int wh = 0);
  /* the window has a swapchain that fits it (acquire(false) would not ask for another) */
  bool swap_ready() const { return swapchain && !swap_stale; }
  void stage_planes(const uint32_t *back, const uint32_t *front);
  bool finish(int x, int y, int w, int h, const std::string *shot = nullptr);

  void stop();
};
