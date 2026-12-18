/* VideoHost (video_host.h) */
#include "video_host.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include "../common/workers.h"
#include "sys24_tiles.h"
#include "wide_hud.h"
#include "../runtime/memory.h"
#include "../runtime/i960_rt.h"
#include "../common/files.h"

bool VideoHost::start(const std::string &datadir, Model2Board &b)
{
  std::vector<uint8_t> t, p;
  if (!files::read(datadir + "textures.bin", t) || !files::read(datadir + "polygons.bin", p)) return false;
  texrom.assign(0x400000 / 2, 0);                       /* ROM_REGION16_LE 0x400000 "textures" */
  memcpy(texrom.data(), t.data(), std::min(t.size(), texrom.size() * 2));
  polyrom.assign(0x2000000 / 4, 0);                     /* ROM_REGION32_LE 0x2000000 "polygons" */
  memcpy(polyrom.data(), p.data(), std::min(p.size(), polyrom.size() * 4));
  rt_polygon_rom = polyrom.data(), rt_polygon_words = polyrom.size();   /* WORLD MAP: the models' boxes (wide_scenery.cpp) */
  reset(b);
  return true;
}

void VideoHost::reset(Model2Board &b)
{
  tex0.assign(0x80000, 0); tex1.assign(0x80000, 0); luma.assign(0x8000, 0);
  frame.assign(Model2Video::WIDTH * Model2Video::HEIGHT, 0);
  front.assign(frame.size(), 0);
  back.assign(size_t(wide_hud::WIDTH) * Model2Video::HEIGHT, 0);
  last_front.clear(); last_back.clear(); flash = false;
  sky = SkyFollow{};
  video = std::make_unique<Model2Video>(texrom.data(), texrom.size(), polyrom.data(), polyrom.size());
  if (const char *sun = getenv("VC2_SUN"))      /* SUN prototype: azimuth,elevation[,gain,ambient,fill,shade], or 1 */
  {
    Model2Video::Sun &s = video->m_sun;
    s.on = true;
    video->m_sun_shadows = getenv("VC2_SHADOWS") != nullptr;   /* (the window sets it each frame too) */
    if (strcmp(sun, "1") != 0) sscanf(sun, "%f,%f,%f,%f,%f", &s.azimuth, &s.elevation, &s.gain, &s.ambient, &s.fill);
  }
  b.wiring.on_vblank = [](Model2Board &board, void *self) { static_cast<VideoHost *>(self)->vblank(board); };
  b.wiring.on_vblank_ctx = this;
}

void VideoHost::pack_texture(const std::vector<uint8_t> &raw, std::vector<uint32_t> &out)
{
  for (size_t i = 0; i < out.size() / 2; i++)
  {
    const uint8_t *q = raw.data() + i * 8;
    out[i] = uint32_t(q[0]) | uint32_t(q[1]) << 8 | uint32_t(q[4]) << 16 | uint32_t(q[5]) << 24;
  }
}

/* what a snapshot keeps of each frame besides the board's registers: the geometrizer's state,
 * then the RAMs (work RAM too: the game's state, which the window reads) */
static const struct { const char *name; Ram ram; } SNAP_RAMS[] = {
  {"work", Ram::Work}, {"buffer", Ram::Buffer}, {"texture0", Ram::Texture0}, {"texture1", Ram::Texture1},
  {"tile", Ram::Tile}, {"char", Ram::Char}, {"palette", Ram::Palette}, {"colorxlat", Ram::ColorXlat},
  {"luma", Ram::Luma}};

static void keep_frame(VideoHost &host, const Model2Board &b)
{
  snapshot::Recorder &r = *host.recorder;
  static std::vector<uint8_t> state;
  host.video->save_state(state);
  if (r.names.empty())
  {
    r.names.push_back("video"); r.sizes.push_back(state.size());
    for (const auto &m : SNAP_RAMS) { r.names.push_back(m.name); r.sizes.push_back(bus_ram(m.ram).size()); }
  }
  snapshot::Frame f;
  f.regs = {b.frames, b.geo_read_start, b.zclip, b.videocontrol, b.xhout, b.xvout};
  f.parts.push_back(snapshot::cut(state.data(), state.size(), r.last(0)));
  for (size_t i = 0; i < std::size(SNAP_RAMS); i++)
  {
    const std::vector<uint8_t> &ram = bus_ram(SNAP_RAMS[i].ram);
    f.parts.push_back(snapshot::cut(ram.data(), ram.size(), r.last(i + 1)));
  }
  if (!r.add(std::move(f))) return;
  const snapshot::Film film = r.film();
  char name[64];
  snprintf(name, sizeof name, "/snap_%llu.vc2s", (unsigned long long)film.marked);
  const std::string path = host.snap_dir + name;
  if (snapshot::write(path, film)) printf("snapshot: %s (%zu frames)\n", path.c_str(), film.frames.size());
  else printf("snapshot: cannot write %s\n", path.c_str());
}

