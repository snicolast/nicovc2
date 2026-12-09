// license:BSD-3-Clause
// copyright-holders:R. Belmont, Olivier Galibert, ElSemi, Angelo Salese, Matthew Daniels
/* Sega Model 2 geometry engine (high-level) and 3D rasterizer, ported from MAME
 * src/mame/sega/model2_v.cpp, model2rd.ipp and model2.h (BSD-3-Clause) without the MAME
 * framework. The code in model2_video.cpp is MAME's; what changes is listed there.
 *
 * Model 2A keeps the geometrizer program in a ROM inside its DSP, which nobody has dumped, so
 * MAME (and this port) interpret the display list in buffer RAM directly: geo_parse() runs at
 * every vblank that starts a frame and render() draws the sorted polygons. */
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "../common/screen.h"
#include "../scene/board.h"
#include "../scene/draw_list.h"
#include "../scene/gpu.h"
#include "../scene/mesh.h"
#include "hud_pack.h"

namespace world { struct World; struct Prop; }

struct FrameMotion;

struct Model2Video
{
  using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using s32 = int32_t;

  static constexpr int MAX_POLYGONS = 32768;
  static constexpr int WIDTH = screen::WIDTH, HEIGHT = screen::HEIGHT;   /* visible area */
  /* Wide screen: this many more pixels of the scene at each side of the board's picture. The
   * geometrizer clips the 3D to the viewport the game gives it; one that spans the screen is
   * widened by this, so the polygons the game sends beyond the 4:3 edges are kept, and
   * export_polygons() gives a picture WIDTH + 2 * m_wide across (its x scaled back to 0..WIDTH).
   * Only for the GPU: the CPU rasterizer draws the board's picture and needs 0. */
  int m_wide = 0;
  /* The HUD drawn with polygons (Virtua Cop 2: the revolvers) follows the wide picture's sides:
   * the polygons with texture m_hud_texture (texheader[2]), and those of their window (the game
   * puts its HUD in a window of its own, not always the same one) inside the box around them,
   * move m_hud_shift board pixels towards their side; wide_hud.h does the same for the 2D HUD.
   * The marks of the shots, in that window too, stay where they are */
  int m_hud_texture = -1, m_hud_shift = 0;
  float m_heli_pull = 1.f;                        /* HELICOPTER IN FRONT: this list's, 1 = where the game puts it */
  float m_normal_scale = 1.f;                     /* the normals of a pulled object back to the game's length */
  /* Inside screen::EXTRA_BEGIN / EXTRA_END: an object is left out if a polygon of it reaches the
   * 4:3 screen (or with no wide picture), unless it showed beside it in the list before: then it
   * goes on showing there, and only there (keep_if_aside) */
  bool m_side_scenery = false;
  uint32_t m_extra_id = 0;                        /* the object's (screen::EXTRA_ID), or 0 */
  bool m_extra_was_own = false;                   /* the game's own list had it the frame before */
  /* the lists it last showed beside the 4:3 screen in (m_extra_list's count), for EXTRA_SHOWN
   * lists: one that goes out of sight for a list or two (above the screen as the camera looks
   * down) and comes back reaching the 4:3 screen has still shown */
  static constexpr uint32_t EXTRA_SHOWN = 8;
  std::unordered_map<uint32_t, uint32_t> m_extra_shown;
  /* this list's extra objects cut to the sides, judged once the list is whole (judge_aside):
   * which one, its polygons (the copies for the other side too), the 4:3 screen across, whether
   * it was kept as one that showed beside it (else it waits for the judgement) and whether the
   * game's own list had it the frame before; where its own polygons end (`last`, the copies
   * after) and its viewports before the cut (m_extra_saved from `saved`) */
  struct Judged { uint32_t id; u32 first, end; float left43, right43; bool kept, own; u32 last = 0, saved = 0; size_t instance = 0; };
  std::vector<Judged> m_extra_judged;
  /* the viewports' left and right of the judged objects' polygons before they were cut to the
   * sides (Judged::saved on), for one that fills the game's own gap (judge_aside) */
  std::vector<std::array<int16_t, 2>> m_extra_saved;
  /* the ones refused (judge_aside: seen against the sky on the 4:3 screen) and the last list each
   * was sent in; one not sent for EXTRA_FORGOTTEN lists is forgotten */
  static constexpr uint32_t EXTRA_FORGOTTEN = 60;
  std::unordered_map<uint32_t, uint32_t> m_extra_refused;
  /* the ones taken out (judge_aside: seen on the 4:3 screen, another dressing of what the game
   * shows there) and the dressing they were taken out in (the game's list key: stage, route,
   * stretch; m_dressing). A game dresses a place by its list alone, so within that key one stays
   * out at the sides too: the camera turning it beside the 4:3 screen does not make it right */
  std::unordered_map<uint32_t, uint32_t> m_extra_dressed_out;
  uint32_t m_dressing = 0;                        /* this list's key (0x502010, 0x5060ec, 0x50a06c), + 1; 0 unknown */
  uint32_t m_extra_list = 0;
  uint64_t m_extra_kept = 0, m_extra_left = 0, m_extra_sides = 0, m_extra_filled = 0;   /* objects, for tests */
  /* WORLD MAP (src/world/): the game's world for this list (VC2: wide_scenery.cpp, the stage and
   * route's fixed scenery from the ROM). Each list's scene
   * objects are known against it (tag_scene): which piece of the world each is, or none (what
   * moves: the players' car, enemies, props) */
  const world::World *m_world = nullptr;
  uint64_t m_world_tagged = 0, m_world_untagged = 0, m_world_lists = 0;   /* scene objects, lists with a camera; for tests */
  /* SUN shadows: the extra scenery the game's own list had (screen::EXTRA_WAS_OWN once) and the
   * list it was last sent in; such an object goes on casting its shadow (keep_if_aside). One
   * not sent for LEFT_BEHIND_GONE lists is forgotten */
  static constexpr uint32_t LEFT_BEHIND_GONE = 8;
  std::unordered_map<uint32_t, uint32_t> m_left_behind;
  size_t m_extra_casters = 0;                     /* the object's first caster (m_casters) */
  uint32_t m_casters_id = 0;                      /* its screen::EXTRA_ID, and whether the game's list had it the frame before */
  bool m_casters_was_own = false;
  /* SUN (prototype): the world's polygons lit by a sun fixed in the world instead of the game's
   * light, which stays where it is on the screen (one per window, the camera's). The camera's turn
   * comes from the scenery's objects from one list to the next (FrameMotion), its up axis and first
   * heading from the axes most of them share. Azimuth and elevation in degrees; the sun's part of
   * the light times gain, the ambient times ambient plus fill times the diffuse (the sky's light,
   * on the faces away from the sun and in shadow). A polygon the game does not light (no diffuse:
   * a hit's burst, a shot's spark, a lock-on ring, a lamp, a lit window) shines on its own: no
   * shadow and no SUN indoors' dimming on it (with less luma the game's colour table drew the
   * players' blue and red bursts grey or white) */
  struct Sun { bool on = false; float azimuth = 210.f, elevation = 35.f, gain = 1.f, ambient = 1.f, fill = 0.2f; };
  Sun m_sun;
  bool m_test_unlit_shade = false;   /* TEMP issue 93 test (F8): the unlit shadowed (45 %) and dimmed indoors, as before */
  bool m_sun_shadows = false;   /* the GPU casts the sun's shadows: the game's own are left out */
  bool m_steady_light = false; /* STEADY LIGHT (PC EDITION): an explosion's light only adds to the world's */
  bool m_steady_cockpit = false; /* STEADY COCKPIT (both editions): the car the players ride in does not shake (frame_motion.h) */
  /* HELICOPTER IN FRONT (both editions, with REAL DEPTH): the helicopter of FILE 1's car chase
   * flies through the white building at the bend; it is drawn nearer the camera there, as much
   * smaller, so the picture is the game's and it shows in front of the building (helicopter_pull) */
  bool m_heli_front = false;

