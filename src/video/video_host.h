/* Glue between the board/bus of the reference hosts and Model2Video: runs the geometrizer at
 * every vblank that starts a frame (MAME screen_vblank) and writes chosen frames as PPM files. */
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "../runtime/model2_board.h"
#include "model2_video.h"
#include "snapshot.h"
#include "hud_pack.h"
#include "sys24_tiles.h"

struct VideoHost
{
  std::vector<uint16_t> texrom;
  std::vector<uint32_t> polyrom, tex0, tex1, frame, front;
  uint32_t pens[0x1000];
  std::vector<uint8_t> luma;
  std::unique_ptr<Model2Video> video;
  std::string outdir;
  int layers = 7;                         /* 1 back tilemaps, 2 polygons, 4 front tilemaps */
  /* For a GPU renderer (compose(false)) the back planes go in `back`, wide_hud::WIDTH across with
   * the board's picture in the middle, drawn `back_side` columns out at each side (wide screen:
   * the sky goes on as its map wraps) */
  std::vector<uint32_t> back;
  int back_side = 0;
  bool back_stretch = false;              /* stretch every back plane over the sides (a game in play) */
  /* the smooth sky (PC EDITION): with back_stretch, the back planes (the sky) are drawn at the board's size alone,
   * in the middle, and back_squeeze says how much the renderer narrows the wide picture's x to
   * reach them (board width over the picture's), so it stretches them itself, smoothly; 0 when
   * they were stretched here (pixel columns repeated) or not at all */
  bool back_smooth = false;
  float back_squeeze = 0.f;
  /* SKY TURN (the window, PC EDITION and ARCADE ORIGINAL alike, no menu row): the game scrolls its sky by its camera's heading at 4096 pixels a
   * turn and never scales it, while the scenery turns and zooms with the focus (0x506044, some
   * 700 to 4300 pixels a radian), so the sky seems dragged round with the camera and stays put
   * as it zooms. With sky_world the sky is far away in the world instead: the stage's whole
   * panorama (data ROM) on a cylinder round the camera, 4096 pixels a turn as the game has it,
   * seen through the camera's lens (its focus: the sky turns and zooms as the scenery does, and
   * is right at a wide picture's edges too), its horizon where the game projects it, and as
   * wide as the picture (`back`), nothing stretched. back_wide (out): this picture's back planes were drawn
   * so, the sky over the whole of `back` (the smooth sky then only smooths, back_squeeze 1) */
  bool sky_world = false;
  bool back_wide = false;
  /* SKY TURN with MOTION SMOOTH: how far the sky moved in the last game frame, in board pixels
   * (x across, y down the map): a picture between frames shows it that much less of the way;
   * and the camera's focus then and now, and the horizon's row now (sky_between) */
  float sky_step[2] = {0.f, 0.f};
  float sky_focus[2] = {1.f, 1.f}, sky_horizon = 0.f;
  /* The pictures between frames are made from this frame's back planes, stretched: one of them
   * that sees more sky than the planes hold (the camera zooming in: the frame before saw more)
   * had only their last rows and columns to repeat, streaks at the sky's edges while the zoom
   * closed fast (snap_19121). With sky_open (MOTION SMOOTH on) the sky is drawn for the more
   * open of the two views, sky_drawn its focus (sky_step[0] is in pixels at sky_focus[1]) */
  bool sky_open = false;
  float sky_drawn = 1.f;
  /* the back planes of a picture t of the way from the last frame to this one (VkRenderer::sky_shift, sky_zoom) */
  void sky_between(float t, float shift[2], float &zoom) const;
  /* The shot flash: at each shot the game fills its front planes with one opaque colour for a
   * frame (white). `flash` says this frame is one; with `no_flash` the last front planes
   * without it are shown instead, and the last back planes too (compose()) */
  bool flash = false, no_flash = false;
  std::vector<uint32_t> last_front, last_back;
  bool last_back_wide = false;
  float last_back_squeeze = 0.f;
  /* HD HUD (hud_pack.h). With a pack, compose(false) also gives front_ref: for each pixel of the
   * front planes Sys24Tiles::ref (front's layout), and the shot flash leaves it empty. With a
   * dumper, every frame's front planes (not a flash) and the textures of the HUD's polygons go to
   * it (--dump-hud) */
  hud_pack::Pack *hud = nullptr;
  hud_pack::Dumper *hud_dump = nullptr;
  std::vector<uint32_t> front_ref, last_front_ref;
  uint64_t every = 0, first = 0;          /* write a frame every `every` frames from `first` */
  uint64_t written = 0, parsed = 0, max_polys = 0;
  /* F9 snapshots (snapshot.h): with a recorder, every vblank keeps its frame (the RAMs and the
   * geometrizer's state as they are just before it runs) in the ring; snap() asks for the film
   * around the frame on screen, written to snap_dir once the frames after it are in */
  std::unique_ptr<snapshot::Recorder> recorder;
  std::string snap_dir = "out/snap";
  /* the film's name without its extension (snap_dir/snap_FRAME), "" while one is being taken */
  std::string snap(const Model2Board &b);
  /* --replay: frame i of a film back into the RAMs, the board and the geometrizer; the next
   * vblank() draws it as it was drawn then */
  bool load_frame(const snapshot::Film &film, size_t i, Model2Board &b, std::string &error);
  /* called before a frame's lists and RAMs are touched (vblank, load_frame): the window, which may
   * be drawing pictures from them on another thread, keeps that thread off them from here on */
  std::function<void()> before_frame;
  /* the palette and the colour tables as they were when the frame was composed (Model2Video's
   * m_palram and m_colorxlat point here): the game may be writing its next frame's meanwhile */
  std::vector<uint16_t> pal_kept, xlat_kept;
  /* called at every vblank after the geometrizer: inputs, window... */
  void (*on_frame)(VideoHost &, Model2Board &) = nullptr;