std::string VideoHost::snap(const Model2Board &b)
{
  if (!recorder || recorder->recording()) return "";
  std::error_code ec;
  std::filesystem::create_directories(snap_dir, ec);
  recorder->mark(b.frames);
  return snap_dir + "/snap_" + std::to_string(b.frames);
}

bool VideoHost::load_frame(const snapshot::Film &film, size_t i, Model2Board &b, std::string &error)
{
  if (before_frame) before_frame();
  const snapshot::Frame &f = film.frames[i];
  const int part = film.find("video");
  std::vector<uint8_t> state;
  if (part >= 0) { state.resize(film.sizes[part]); snapshot::join(f.parts[part], state.data(), state.size()); }
  if (part < 0 || !video->load_state(state)) { error = "the snapshot was taken by another version of the game"; return false; }
  for (const auto &m : SNAP_RAMS)
    if (const int k = film.find(m.name); k >= 0)
    {
      std::vector<uint8_t> &ram = bus_ram(m.ram);
      snapshot::join(f.parts[k], ram.data(), ram.size());
    }
  b.frames = f.regs.frame; b.geo_read_start = f.regs.geo_read_start; b.zclip = f.regs.zclip;
  b.videocontrol = f.regs.videocontrol; b.xhout = f.regs.xhout; b.xvout = f.regs.xvout;
  return true;
}

void VideoHost::vblank(Model2Board &b)
{
  if (before_frame) before_frame();
  Model2Video &v = *video;
  v.m_bufferram = reinterpret_cast<const uint32_t *>(bus_ram(Ram::Buffer).data());
  v.m_workram = bus_ram(Ram::Work).data();
  v.keep_camera();
  v.m_peek32 = bus_peek32;
  v.m_data_rom = bus_data().data(), v.m_data_rom_size = bus_data().size();
  v.m_geo_read_start_address = b.geo_read_start;
  v.m_world = rt_world_map || rt_world_known ? rt_world_now() : nullptr;   /* WORLD MAP (wide_scenery.cpp), when asked for */
  v.m_world_props = rt_world_props(), v.m_world_reach = rt_world_side_reach(), v.m_world_near = rt_world_near();
  v.m_props_to_come = rt_props_to_come(), v.m_props_to_come_shown = rt_props_to_come_shown();   /* PROPS TO COME */
  v.model2_3d_zclip_w(b.zclip);
  v.horizontal_sync_w(b.xhout);
  v.vertical_sync_w(b.xvout);
  if (recorder) keep_frame(*this, b);
  if ((b.videocontrol & 1) == 0 || (b.frames & 1) == 0)
  {
    v.geo_parse();
    parsed++;
    if (v.polygon_count() > max_polys) max_polys = v.polygon_count();
  }
  follow_sky();
  if (on_frame) on_frame(*this, b);
  if (every && b.frames >= first && (b.frames - first) % every == 0) shot(b);
}