  /* HD HUD (hud_pack.h): export_polygons gives each polygon whose texture the pack replaces its
   * entry (GpuVertex::hud); its begin_textures() must have had this frame's texture RAM */
  const hud_pack::Pack *m_hud_pack = nullptr;
  /* --dump-hud: the textured polygons of the HUD's window (the one with m_hud_texture), those
   * with texture m_sight_texture (the lock-on sight's ring, in a window of its own), and how
   * each shows texel values 0-15 (CPU arithmetic: palette, colour tables and luma RAM needed) */
  int m_sight_texture = -1;
  void hud_textures(std::vector<hud_pack::TextureUse> &out) const;

  struct poly_vertex                                     /* MAME poly_manager vertex_t, 3 parameters used */
  {
    float x = 0, y = 0;
    std::array<float, 4> p{};
    poly_vertex() = default;
    poly_vertex(float x_, float y_) : x(x_), y(y_) {}
  };
  struct rectangle
  {
    int min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    rectangle() = default;
    rectangle(int a, int b, int c, int d) : min_x(a), max_x(b), min_y(c), max_y(d) {}
    rectangle &operator&=(const rectangle &o)
    {
      if (min_x < o.min_x) min_x = o.min_x;
      if (min_y < o.min_y) min_y = o.min_y;
      if (max_x > o.max_x) max_x = o.max_x;
      if (max_y > o.max_y) max_y = o.max_y;
      return *this;
    }
  };
  struct extent_param { float start, dpdx; };
  struct extent_t { int startx, stopx; extent_param param[3]; };

  struct plane { poly_vertex normal; float distance = 0; };
  struct texture_parameter { float diffuse = 0, ambient = 0; u32 specular_control = 0; float specular_scale = 0; };
  struct polygon
  {
    void *next = nullptr;
    poly_vertex v[8];
    u8 num_vertices = 3;
    u16 z = 0;
    u16 texheader[4] = {0, 0, 0, 0};
    u8 luma = 0;
    s32 texlod = 0;
    int16_t viewport[4] = {0, 0, 0, 0};
    int16_t center[2] = {0, 0};
    u8 window = 0;
    /* MOTION SMOOTH (frame_motion.h): which polygon this is from frame to frame (object, its
     * copy, the polygon in it), its corners before the clipping, and the clip planes it was
     * clipped with */
    uint64_t key = 0;
    u8 corners = 0;
    u16 planes = 0;
    u32 object = 0;            /* its object in FrameMotion's list of this list's objects */
    u32 part = 0;              /* which polygon of its object it is */
    poly_vertex corner[4];
    /* SUN shadows: lit by the sun, and its luma with none of the sun's light (in shadow) */
    bool sunlit = false;
    u8 shade = 0;
    /* HDR LIGHTING and BLOOM: the light the geometry gave it before the board's limit of 255
     * (specular highlights go past it), LIGHT_UNLIT for a texture shown unlit (diffuse 0: fire,
     * lamps, signs that shine), LIGHT_GIVEN for a luma the program gave as it is */
    int16_t light = -1;
  };
  struct quad_m2
  {
    poly_vertex v[4];
    u16 z = 0;
    u16 texheader[4] = {0, 0, 0, 0};
    u8 luma = 0;
    s32 texlod = 0;
  };
  struct raster_state
  {
    u16 const *texture_rom = nullptr;
    u32 texture_rom_mask = 0;
    int16_t viewport[4] = {0, 0, 0, 0};
    int16_t center[4][2] = {};
    u16 center_sel = 0;
    u32 reverse = 0;
    s32 z_adjust = 0;
    float polygon_z = 0;
    u8 master_z_clip = 0;
    u32 cur_command = 0;
    u32 command_buffer[32] = {};
    u32 command_index = 0;
    polygon poly_list[MAX_POLYGONS];
    u32 poly_list_index = 0;
    polygon *poly_sorted_list[0x10000] = {};
    u16 min_z = 0, max_z = 0;
    u16 texture_ram[0x10000] = {};
    u8 log_ram[0x8000] = {};
    u8 cur_window = 0;
    plane clip_plane[4][4];
  };
  struct geo_state
  {
    raster_state *raster = nullptr;
    u32 mode = 0;
    u32 const *polygon_rom = nullptr;
    u32 polygon_rom_mask = 0;
    u32 mesh_begin = 0x30100, mesh_current = 0x30100;
    u32 mesh_texture_start = 0x80c000, mesh_texture_begin = 0x80c000, mesh_texture_next = 0x80c000, mesh_texture_end = 0x80c000;
    u32 mesh_mode = 0;
    u32 mesh_uv[0x8000]{};
    float matrix[12] = {};
    poly_vertex focus, light;
    float lod = 0;
    float coef_table[32] = {};
    texture_parameter texture_parameters[32];
    u32 polygon_ram0[0x8000] = {};
    u32 polygon_ram1[0x8000] = {};
    Model2Video *state = nullptr;
  };
  struct m2_poly_extra_data
  {
    Model2Video *state;
    u32 lumabase, colorbase;
    u8 checker;
    u32 *texsheet[2];
    u32 texwidth, texheight, texx, texy;
    u8 texwrapx, texwrapy, texmirrorx, texmirrory, utex, utexminlod;
    u32 utexx, utexy;
    s32 texlod;
    u8 luma;
  };