  /* datadir holds textures.bin and polygons.bin (tools/romtool.py) */
  bool start(const std::string &datadir, Model2Board &b);

  /* as after power on (the ROMs stay); also when the machine is reset (QUIT TO MAIN MENU) */
  void reset(Model2Board &b);

  /* MAME tex0_w/tex1_w: each 32-bit write keeps its low 16 bits; two of them make one word */
  static void pack_texture(const std::vector<uint8_t> &raw, std::vector<uint32_t> &out);

  void vblank(Model2Board &b);

  /* Draws the current frame into `frame` (0xffRRGGBB, WIDTH x HEIGHT). With cpu_3d false it
   * stops short for a GPU renderer: `frame` has the back planes only, `front` the front planes
   * (alpha 0 where empty) and tex0/tex1/luma the packed texture and luma RAM. */
  void compose(bool cpu_3d = true);

  void shot(Model2Board &b);

  void report() const;

private:
  /* SKY TURN: the stage's panorama while the game streams it (follow_sky, at each vblank), and
   * the panorama's x at the middle of the picture (the game's own at the frame's heading), the
   * focus, and how far both moved since the last frame (dx in screen pixels, dv) */
  struct SkyFollow { const uint8_t *pano = nullptr; int rows = 0; bool on = false; uint16_t heading = 0; double x = 0.0, dx = 0.0; float focus = SKY_SCALE;
                     uint16_t v_now = 0; double dv = 0.0, v_fine = 0.0, v_speed = 0.0; float focus_before = SKY_SCALE;
                     float eye[3] = {0.f, 0.f, 0.f}; };
  SkyFollow sky;
  std::vector<int> sky_cols;
  std::vector<float> sky_u, sky_c, sky_e;
  /* map 3 with the panorama as palette indexes (Sys24Tiles::Sky::image), drawn again when its tiles change */
  std::vector<uint16_t> sky_image;
  uint64_t sky_image_key = 0;
  std::vector<bool> sky_used;
  /* the panorama's pixels a radian: the game's own (4096 a turn); the sky is that much of the
   * picture at a focus of as many pixels a radian, bigger as the camera zooms in */
  static constexpr double SKY_SCALE = 2048.0 / 3.141592653589793;
  void follow_sky();
  /* the panorama, its x for each column from -side and whether map 3 holds what the game streamed of it */
  bool sky_ready(Sys24Tiles::Sky &out, int side);
  /* of the buffer's columns beyond the 4:3 picture, how many a picture made from this frame can
   * show of the sky: the picture's own `side`, and what MOTION SMOOTH's pictures between frames
   * reach beyond it (sky_between). After sky_ready() */
  int sky_reach(int side) const;
};