void VideoHost::compose(bool cpu_3d)
{
  Model2Video &v = *video;
  const std::vector<uint8_t> &pal = bus_ram(Ram::Palette), &xlat = bus_ram(Ram::ColorXlat);
  pal_kept.resize(pal.size() / 2); xlat_kept.resize(xlat.size() / 2);
  memcpy(pal_kept.data(), pal.data(), pal_kept.size() * 2);
  memcpy(xlat_kept.data(), xlat.data(), xlat_kept.size() * 2);
  v.m_palram = pal_kept.data();
  v.m_colorxlat = xlat_kept.data();
  /* MAME model2_state::screen_update: palette, back planes, 3D, front planes.
   * The 3D picture and the front planes are drawn on other threads meanwhile. */
  for (int i = 0; i < 0x1000; i++)
  {
    const uint16_t c = v.m_palram[i];
    const uint8_t r = v.m_gamma_table[v.m_colorxlat[0x0080 / 2 + ((c >> 0) & 0x1f) * 0x100] & 0xff];
    const uint8_t g = v.m_gamma_table[v.m_colorxlat[0x4080 / 2 + ((c >> 5) & 0x1f) * 0x100] & 0xff];
    const uint8_t bl = v.m_gamma_table[v.m_colorxlat[0x8080 / 2 + ((c >> 10) & 0x1f) * 0x100] & 0xff];
    pens[i] = 0xff000000u | uint32_t(r) << 16 | uint32_t(g) << 8 | bl;
  }
  Sys24Tiles tiles;
  tiles.tile_ram = reinterpret_cast<const uint16_t *>(bus_ram(Ram::Tile).data());
  tiles.char_ram = reinterpret_cast<const uint16_t *>(bus_ram(Ram::Char).data());
  tiles.pens = pens;
  std::vector<uint32_t> tile_ref, cells;
  Workers::Group polygons, front_planes;
  if (layers & 2)
    polygons.start([this, &v, cpu_3d] {
      pack_texture(bus_ram(Ram::Texture0), tex0);
      pack_texture(bus_ram(Ram::Texture1), tex1);
      const std::vector<uint8_t> &lr = bus_ram(Ram::Luma);
      for (size_t i = 0; i < luma.size(); i++) luma[i] = lr[i * 4];     /* umask32 0x000000ff */
      v.m_textureram0 = tex0.data();
      v.m_textureram1 = tex1.data();
      v.m_lumaram = luma.data();
      if (cpu_3d) v.rasterize();
    });
  const bool with_ref = hud && !hud->empty() && !cpu_3d;
  if (layers & 4)
    front_planes.start([this, &tiles, &tile_ref, &cells, with_ref] {
      std::fill(front.begin(), front.end(), 0);
      Sys24Tiles t = tiles;
      if (with_ref)
      {
        hud->tile_refs(t.tile_ram, t.char_ram, t.tile_mask, tile_ref);
        front_ref.assign(front.size(), 0);
        t.ref = front_ref.data(); t.tile_ref = tile_ref.data();
      }
      if (hud_dump) { cells.assign(front.size(), 0); t.cells = cells.data(); }
      /* only planes 1 and 0 come in front: planes 3 and 2 are drawn whole behind (above), so a
       * plane 2 picture with priority (the stage select's city) stays under plane 0's text */
      for (int layer = 1; layer >= 0; layer--) t.draw(front.data(), (layer << 1) | 1, false);
    });
  if (!with_ref) front_ref.clear();
  Sys24Tiles::Sky sky_now;
  if (cpu_3d)
  {
    std::fill(frame.begin(), frame.end(), pens[0]);
    if (layers & 1)
    {
      Sys24Tiles turned = tiles;                   /* SKY TURN: the sky turned with the world */
      if (sky_ready(sky_now, 0)) turned.sky = &sky_now;
      for (int layer = 3; layer >= 2; layer--) turned.draw(frame.data(), layer << 1, true);
      for (int layer = 1; layer >= 0; layer--) tiles.draw(frame.data(), layer << 1, false);
    }
  }
  else
  {
    std::fill(back.begin(), back.end(), pens[0]);
    int side = std::clamp(back_side, 0, wide_hud::MARGIN);
    back_squeeze = 0.f;
    back_wide = back_stretch && (layers & 1) && sky_ready(sky_now, wide_hud::MARGIN);
    uint32_t *to = back.data() + wide_hud::MARGIN;
    if (back_wide)
    {
      /* SKY TURN: the sky over the whole buffer, from its panorama (nothing to stretch); what the
       * other back planes hold is stretched over the sides here, so the smooth sky only smooths */
      if (back_smooth) back_squeeze = 1.f;
      Sys24Tiles turned = tiles;
      turned.sky = &sky_now;
      turned.sky_side = sky_reach(side);
      for (int layer = 3; layer >= 2; layer--) turned.draw(to, layer << 1, true, wide_hud::WIDTH, wide_hud::MARGIN, true);
      for (int layer = 1; layer >= 0; layer--) tiles.draw(to, layer << 1, false, wide_hud::WIDTH, side, back_stretch);
    }
    else
    {
      if (back_stretch && back_smooth) { back_squeeze = float(Model2Video::WIDTH) / float(Model2Video::WIDTH + 2 * side); side = 0; }
      if (layers & 1)
      {
        for (int layer = 3; layer >= 2; layer--) tiles.draw(to, layer << 1, true, wide_hud::WIDTH, side, back_stretch);
        for (int layer = 1; layer >= 0; layer--) tiles.draw(to, layer << 1, false, wide_hud::WIDTH, side, back_stretch);
      }
    }
  }
  /* The shot flash, told from the front planes (all one colour). With `no_flash` the back planes
   * of the frame before it are kept too: the game may fill one of its planes with the flash and
   * so lose what that plane held behind the 3D (the stage select's title and FILE pictures, a
   * blink at each shot that missed them) */
  if (layers & 4)
  {
    front_planes.wait();
    flash = (front[0] >> 24) != 0 && std::all_of(front.begin(), front.end(), [c = front[0]](uint32_t p) { return p == c; });
    std::vector<uint32_t> &planes = cpu_3d ? frame : back;   /* (the CPU's frame holds only the back planes yet) */
    if (!no_flash) last_back.clear();
    else if (!flash) { last_back = planes; last_back_wide = back_wide; last_back_squeeze = back_squeeze; }
    else if (last_back.size() == planes.size()) { planes = last_back; back_wide = last_back_wide; back_squeeze = last_back_squeeze; }
  }
  if (layers & 2)
  {
    polygons.wait();
    if (hud_dump)
    {
      std::vector<hud_pack::TextureUse> uses;
      v.hud_textures(uses);
      for (const hud_pack::TextureUse &u : uses) hud_dump->texture(u, tex0.data(), tex1.data());
    }
    if (cpu_3d) v.render_polygons(frame.data());
  }
  if (layers & 4)
  {
    if (hud_dump && !flash) hud_dump->tiles(tiles.tile_ram, tiles.char_ram, tiles.tile_mask, pens, cells.data());
    if (!flash) { last_front = front; last_front_ref = front_ref; }
    else if (no_flash && last_front.size() == front.size()) { front = last_front; front_ref = last_front_ref; flash = false; }
    else std::fill(front_ref.begin(), front_ref.end(), 0u);
    if (cpu_3d) for (size_t i = 0; i < frame.size(); i++) if (front[i]) frame[i] = front[i];
  }
}