  /* ---- machine memory the video reads; the host points these at its RAM ---- */
  const u32 *m_bufferram = nullptr;      /* 0x8000 words */
  const u8 *m_workram = nullptr;         /* the game's work RAM (0x500000), for its camera (SUN) */
  /* the camera's pitch as it was in the work RAM at the vblank (keep_camera): the pictures drawn
   * from a list may be made on another thread while the game is already at its next frame */
  int16_t m_pitch_kept = 0;
  void keep_camera() { if (m_workram) std::memcpy(&m_pitch_kept, m_workram + CAMERA_PITCH, 2); }
  uint32_t (*m_peek32)(uint32_t) = nullptr;   /* the program ROM (memory.h's bus_peek32), for the stage's scenery lists */
  const u8 *m_data_rom = nullptr;        /* the data ROM (0x2000000), for the models' table */
  size_t m_data_rom_size = 0;
  static constexpr u32 CAMERA_EYE = 0x6054;   /* in it: the camera's place in the world, 3 floats (0x506054) */
  static constexpr u32 CAMERA_YAW = 0x6090;   /* and its heading, a whole turn in 2^32 (0x506090; its top 16 bits): the world's x is at yaw from the camera's x towards its z */
  static constexpr u32 CAMERA_PITCH = 0x6090; /* the bottom 16 bits, signed, a whole turn in 2^16: how far it looks down, the world's up at (0, cos, sin) as the camera sees it */
  u32 *m_textureram0 = nullptr;          /* 0x80000 words each, packed as MAME's tex0_w/tex1_w do */
  u32 *m_textureram1 = nullptr;
  const u16 *m_palram = nullptr;         /* 0x2000 words */
  const u16 *m_colorxlat = nullptr;      /* 0x6000 words */
  const u8 *m_lumaram = nullptr;         /* 0x8000 bytes */
  u32 m_geo_read_start_address = 0;
  bool m_geo_mesh = false;               /* only Zero Gunner */
  u8 m_gamma_table[256]{};
  int16_t m_crtc_xoffset = 0, m_crtc_yoffset = 0, m_xoffs = 90, m_yoffs = -8;
  bool m_render_done = false, m_render_empty = true;
  uint64_t errors = 0;                   /* MAME fatalerror/logerror cases met */

  /* texture_rom: 16-bit words; polygon_rom: 32-bit words; sizes must be powers of two */
  Model2Video(const u16 *texture_rom, size_t texture_words, const u32 *polygon_rom, size_t polygon_words);
  ~Model2Video();
  void horizontal_sync_w(u16 data);
  void vertical_sync_w(u16 data);
  void model2_3d_zclip_w(u32 data);
  void geo_parse();                                  /* at vblank */
  /* draws the 3D layer over `bitmap` (WIDTH x HEIGHT, 0x00RRGGBB; 3D pixels replace it) */
  void rasterize();                      /* draws the parsed list once, into its own buffer */
  void render_polygons(u32 *bitmap);
  u32 polygon_count() const { return m_raster->poly_list_index + m_scene_left; }