/* SKY TURN. What the game does (i960 0x7eac, 0x800c, 0x80a8, 0x8110): each stage's sky is a
 * panorama of 128 x `rows` tiles in the data ROM, at the address and with the rows of table
 * 0x8228[stage]. The game shows it on the back maps' window map (map 3) in mode 1, 2 tiles at a
 * time: map pair g1 (0-31) holds panorama pair g2 (0-63, kept at 0x503100[g1]), the pairs from
 * heading >> 8 on, and scrolls it by heading / 16 pixels, heading being the top 16 bits of the
 * camera's yaw (0x506092; a turn is 65536). So 4096 pixels a turn (the 1024 of the panorama four
 * times) where the scenery turns 2 pi times the focus. Its v scroll (0x5006 = 0x2000 + the
 * horizon's row, 0x503008, the TGP's projection of a far point) and the heading it scrolls by
 * are both taken two lists late (0x503010, 0x503012), but this port draws each list in its own
 * frame: the sky turned and tilted two frames after the scenery. Here both are the frame's own
 * (0x506092, 0x503008). 0x503004 says the sky runs */
namespace {
constexpr uint32_t WORK = 0x500000;
constexpr uint32_t SKY_ON = 0x503004, SKY_LOADED = 0x503100, STAGE = 0x502010, FOCUS = 0x506044;
constexpr uint32_t HEADING = 0x506092, PITCH = 0x506090, SKY_V = 0x503008, EYE = 0x506054;
constexpr int LEVEL = 544;                       /* the v of a camera that looks straight ahead: the horizon at row 192 */
constexpr uint32_t SKY_TABLE = 0x8228, DATA = 0x02000000;
constexpr int PANO = 1024, CENTRE = Model2Video::WIDTH / 2;
}