  /* The parsed list for a GPU renderer: triangles in the rasterizer's order (first drawn wins),
   * projected to screen coordinates, with everything draw_scanline_* needs per polygon. */
  struct GpuVertex
  {
    float x, y;                /* screen position, pixel centres at +0.5 */
    float ooz, uoz, voz;       /* 1/z, u/z, v/z: linear in screen space */
    float order;               /* draw order, 0 = first (nearest), below 1 */
    int32_t header;            /* texheader[0] | luma << 16 */
    int32_t texture;           /* texheader[2] | (texheader[1] & 0xff) << 16 */
    int32_t color;             /* palette entry of the polygon (15 bits) */
    int32_t texlod;
    int16_t viewport[4];       /* min x, max x, min y, max y (inclusive) */
    int32_t hud;               /* HD HUD: the replacement of its texture (hud_pack.h), 0 none */
    /* SUN shadows: the corner before the projection (the camera's space), and the
     * polygon's luma in shadow | 0x100 lit by the sun (receives shadows) | 0x200 casts them;
     * HDR LIGHTING and BLOOM: | SCENE in the scene's window (not the sights' or the revolvers')
     * | UNLIT shown unlit (it shines: fire, lamps) | its light past 255 (polygon::light) << 12
     * | REAL tested against what is nearest (REAL DEPTH) */
    float view[3];
    int32_t sun;
    static constexpr int32_t SCENE = 0x400, UNLIT = 0x800;
    /* REAL DEPTH (vk_renderer.h): the scene's polygons left out where something else of the
     * scene is clearly in front of them on that pixel; not its sprites, flat pictures facing the
     * camera with see-through texels (fire, smoke, sparks), nor its checkered ones (the dotted
     * shadows on the ground), nor what lies flat (the ground, roads over roads), which the game places in front of or behind what they are on by the
     * board's order alone */
    static constexpr int32_t REAL = 1 << 24;
    /* EVEN TEXTURE: the texture's u (U_EVEN) or v (V_EVEN) is the same at every corner: a polygon
     * that takes one column or row of its texture, stretched (the strip at the foot of a shop
     * front, lying on the pavement, takes the column at its texture's edge). Interpolated across
     * the polygon the place wobbles by a hair either side of that column on a GPU, and a hair
     * past the texture's edge is its other side: dots of other texels along the strip
     * (snap_7129). poly.frag holds it to the corners' own */
    static constexpr int32_t U_EVEN = 1 << 25, V_EVEN = 1 << 26;
    /* WORLD MAP: a polygon of a piece of the game's world (tag_scene; tests: wide_scan.h) */
    static constexpr int32_t WORLD = 1 << 27;
  };
  /* SUN shadows: the direction the sun's light travels for the list just parsed, in the space of
   * GpuVertex::view (the camera's); t below 1 (MOTION SMOOTH) that much of the way from the
   * previous list's, as export_polygons places the polygons; false with no sun */
  bool sun_shadow_direction(float out[3], float t = 1.f) const;
  /* SUN shadows: the world's up and its origin in the same space, for the shadow map to stay put
   * in the world as the camera moves; false with no camera */
  bool sun_shadow_world(float up[3], float origin[3], float t = 1.f) const;
  /* SUN shadows: all the casters (m_casters: every polygon of the list's scene, those out of the
   * picture too), as triangles with only GpuVertex::view and sun (0x200), added to out; t below
   * 1: placed that much of the way from where they were in the previous list, as MOTION SMOOTH
   * places the polygons they shade */
  void export_casters(std::vector<GpuVertex> &out, float t = 1.f) const;
  /* t below 1 (MOTION SMOOTH): each polygon also drawn in the previous list is placed that much
   * of the way from where it was there to where it is now (its corners, clipped again) */
  void export_polygons(std::vector<GpuVertex> &out, float t = 1.f) const;
  /* SCENE DRAWN (src/scene/gpu.h; the tests' VC2_SCENE=draw): the list for a GPU that places and
   * lights the models itself. m_scene_draw: each object's faces are found or made (m_gpu_faces,
   * which only grows: the renderer takes what is new) while the list is parsed; export_scene
   * gives the picture's objects in the list's order, and what the vertex shader needs beside
   * them. The board's path still makes its polygons: the windows' roles, the HUD's boxes and
   * the wide screen's side scenery are judged from them (while both paths are there) */
  bool m_scene_draw = false;
  bool m_scene_listed = false;   /* the list just parsed has its objects' faces (m_scene_draw was on) */
  /* SCENE DRAWN on its own: with the sides' scenery from the world map nothing of the new path
   * reads the list's polygons (windows, HUD, the sides' judge, motion and sun go by the objects
   * and their faces), so an object whose faces are known is not put through the board's path
   * (geo_object_data). m_scene_left: the faces of those objects in this list (polygon_count) */
  bool m_scene_only = false;
  u32 m_scene_left = 0;
  struct ScenePicture
  {
    std::vector<scene::GpuInstance> instances;
    /* 4 floats each: FRAME_HEAD of the picture's own (export_scene), then each light setup's 32
     * shades (diffuse, ambient, specular scale, specular control) and 32 detail factors */
    std::vector<float> frame;
    /* the 1024 colours of the polygons, the rasterizer's detail table (0x8000 bytes), then the
     * HD HUD's textures of this picture, 2 words each: texture header words 0 | 2 << 16, entry */
    std::vector<uint32_t> tables;
    uint64_t faces = 0;        /* of all its objects */
    uint32_t left_out = 0;     /* objects it cannot draw (a model in the board's RAM) */
    uint32_t most_in_window = 0;   /* the faces of the window that has most */
    bool between = false;      /* made with the objects' motion since the previous list */
    uint32_t moving = 0;       /* objects drawn between two lists */
    uint32_t cutouts = 0;      /* objects with see-through textures in the scene's window (SMOOTH CUTOUTS) */
    /* SUN shadows: from here on the instances are objects gone from the list whose shadows are
     * going out (GpuInstance::GONE): not in the picture. boxes: each instance's faces' box in
     * its model's space (least x, y, z, most x, y, z), for the shadow map's reach */
    size_t gone_from = 0;
    std::vector<std::array<float, 6>> boxes;
    /* how many depths a float holds between the smallest ordinary one and 1, each the next
     * number up: scene.vert makes each face's place in the board's order one of them */
    static constexpr uint32_t ORDER_KEYS = 0x3f800000u - 0x00800000u;
    static constexpr size_t FRAME_HEAD = 8, SETUP = 40, COLORS = 1024, DETAIL = 0x2000;
  };
  const std::vector<scene::GpuFace> &scene_faces() const { return m_gpu_faces; }
  /* `between`: with each object's motion since the previous list (MOTION SMOOTH's pictures
   * between two lists); STEADY COCKPIT's always */
  void export_scene(ScenePicture &out, bool between) const;
  /* SEAMS: the corners of two pieces of scenery that nearly meet, joined (model2_video.cpp);
   * m_close_cracks off: as the game places them. m_cracks_closed: pairs joined, for tests */
  void close_cracks(std::vector<GpuVertex> &out) const;
  static constexpr float SEAM_GAP = 0.01f;       /* world units (a metre or so each): corners nearer are one point */
  static constexpr float SEAM_NEAREST = 0.05f;   /* corners nearer the camera than this are left alone */
  bool m_close_cracks = true;
  /* SEAMS, SCENE DRAWN with the WORLD MAP: the world's pieces are joined once (world/weld.h),
   * not their polygons in every picture: each piece's faces with its corners where they meet the
   * next piece's, which it is drawn with wherever it is in a list, the game's own or ours
   * (add_world_side). Not what the world does not have: props, enemies, a stage's intro */
  bool m_weld_world = false;
  uint64_t m_world_welded = 0;   /* objects drawn with joined faces (tests) */
  struct Seams   /* close_cracks' own tables, kept from one picture to the next */
  {
    struct Corner { int32_t c[3]; uint32_t i, next; };   /* its cell, its place in the list, the next one in its cell */
    struct Group { float x = 0.f, y = 0.f, n = 0.f; float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}; };
    std::vector<Corner> corner;
    std::vector<uint32_t> slot, cell, root, group_of;   /* the table of cells; each cell's first corner */
    std::vector<Group> group;
    std::vector<std::array<float, 2>> to;
  };
  mutable Seams m_seams;
  mutable uint64_t m_cracks_closed = 0;
  uint64_t interpolated = 0;             /* polygons placed between two lists by the last export */
  /* MAME's clip_polygon: v (num_vertices) on the inner side of the plane into vout; its count */
  static int32_t clip_polygon(poly_vertex *v, int32_t num_vertices, poly_vertex *vout, plane clip_plane);

  /* F9 snapshots (snapshot.h): what the geometrizer keeps from one list to the next (its
   * matrices, polygon RAM, texture parameters, the raster's windows...), all but the list
   * itself; loaded back, the same buffer RAM makes the same list */
  void save_state(std::vector<u8> &out) const;
  bool load_state(const std::vector<u8> &in);
  /* the parsed list as text, before it is drawn (--poly-dump): each object (MOTION SMOOTH's
   * places), then each polygon in the order of the list with its object, texture and corners
   * on the screen (board pixels) */
  void dump_polygons(FILE *f) const;