void VideoHost::follow_sky()
{
  const std::vector<uint8_t> &w = bus_ram(Ram::Work);
  auto word = [&](uint32_t a, int n) { uint32_t v = 0; std::memcpy(&v, &w[a - WORK], size_t(n)); return v; };
  const uint8_t *pano = nullptr;
  int rows = 0;
  const uint32_t stage = word(STAGE, 4);
  if (w[SKY_ON - WORK] && stage < 4)
  {
    const uint32_t at = bus_peek32(SKY_TABLE + stage * 8), n = bus_peek32(SKY_TABLE + stage * 8 + 4);
    const std::vector<uint8_t> &d = bus_data();
    if (at >= DATA && n > 0 && n <= 64 && size_t(at - DATA) + size_t(n) * 4 * 32 * 2 <= d.size()) pano = d.data() + (at - DATA), rows = int(n);
  }
  if (!pano) { sky.on = false; return; }
  const uint16_t heading = uint16_t(word(HEADING, 2));
  const uint16_t v_now = uint16_t(word(SKY_V, 2));
  float focus;
  const uint32_t f = word(FOCUS, 4);
  std::memcpy(&focus, &f, 4);
  if (!(focus > 50.f && focus < 100000.f)) focus = sky.focus;
  /* the panorama's x at the picture's middle: the game's own, as the heading is the frame's own */
  sky.x = heading / 16.0 + CENTRE;
  sky.dx = 0.0; sky.dv = 0.0;
  /* the horizon's v in fractions of a row: the game's is whole rows, so as the camera tilts or
   * zooms slowly it moves 0, 1, 0, 1 rows a frame while the scenery moves evenly (snap_19758,
   * 0.6 of a row a frame). Carried on at its recent speed, but never more than half a row from
   * the game's */
  double v = double(int16_t(v_now));
  /* The game's v is LEVEL less the row of a far point ahead under the picture's middle, the
   * focus times the tangent of the camera's pitch (0x8110, with the TGP's matrix of the
   * moment). While it holds a zoom on an enemy, and all the zoom back out, that comes out as
   * LEVEL alone, a camera that looks straight ahead whatever its pitch: the sky jumps (100 rows
   * up in snap_12942, its horizon and what the map has under it in sight) and stays there until
   * the camera rides on. Then it is worked out here from the pitch, as the game does */
  bool worked = false;
  if (v_now == LEVEL)
  {
    int16_t pitch;
    std::memcpy(&pitch, &w[PITCH - WORK], 2);
    const double own = LEVEL - double(focus) * std::tan(pitch * (6.283185307179586 / 65536.0));
    if (std::abs(own - LEVEL) > 1.0 && std::abs(own - LEVEL) < 2048.0) v = own, worked = true;
  }
  /* another shot (the camera somewhere else: more than 20 units away or turned more than 30
   * degrees, as Model2Video's m_cam_cut): the sky did not move from the last frame's to this
   * one's, and no picture between them shows it on its way */
  float eye[3];
  std::memcpy(eye, &w[EYE - WORK], sizeof eye);
  const float jump[3] = {eye[0] - sky.eye[0], eye[1] - sky.eye[1], eye[2] - sky.eye[2]};
  const int turned = std::abs(int(int16_t(uint16_t(heading - sky.heading))));
  const bool cut = !(jump[0] * jump[0] + jump[1] * jump[1] + jump[2] * jump[2] <= 20.f * 20.f) || turned > 0x1555;
  std::copy(eye, eye + 3, sky.eye);
  if (sky.on && pano == sky.pano && !cut)
  {
    sky.dx = double(int16_t(uint16_t(heading - sky.heading))) / 16.0 * double(focus) / SKY_SCALE;   /* on the screen */
    const double fine = worked ? v : std::abs(v - sky.v_fine) < 8.0 ? std::clamp(sky.v_fine + sky.v_speed, v - 0.5, v + 0.5) : v;
    sky.dv = fine - sky.v_fine;
    sky.v_speed = std::abs(v - sky.v_fine) < 8.0 ? 0.5 * sky.v_speed + 0.5 * sky.dv : 0.0;
    sky.v_fine = fine;
  }
  else sky.v_fine = v, sky.v_speed = 0.0;
  sky.focus_before = sky.on && pano == sky.pano && !cut ? sky.focus : focus;
  sky.on = true; sky.pano = pano; sky.rows = rows; sky.heading = heading; sky.focus = focus; sky.v_now = worked ? uint16_t(int16_t(std::lround(v))) : v_now;
}

bool VideoHost::sky_ready(Sys24Tiles::Sky &out, int side)
{
  if (!sky_world || !sky.on) return false;
  /* map 3 must hold what the game streamed of this panorama (not a picture of its own) */
  const uint16_t *t = reinterpret_cast<const uint16_t *>(bus_ram(Ram::Tile).data());
  const uint8_t *loaded = &bus_ram(Ram::Work)[SKY_LOADED - WORK];
  for (int g1 = 0; g1 < 32; g1++)
  {
    const int g2 = loaded[g1] & 63;
    const uint8_t *src = sky.pano + 2 * (size_t(g2 >> 4) * sky.rows * 32 + size_t(g2 & 15) * 2);
    for (int r = 0; r < sky.rows; r++)
      if (std::memcmp(&t[0x3000 + r * 64 + g1 * 2], src + size_t(r) * 64, 4) != 0) return false;
  }
  /* the frame's own v scroll, always (the register holds the game's, a frame or two late), and
   * the horizon's row on the screen from it: map 3's row 224 is the panorama's horizon (0x8110:
   * v = 736 - row, the TGP's projection of a far point, so the camera's own) */
  out.pano = sky.pano; out.rows = sky.rows; out.vscr = uint16_t(0x2000 + sky.v_now);
  const double horizon = 736.0 - sky.v_fine;
  const double f = sky_open ? std::min(sky.focus_before, sky.focus) : sky.focus, k = SKY_SCALE / f;
  const size_t n = size_t(Model2Video::WIDTH + 2 * side);
  sky_cols.resize(n); sky_u.resize(n); sky_c.resize(n); sky_e.resize(Model2Video::HEIGHT);
  for (int x = -side; x < Model2Video::WIDTH + side; x++)
  {
    /* a column's ray: its bearing from the middle (atan) and how far it reaches the cylinder (1 / cos) */
    const double a = (x + 0.5 - CENTRE) / f, p = sky.x + SKY_SCALE * std::atan(a);
    const double wrapped = p - PANO * std::floor(p / PANO);
    sky_u[size_t(x + side)] = float(wrapped);
    sky_c[size_t(x + side)] = float(1.0 / std::sqrt(1.0 + a * a));
    sky_cols[size_t(x + side)] = int(wrapped);
  }
  for (int y = 0; y < Model2Video::HEIGHT; y++) sky_e[size_t(y)] = float((horizon - (y + 0.5)) * k);
  /* the picture of map 3, from its tile words and the characters they use (not the colours: the
   * palette is read as the sky is drawn) */
  const uint16_t *chars = reinterpret_cast<const uint16_t *>(bus_ram(Ram::Char).data());
  uint64_t key = 1469598103934665603ull;
  auto mix = [&](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
  mix(uint64_t(uintptr_t(sky.pano)));
  std::vector<bool> &used = sky_used;
  used.assign(0x4000, false);
  auto use = [&](uint16_t val) { used[val & 0x3fff] = true; mix(val); };
  for (int i = 0; i < sky.rows * 128; i++) use(uint16_t(sky.pano[2 * i] | sky.pano[2 * i + 1] << 8));
  for (int i = sky.rows * 64; i < 64 * 64; i++) use(t[0x3000 + i]);
  for (int c = 0; c < 0x4000; c++)
    if (used[size_t(c)])
      for (int i = 0; i < 16; i++) mix(chars[c * 16 + i]);
  if (key != sky_image_key || sky_image.empty())
  {
    Sys24Tiles tiles;
    tiles.tile_ram = t;
    tiles.char_ram = chars;
    Sys24Tiles::Sky pano;
    pano.pano = sky.pano; pano.rows = sky.rows;
    tiles.sky = &pano;
    sky_image.resize(size_t(PANO) * 512);
    for (int y = 0; y < 512; y++)
      for (int x = 0; x < PANO; x++) sky_image[size_t(y) * PANO + size_t(x)] = tiles.index(3, x, y);
    sky_image_key = key;
  }
  /* above the panorama: map 2's colour, as the game shows there (one colour all over) */
  {
    Sys24Tiles fill;
    fill.tile_ram = t; fill.char_ram = chars; fill.pens = pens;
    out.fill = pens[0];
    fill.pixel(2, 0, 0, 0, true, out.fill);
  }
  out.col = sky_cols.data();
  out.image = sky_image.data(); out.u = sky_u.data(); out.c = sky_c.data(); out.e = sky_e.data(); out.horizon = 224.f;
  out.smooth = back_smooth && k < 0.99;           /* zoomed in: filtered, not blown up pixels */
  sky_step[0] = float(sky.dx);
  sky_step[1] = float(sky.dv);
  sky_focus[0] = sky.focus_before; sky_focus[1] = sky.focus; sky_horizon = float(horizon);
  sky_drawn = float(f);
  return true;
}

int VideoHost::sky_reach(int side) const
{
  /* join.frag's sky_moved(): the picture's half width, zoomed back from the focus the sky was
   * drawn for to the shorter of the two frames', and moved back by the sky's step, and the
   * columns around a pixel that the smooth sky blends */
  const float least = std::min(sky_focus[0], sky_focus[1]);
  const float zoom = std::max(1.f, least > 1.f ? sky_drawn / least : 1e9f);
  const float half = (float(Model2Video::WIDTH) * 0.5f + float(side)) * zoom + std::abs(sky_step[0]) * (sky_drawn / sky_focus[1]) + 4.f;
  return int(std::clamp(std::ceil(half - float(Model2Video::WIDTH) * 0.5f), float(side), float(wide_hud::MARGIN)));
}

/* A picture between frames, t of the way: the 3D is drawn with the camera between the last
 * frame's and this one's, the sky too. Its heading and its horizon move back by (1 - t) of the
 * last frame's steps, and its focus is the one between: a board pixel at d from the middle (or
 * from the horizon's row) shows the sky's ray that this frame's planes have at d * zoom, zoom =
 * the focus they were drawn for (sky_drawn) over that one. So while the camera zooms (snap_19758: the focus growing by 1 %
 * each frame) the sky widens with the scenery, where it went in steps of a frame, a whole
 * frame ahead of the 3D in the pictures between */
void VideoHost::sky_between(float t, float shift[2], float &zoom) const
{
  const float focus = sky_focus[0] + t * (sky_focus[1] - sky_focus[0]);
  zoom = focus > 1.f ? sky_drawn / focus : 1.f;
  shift[0] = (1.f - t) * sky_step[0] * (sky_drawn / sky_focus[1]);
  /* row y shows this frame's row horizon - (horizon_t - y) * zoom, horizon_t = horizon + (1 - t) * dv */
  const float horizon_t = sky_horizon + (1.f - t) * sky_step[1];
  shift[1] = horizon_t * zoom - sky_horizon;
}

void VideoHost::shot(Model2Board &b)
{
  compose();
  char name[64];
  snprintf(name, sizeof name, "frame_%06llu.ppm", (unsigned long long)b.frames);
  if (files::write_ppm(outdir + "/" + name, Model2Video::WIDTH, Model2Video::HEIGHT,
                       [&](int x, int y) { return frame[size_t(y) * Model2Video::WIDTH + x]; }))
    written++;
}

void VideoHost::report() const
{
  printf("video: geometrizer ran %llu times, at most %llu polygons in a frame, %llu errors, %llu frames written\n",
         (unsigned long long)parsed, (unsigned long long)max_polys, (unsigned long long)video->errors,
         (unsigned long long)written);
  video->scene_report();   /* (VC2_SCENE=check) */
  if (video->m_world_lists)                                          /* WORLD MAP (tests) */
    printf("world: %llu lists, %llu scene objects known as pieces of the world, %llu not\n", (unsigned long long)video->m_world_lists,
           (unsigned long long)video->m_world_tagged, (unsigned long long)video->m_world_untagged);
  if (video->m_world_side)
    printf("world sides: %llu pieces added by the renderer (%llu of them whole, in the game's own gap), %llu more for their shadow only, %llu judged out\n",
           (unsigned long long)video->m_world_side, (unsigned long long)video->m_world_side_whole, (unsigned long long)video->m_world_side_cast, (unsigned long long)video->m_world_side_out);
  if (video->m_props_to_come_drawn) printf("world props: %llu drawn before the game made them\n", (unsigned long long)video->m_props_to_come_drawn);   /* PROPS TO COME */
  if (video->m_world_welded) printf("world weld: %llu objects drawn with their corners joined to the next piece's\n", (unsigned long long)video->m_world_welded);   /* SEAMS */
  if (video->m_extra_kept || video->m_extra_left)                    /* a wide picture's scenery (tests) */
    printf("wide scenery: %llu objects beside the 4:3 screen, %llu at its sides only, %llu left out, %llu left behind and whole\n",
           (unsigned long long)video->m_extra_kept, (unsigned long long)video->m_extra_sides, (unsigned long long)video->m_extra_left,
           (unsigned long long)video->m_extra_filled);
}