private:
  friend class WideScan;   /* (tests: the camera, the scene's corners) */
  std::unique_ptr<raster_state> m_raster;
  std::unique_ptr<geo_state> m_geo;
  std::vector<u32> m_destmap;            /* 512 x 512 */
  std::vector<u8> m_fillmap;
  m2_poly_extra_data m_extra{};
  struct SideSceneryKeep { float polygon_z; u16 center_sel; u32 reverse; u8 window; float matrix[12]; poly_vertex focus, light; float lod; u32 mode; };
  SideSceneryKeep m_side_keep{};   /* what the objects after it find as the game left it */
  using scanline_fn = void (Model2Video::*)(int32_t, const extent_t &, const m2_poly_extra_data &, int);
  scanline_fn m_render_callbacks[4];

  /* MOTION SMOOTH: the polygons followed from one list to the next (frame_motion.h) */
  std::unique_ptr<FrameMotion> m_motion;
  /* SUN: the world's axes as the camera saw them in the last list (columns x, up, z), and the
   * sun's light for the next list in the camera's space */
  float m_sun_world[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  bool m_sun_known = false, m_sun_ready = false;
  poly_vertex m_sun_light;
  /* SUN shadows: the sun's light for the list just parsed (unit), the focus of each window's
   * objects (each window has its camera: the lock-on sights' and the revolvers' are not the
   * scene's), and while one of them is parsed its polygon's luma in shadow for the next polygon
   * (-1 none) */
  float m_sun_now[3] = {0, 0, 0}, m_sun_focus[256][2] = {}, m_sun_focus_was[256][2] = {};
  const float *sun_focus(int window) const { static const float one[2] = {1, 1}; return m_sun_focus[window & 0xff][0] != 0.f ? m_sun_focus[window & 0xff] : one; }
  float m_sun_was[3] = {0, 0, 0};   /* the previous list's m_sun_now (MOTION SMOOTH's pictures between) */
  bool m_sun_was_ok = false;
  bool m_sun_now_ok = false, m_sun_shading = false;
  /* STEADY LIGHT (PC EDITION): an explosion's light only brightens what the world's light
   * lights (model2_video.cpp, geo_object_data); m_flash_on while an object lit by one is parsed */
  bool m_flash_on = false;
  poly_vertex m_flash_light;
  float flash_luminance(const poly_vertex &normal, float dotp, const texture_parameter &tp) const;
  void sun_fade(float &luminance, const poly_vertex &normal, float dotp, const texture_parameter &tp, int tp_index, bool with_specular);
  float m_game_ambient[32] = {};   /* the ambient the game gave the object's textures (the sun changes it) */
  int m_shade_next = -1;
  /* HDR LIGHTING, BLOOM: polygon::light of the next polygon */
  static constexpr int LIGHT_GIVEN = -1, LIGHT_UNLIT = -2;
  int m_light_next = LIGHT_GIVEN;
  /* HDR LIGHTING, BLOOM: nearer than this (camera space) a polygon rides with the camera (the
   * dashboard of the players' car is at 1.3, what the game shows in front of it from 40 on) */
  static constexpr float COCKPIT = 4.f;
  int m_sun_window = -1;        /* SUN shadows: the scene's window (most polygons); the lock-on sights, in one of their own, neither cast nor take them */
  void sun_follow_camera();
  /* SUN shadows: the game's camera for a list, from its work RAM: the world's axes as the camera
   * sees them (x, up, z, 3 floats each: m_sun_world) and its place in the world. A point c in the
   * camera's space (focus taken out) is at eye + (c.x, c.y, c.z along each axis) in the world */
  struct Camera { float axis[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, eye[3] = {0, 0, 0}; int32_t yaw = 0; bool ok = false; };
  Camera m_cam, m_cam_was;      /* this list's and the previous one's */
  bool m_cam_cut = false;       /* this list's camera jumped from the previous one's (another shot): nothing blended between */
  float m_sun_sv[3] = {0, -1, 0};   /* the sun's light along the world's axes */
  /* SUN: the camera exactly as the geometrizer had it for this list, from the scenery. The game
   * sends the whole list of fixed scenery of its stretch of the stage every frame (0x1d6b8;
   * wide_scenery.cpp), each piece at a place of the program ROM's table (0x63374): one with no
   * turn of its own has the camera's matrix times its move, so its matrix and its place give the
   * camera, its shake too. False with no two pieces agreeing on one (the RAM's camera then) */
  /* (window: the scene's, -1 m_sun_window; of_stretch: the list's stretch of the ride, -1 the work
   * RAM's now; matrix: the camera's as the board has an object's, 12 floats; turned: from the
   * pieces with a turn of their own too, turned back) */
  bool scenery_camera(Camera &out, int window = -1) const;
  static constexpr uint32_t SCENERY_LISTS = 0x63374;   /* [stage][route][stretch] (program ROM) */
  static constexpr size_t MODELS = 0x4c8000;           /* the models' table in the data ROM (the game copies it to 0x200000) */
  static constexpr uint32_t LAST_MODEL = 0xbb2;
  /* SCENE (src/scene/): this list's objects as instances, each a model with the matrix, light and
   * lens the game gave it, kept beside the polygons the board's path makes of them; and the
   * models as meshes, each made once. The first step towards drawing as a renderer of today
   * does, from meshes and matrices: for now the picture is the board's path's, and the list is
   * read by the SUN's camera (scenery_camera) and by the check below */
  scene::DrawList m_scene;
  void scene_window();
  scene::MeshCache m_meshes;
  /* VC2_SCENE=check (tests): each object's words for the rasterizer worked out again from its
   * mesh and its instance (scene::board_words) and compared with the board's path's, bit for
   * bit; where a PC option relit the object (SUN, STEADY LIGHT) the light's bits are left out */
  struct SceneCheck
  {
    bool on = false;
    std::vector<u32> words;        /* the board's path's, for the object being parsed */
    scene::BoardWords again;
    uint64_t lists = 0, objects = 0, most = 0, same = 0, same_relit = 0, differ = 0, not_rom = 0, loose = 0;
    uint64_t faces = 0, points_ram = 0, headers_ram = 0, setups = 0, windows_off = 0, scaled = 0, aside = 0;
    std::unordered_map<u32, uint64_t> looks;   /* each model's texture points and headers the first time */
    uint64_t other_looks = 0;             /* objects of a model seen with other ones since */
  } m_scene_check;
  std::vector<u32> *m_push_log = nullptr;   /* the words handed to the rasterizer, kept while an object is parsed */
  /* SCENE DRAWN: what export_scene needs of each object beside its instance (m_scene.instances'
   * order): its faces in m_gpu_faces, STEADY LIGHT's second light, and what the wide screen's
   * side scenery came to (keep_if_aside, judge_aside) */
  void inside_to_come(geo_state &geo, u32 oba, bool sun);
  struct SceneMore
  {
    u32 first_face = 0, faces = 0;
    u32 object = 0;            /* FrameMotion's number for it */
    float flash[4] = {0.f, 0.f, 0.f, 0.f};
    enum : u8 { WHOLE, LEFT_OUT, ITS_SIDES } aside = WHOLE;
    bool cutouts = false;      /* some of its faces have a see-through texture (SMOOTH CUTOUTS) */
    bool casts = false;        /* lit by the sun: its faces cast shadows (not the side scenery keep_casters_aside refuses) */
    float box[6] = {};         /* its faces' corners in the model's space: least x, y, z, most x, y, z */
  };
  std::vector<SceneMore> m_scene_more;
  /* SCENE DRAWN: the sun as this list's polygons are lit by it, taken before the list is parsed
   * (once it is, m_sun_light and m_sun_share are the next list's, and m_cam this one's) */
  struct SceneSun { bool ready = false; float light[3] = {0.f, 0.f, 0.f}, share = 1.f, up[3] = {0.f, 1.f, 0.f}; } m_scene_sun;
  std::vector<scene::GpuFace> m_gpu_faces;
  /* a model painted from two addresses (and, when one is in the RAM, with what words) */
  struct Look { u32 first_face = 0, faces = 0; bool cutouts = false; float box[6] = {}; };
  std::map<std::tuple<u32, u32, u32, uint64_t>, Look> m_gpu_looks;
  /* SCENE DRAWN, SUN shadows: the casters as objects (the usual path: polygon by polygon,
   * m_casters). m_object_cast: each object of this list that casts, by its key (FrameMotion's),
   * with how much (coming in over CASTER_FADE lists, as m_caster_in) and where it is, to go on
   * casting when it leaves the list: m_objects_gone, where it was in the world, going out.
   * lamp: how much each of its faces is not the ceiling, for the ceiling's lamps (SUN indoors; as
   * m_lamp_in for a polygon) */
  struct ObjectCast { float in = 1.f; u32 first_face = 0, faces = 0; float matrix[12] = {}, box[6] = {}; std::vector<float> lamp; u8 window = 0; };
  std::unordered_map<uint64_t, ObjectCast> m_object_cast;
  struct GoneObject { u32 first_face, faces; float world[12], box[6], in; std::vector<float> lamp; u8 window; };
  std::vector<GoneObject> m_objects_gone;
  void fade_objects();
  void scene_faces_for(const scene::Instance &in, SceneMore &more);
  scene::Instance &scene_instance(geo_state &geo, u32 command, u32 tpa, u32 tha, u32 oba, u32 links, const float *matrix, float scale, float lod, u32 tag);
  /* the scene's window (most polygons), and the HUD's with the boxes around its revolvers
   * (m_hud_texture; x0 y0 x1 y1, board pixels; -1: none) */
  void picture_windows(int &scene_window, int &hud_window, float box[2][4]) const;
  /* SCENE DRAWN, the same from the list's objects and their faces: no polygon of the board's path */
  int faces_window() const;
  void hud_from_faces(int &hud_window, float box[2][4]) const;
  void scene_check(const scene::Instance &in, bool relit);
public:
  void scene_report() const;
private:
  /* WORLD MAP: each of m_scene.instances' piece of the world (its instance there), or -1 */
  std::vector<int> m_scene_tags;
  std::unordered_multimap<uint64_t, uint32_t> m_shape_models;   /* an object's (tpa, tha, oba): the models with it (the models' table) */
  void tag_scene();
  void add_world_side(geo_state &geo, int stretch);
  Camera m_side_cam;                 /* the camera add_world_side found, for the list m_side_cam_list (m_extra_list's count) and window */
  uint32_t m_side_cam_list = ~0u;
  int m_side_cam_window = -1;
  /* the pieces add_world_side put in this list where the camera sees them, judged once the list is
   * whole (judge_world_side): its scene instance, which of the world's it is, and whether the
   * game's own list had it in the list before (its stretch ended) */
  struct WorldSide { size_t instance; int piece; bool was_own, beside, prop, to_come; };   /* (prop: `piece` is one of m_props_to_come) */
  std::vector<WorldSide> m_world_sides;
  void judge_world_side();
  /* the stretch of the last list add_world_side was called in (m_side_stretch_list: m_extra_list's
   * count), of which stage and route (m_dressing's), and the one of the time before when that was
   * another of the same ride: what the game's own list had then */
  uint32_t m_side_ride = ~0u;
  int m_side_stretch = -1, m_side_before = -1;
  uint32_t m_side_stretch_list = ~0u;
  /* SEAMS: for each world (world::World::id), each piece's faces as its model has them (`from`:
   * the first one in m_gpu_faces) and joined to the pieces next to it (`to`; ~0: nothing of it
   * moved) */
  struct WorldWeld { std::vector<u32> from, to; uint64_t corners = 0, moved = 0, pieces = 0; };
  std::map<uint64_t, WorldWeld> m_world_welds;
  const WorldWeld &world_weld();
  u32 welded(int piece, u32 first_face);   /* (may add to m_gpu_faces: no pointer into it kept across) */
  /* a piece's number in the maps the side scenery is followed by (m_extra_shown and the others):
   * apart from the ones the game sends itself (screen::EXTRA_ID) */
  static constexpr uint32_t WORLD_PIECE = 0x40000000;
public:
  /* WORLD MAP drawn by the renderer: for each of m_world's instances, not 0 when the game made a
   * prop of it (rt_world_props), and how many stretches away a piece may be (rt_world_reach) */
  const std::vector<uint8_t> *m_world_props = nullptr;
  /* PROPS TO COME (rt_props_to_come): what the game is about to make, shown before it does
   * (add_world_side), those the adapter says (m_props_to_come_shown); and those the game has made
   * in this list, each with the object of the game's own that takes over (m_props_made) */
  const std::vector<world::Prop> *m_props_to_come = nullptr;
  const std::vector<uint8_t> *m_props_to_come_shown = nullptr;
  std::vector<std::pair<u32, u32>> m_props_made;
  uint64_t m_props_to_come_drawn = 0;   /* (tests) */
  int m_world_reach = 1, m_world_near = 1;
  uint64_t m_world_side = 0, m_world_side_cast = 0, m_world_side_out = 0, m_world_side_whole = 0;   /* pieces added, for their shadow only; pieces judged out, drawn whole (tests) */
private:
  static void to_world(const Camera &cam, const float *c, float *w);
  static void to_camera(const Camera &cam, const float *w, float *c);
  /* SUN shadows: every polygon of the list lit by the sun that casts a shadow (neither
   * checkered: the game's own dotted shadows, nor translucent), those the rasterizer leaves out
   * too: out of the picture, behind the camera, facing away from it. The game sends all its
   * scenery of the stretch every frame, so what casts a shadow into the picture is in the list
   * even when it is not in the picture. Each with its key (MOTION SMOOTH's, from its object's and
   * its place in it), its object, window and corners in the camera's space (focus taken out) */
  struct Caster { uint64_t key; u32 object, part; u8 window, corners; float c[4][3]; };
  std::vector<Caster> m_casters;
  static constexpr size_t MAX_CASTERS = 65536;
  bool m_keep_casters = false;   /* SUN shadows on: m_casters taken while the list is parsed */
  std::unordered_map<uint64_t, Caster> m_casters_was;   /* the previous list's, by key */
  /* SUN shadows: a caster's shadow comes in over CASTER_FADE lists when it first casts, and one
   * that is gone (left the list) goes out over as many, where it was in the world: no shadow
   * appears or vanishes at once (a building joining the list at a stretch change, an enemy that
   * falls). m_caster_in: how much each one of this list casts, by key, 0 to 1 */
  static constexpr float CASTER_FADE = 20.f;
  std::unordered_map<uint64_t, float> m_caster_in;
  /* SUN indoors: how much each caster of this list is not the ceiling (lamp_cast), by key, going
   * from none to all over LAMP_FADE lists at the most; followed out of doors too, ready when the
   * lamps come */
  static constexpr float LAMP_FADE = 40.f;
  std::unordered_map<uint64_t, float> m_lamp_in;
  float lamp_cast(const float (*c)[3], int corners) const;
  struct GoneCaster { float w[4][3]; u8 window, corners; float in, lamp; };
  std::vector<GoneCaster> m_casters_gone;
  void fade_casters();
  /* SUN indoors: inside the game's buildings, stations and trains, the game's own light and none
   * of the sun's shadows. m_sun_share: how much of the light is the sun's, 1 out, 0 in, eased
   * (smoothstep) from m_sun_walk, which goes in over FADE_IN lists and out over FADE_OUT. The
   * game counts a building as entered while the camera still walks the street to its door: going
   * in starts only once a roof is less than ROOF_HIGH over the ground ROOF_AHEAD in front of the
   * camera (m_under_roof), or INSIDE_LATE lists after the game said so */
  void follow_indoors();
  static constexpr float FADE_IN = 60.f, FADE_OUT = 60.f;
  /* inside, the game's light at INDOOR_LIGHT: a room no brighter than on the board (the jewelry
   * shop about 64 against 65; chosen by eye), and going in from the street's shade is not a glare */
  static constexpr float INDOOR_LIGHT = 0.7f;
  float m_sun_share = 1.f, m_sun_walk = 1.f;
  static constexpr float ROOF_AHEAD = 4.f, ROOF_LOW = 0.3f, ROOF_HIGH = 8.f;
  static constexpr int INSIDE_LATE = 240;
  bool m_under_roof = false;
  int m_inside_lists = 0;
  /* how high over the ground `ahead` in front of the camera the lowest of this list's casters
   * straight up is (over ROOF_LOW); none: a negative height */
  float roof_over(float ahead) const;
  /* SUN indoors with SUN SHADOWS: the shadows of the ceiling's lamps, a light fixed in the world
   * LAMP_ELEVATION degrees up (m_lamp_now: towards the scene, as m_sun_now); in their shadow a
   * polygon keeps LAMP_SHADE of the game's light. The ceiling, where the lamps are, casts none: a
   * caster wholly higher over the eye than LAMP_CEILING_LOW (world units, about metres) casts less
   * the higher it is, nothing from LAMP_CEILING (once all or nothing over 0.9: a stairway's
   * sloping ceiling comes nearer the eye and goes farther again as the camera walks down the
   * steps, and its shadow came and went over the whole landing at once) */
  static constexpr float LAMP_ELEVATION = 70.f, LAMP_SHADE = 0.6f, LAMP_CEILING_LOW = 0.7f, LAMP_CEILING = 1.1f;
  /* going in: the sun's shadows whole while m_sun_share is over SUN_SHADOWS_WHOLE, the lamps' under
   * LAMPS_BELOW (and the game's dotted shadows with them) */
  static constexpr float SUN_SHADOWS_WHOLE = 0.4f, LAMPS_BELOW = 0.2f;
  /* the lamps light a room from overhead: their shadows fall on the floor, not on the walls (a
   * floor: its normal within LAMP_FLOOR of up) */
  static constexpr float LAMP_FLOOR = 0.8f;
  float m_lamp_now[3] = {0, -1, 0}, m_lamp_was[3] = {0, -1, 0};
  void render_frame_start();
  void model2_3d_render(polygon *poly, const rectangle &cliprect);
  void raster_polygon(const rectangle &clip, scanline_fn fn, const poly_vertex *v, int n);
  template <bool Translucent> void draw_scanline_solid(int32_t scanline, const extent_t &extent, const m2_poly_extra_data &object, int threadid);
  template <bool Translucent> void draw_scanline_tex(int32_t scanline, const extent_t &extent, const m2_poly_extra_data &object, int threadid);
  template <bool Translucent> u32 fetch_bilinear_texel(const m2_poly_extra_data &object, s32 miplevel, s32 fu, s32 fv);
  static u16 get_texel(u32 base_x, u32 base_y, int x, int y, const u32 *sheet);

  const u32 *geo_process_command(geo_state &geo, u32 opcode, const u32 *input, bool *end_code);
  const u32 *geo_nop(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_object_data(geo_state &geo, u32 opcode, const u32 *input);
  void keep_if_aside(u32 first);
  void judge_aside();
  void keep_casters_aside(bool kept);
  const u32 *geo_direct_data(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_window_data(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_texture_data(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_polygon_data(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_texture_parameters(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_mode(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_zsort_mode(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_focal_distance(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_light_source(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_matrix_write(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_mesh_mode(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_mesh_draw(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_mesh_flush(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_translate_write(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_data_mem_push(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_test(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_end(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_dummy(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_log_data(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_lod(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_code_upload(geo_state &geo, u32 opcode, const u32 *input);
  const u32 *geo_code_jump(geo_state &geo, u32 opcode, const u32 *input);
  void geo_parse_np_ns(geo_state &geo, const u32 *input, u32 count);
  void geo_parse_np_s(geo_state &geo, const u32 *input, u32 count);
  void geo_parse_nn_ns(geo_state &geo, const u32 *input, u32 count);
  void geo_parse_nn_s(geo_state &geo, const u32 *input, u32 count);
  void model2_3d_push(raster_state *raster, u32 input);
  template <unsigned NumVerts> void model2_3d_process_polygon(raster_state *raster, u32 attr);
  inline void model2_3d_project(polygon *poly);
  inline u16 float_to_zval(float floatval, s32 z_adjust);
  inline bool check_culling(raster_state *raster, u32 attr, float min_z, float max_z);
};
