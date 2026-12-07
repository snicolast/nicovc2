/* Machine (machine.h), and what the recompiled program asks of its host (i960_rt.h): memory,
 * events and the IAC messages */
#include "machine.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "tgp_native.h"
#include "i960_rt.h"
#include "memory.h"
#include "dump_state.h"
#include "debug_jump.h"
#include "game_outputs.h"
#include "game_state.h"
#include "stats.h"
#include "../common/files.h"
#include "../common/screen.h"
#include <cmath>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>                   /* MoveFileExA (Nvram::save) */
#endif

/* ---- the program's host ---- */

uint32_t mem_read(uint32_t a, int bytes) { return bus_read(a, bytes); }
void mem_write(uint32_t a, uint32_t v, int bytes) { bus_write(a, v, bytes); }

struct Stop {};
#ifdef RT_TRACE
uint64_t rt_trace_from = ~0ull, rt_trace_to = 0;
void rt_trace(Ctx &c, uint32_t a) { printf("%llu %08x\n", (unsigned long long)c.insns, a); }
#endif
struct Reinit { uint32_t sat, prcb, ip; };

void rt_event(Ctx &c, uint32_t to)
{
  if (c.insns >= Machine::limit) throw Stop{};
  c.ip = to;
  Model2Board &b = bus_board();
  static FILE *ev = getenv("EVENT_LOG") ? fopen(getenv("EVENT_LOG"), "w") : nullptr;   /* debugging aid */
  if (ev) fprintf(ev, "%llu %08x\n", (unsigned long long)c.insns, to);
  b.advance(c.insns);
  for (int l = 0; l < 4; l++) { if (b.dropped & (1 << l)) rt_set_input(c, l, 0); rt_set_input(c, l, b.line(l)); }
  b.dropped = 0;
  rt_check_immediate(c);
  c.next_event = std::min<uint64_t>(b.next_event(), Machine::limit);
  c.ip = to;
}

void rt_synmov(Ctx &c, uint32_t dst, uint32_t src, int words)
{
  if (words == 4 && dst == 0xff000010)            /* IAC message (MAME send_iac) */
  {
    uint32_t m[4] = {rd32(src), rd32(src + 4), rd32(src + 8), rd32(src + 12)};
    if ((m[0] >> 24) == 0x93) throw Reinit{m[1], m[2], m[3]};
    return;
  }
  if (words == 1 && dst == 0xff000004) { c.icr = rd32(src); return; }   /* interrupt control register */
  for (int i = 0; i < words; i++) wr32(dst + 4 * i, rd32(src + 4 * i));
}

/* ---- battery-backed memory ---- */

/* `to` replaced by `from` in one step: a crash in between leaves the old file or the new one,
 * never neither (a plain rename does not replace a file on Windows) */
static bool replace_file(const std::string &from, const std::string &to)
{
#ifdef _WIN32
  return MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  return rename(from.c_str(), to.c_str()) == 0;
#endif
}

std::vector<uint8_t> Nvram::image() const
{
  std::vector<uint8_t> d = {'V', 'C', '2', 'N', 'V', '1', 0, 0};
  for (uint16_t w : bus_board().eeprom.mem) { d.push_back(uint8_t(w)); d.push_back(uint8_t(w >> 8)); }
  const std::vector<uint8_t> &ram = bus_ram(Ram::Backup1);
  d.insert(d.end(), ram.begin(), ram.end());
  return d;
}

void Nvram::load()
{
  if (path.empty()) return;
  std::vector<uint8_t> now = image(), d(now.size());
  FILE *f = fopen(path.c_str(), "rb");
  const bool ok = f && fread(d.data(), 1, d.size(), f) == d.size() && !memcmp(d.data(), now.data(), 8);
  if (f) fclose(f);
  if (!ok) return;                               /* no file yet (or not ours): the board starts blank */
  for (int i = 0; i < 64; i++) bus_board().eeprom.mem[i] = uint16_t(d[8 + i * 2] | d[9 + i * 2] << 8);
  std::copy(d.begin() + 8 + 128, d.end(), bus_ram(Ram::Backup1).begin());
  queued = d;
}

void Nvram::save_later()
{
  if (path.empty()) return;
  std::vector<uint8_t> d = image();
  std::lock_guard<std::mutex> g(lock);
  if (d == queued && !failed) return;
  queued = std::move(d);
  pending = true;
  failed = false;
  if (!writer.joinable()) writer = std::thread(&Nvram::write_loop, this);
  wake.notify_one();
}

void Nvram::save()
{
  save_later();
  std::unique_lock<std::mutex> g(lock);
  done.wait(g, [&] { return !pending && !busy; });
}

void Nvram::stop()
{
  {
    std::lock_guard<std::mutex> g(lock);
    if (!writer.joinable()) return;
    quitting = true;
    wake.notify_one();
  }
  writer.join();                                 /* the writer finishes what was pending first */
  quitting = false;
}

void Nvram::write_loop()
{
  std::unique_lock<std::mutex> g(lock);
  for (;;)
  {
    wake.wait(g, [&] { return pending || quitting; });
    if (!pending) return;
    const std::vector<uint8_t> d = queued;
    pending = false;
    busy = true;
    g.unlock();
    const std::string tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    bool ok = f != nullptr;
    if (f)
    {
      ok = fwrite(d.data(), 1, d.size(), f) == d.size();
      ok = fclose(f) == 0 && ok && replace_file(tmp, path);
      if (!ok) remove(tmp.c_str());
    }
    g.lock();
    busy = false;
    if (!ok && !pending) failed = true;          /* tried again at the next save */
    done.notify_all();
  }
}

/* ---- the machine ---- */

static Machine *g_machine;               /* for VideoHost::on_frame */

static bool button(const char *name, int &port, uint8_t &bit)
{
  static const struct { const char *name; int port; uint8_t bit; } names[] = {
    {"coin1", 0, Model2Board::COIN1}, {"coin2", 0, Model2Board::COIN2}, {"test", 0, Model2Board::TEST},
    {"service", 0, Model2Board::SERVICE}, {"start1", 0, Model2Board::START1}, {"start2", 0, Model2Board::START2},
    {"trigger1", 1, Model2Board::TRIGGER1}, {"trigger2", 1, Model2Board::TRIGGER2}};
  for (auto &n : names) if (!strcmp(name, n.name)) { port = n.port; bit = n.bit; return true; }
  return false;
}

int Machine::option(int argc, char **argv, int &i)
{
  if (!strcmp(argv[i], "--image") && i + 1 < argc) image = argv[++i];
  else if (!strcmp(argv[i], "--steps") && i + 1 < argc) batch = steps_given = true, limit = strtoull(argv[++i], nullptr, 0);
  else if (!strcmp(argv[i], "--dump") && i + 1 < argc) batch = true, dump = argv[++i];
  else if (!strcmp(argv[i], "--shots") && i + 3 < argc)      /* --shots DIR FIRST EVERY: PPM frames */
  { batch = true; video.outdir = argv[++i]; video.first = strtoull(argv[++i], nullptr, 0); video.every = strtoull(argv[++i], nullptr, 0); }
  else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav = argv[++i];
  else if (!strcmp(argv[i], "--sound-split") && i + 2 < argc)  /* music and effects apart, each with its gain (sound_host.h) */
  { sound.split = true; sound.music_gain = strtof(argv[++i], nullptr); sound.fx_gain = strtof(argv[++i], nullptr); }
  else if (!strcmp(argv[i], "--layers") && i + 1 < argc) video.layers = atoi(argv[++i]);   /* 1 back planes, 2 3D, 4 front planes */
  else if (!strcmp(argv[i], "--nvram") && i + 1 < argc) nvram.path = argv[++i];
  else if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay = argv[++i];
  else if (!strcmp(argv[i], "--poly-dump") && i + 1 < argc) poly_dump = argv[++i];
  else if (!strcmp(argv[i], "--world-path") && i + 1 < argc) world_path = fopen(argv[++i], "w");
  else if (!strcmp(argv[i], "--world-map"))   /* WORLD MAP (wide_scenery.cpp) [its reach in stretches] */
  {
    rt_world_map = true;
    if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') rt_world_reach = atoi(argv[++i]);
  }
  else if (!strcmp(argv[i], "--wide-scan") && i + 1 < argc)
  {
    FILE *f = fopen(argv[++i], "w");
    if (!f) { printf("cannot write %s\n", argv[i]); return -1; }
    wide_scan = std::make_unique<WideScan>(f);
    rt_world_known = true;
  }
  else if (!strcmp(argv[i], "--dump-hud")) hud_dir = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "out/hud";
  else if (!strcmp(argv[i], "--press") && i + 3 < argc)
  {
    Press p{strtoull(argv[i + 1], nullptr, 0), strtoull(argv[i + 2], nullptr, 0), 0, 0};
    if (!button(argv[i + 3], p.port, p.bit)) { printf("unknown button %s\n", argv[i + 3]); return -1; }
    presses.push_back(p); i += 3;
  }
  else if (!strcmp(argv[i], "--outputs-log") && i + 1 < argc)   /* GUN OUTPUTS' changes, "frame name = value" */
  {
    gun_outputs::live().log = fopen(argv[++i], "w");
    if (!gun_outputs::live().log) { printf("cannot write %s\n", argv[i]); return -1; }
  }
  else if (!strcmp(argv[i], "--outputs-port") && i + 1 < argc)  /* GUN OUTPUTS' server on that port (the window: settings) */
  {
    std::string why;
    if (!gun_outputs::live().server.open(atoi(argv[++i]), why)) { printf("GUN OUTPUTS: %s\n", why.c_str()); return -1; }
  }
  else if (!strcmp(argv[i], "--hold") && i + 2 < argc)
  { holds.push_back({uint32_t(strtoul(argv[i + 1], nullptr, 0)), uint8_t(strtoul(argv[i + 2], nullptr, 0))}); i += 2; }
  else if (!strcmp(argv[i], "--aim") && i + 3 < argc)
  { aims.push_back({strtoull(argv[i + 1], nullptr, 0), strtof(argv[i + 2], nullptr), strtof(argv[i + 3], nullptr), 0}); i += 3; }
  else if (!strcmp(argv[i], "--debug-jump") && i + 3 < argc)   /* STAGE AREA WAVE, from 1 (debug_jump.h) */
  {
    debug_jump::Point p{atoi(argv[i + 1]) - 1, atoi(argv[i + 2]) - 1, atoi(argv[i + 3]) - 1};
    if (p.stage < 0 || p.stage >= debug_jump::STAGES || p.area < 0 || p.area >= debug_jump::AREAS || p.wave < 0)
    { printf("--debug-jump STAGE AREA WAVE: stage and area 1 to 3, wave from 1\n"); return -1; }
    jump_to = p; jump = true; i += 3;
  }
  else if (!strcmp(argv[i], "--sky-turn") && i + 1 < argc)   /* world|game: SKY TURN (video_host.h), always on in the window */
    video.sky_world = (sky_turn = strcmp(argv[++i], "game") != 0) != 0;
  else if (!strcmp(argv[i], "--language") && i + 1 < argc)   /* english|japanese: LANGUAGE, as in the window (game_state.h) */
    vc2::text_language = !strcmp(argv[++i], "japanese") ? 1 : 0, vc2::text_language_forced = true;
  else if (!strcmp(argv[i], "--steady-turns")) rt_steady_turns = true;   /* STEADY TURNS (steady_turns.cpp), as in the window */
  else if (!strcmp(argv[i], "--wave-time") && i + 1 < argc) debug_jump::wave_time = atoi(argv[++i]);   /* with --debug-jump: each wave lasts that many frames (debug_jump.h) */
  else if (!strcmp(argv[i], "--invincible")) invincible = true;   /* with --debug-jump: the lives kept all the game */
  else if (!strcmp(argv[i], "--aim-side") && i + 1 < argc)  /* a wide picture's sides, in screen widths (Model2Board::aim_side) */
    aim_side = strtof(argv[++i], nullptr);
  else if (!strcmp(argv[i], "--aim2") && i + 3 < argc)   /* the same for the gun of player 2 */
  { aims.push_back({strtoull(argv[i + 1], nullptr, 0), strtof(argv[i + 2], nullptr), strtof(argv[i + 3], nullptr), 1}); i += 3; }
#ifdef RT_TRACE
  else if (!strcmp(argv[i], "--trace") && i + 2 < argc)
  { rt_trace_from = strtoull(argv[++i], nullptr, 0); rt_trace_to = strtoull(argv[++i], nullptr, 0); }
#endif
  else return 0;
  return 1;
}

void Machine::script(Model2Board &b)
{
  for (const Hold &h : holds) mem_write(h.addr, h.value, 1);
  if (!presses.empty() || !aims.empty())
  {
    b.in0 = b.in1 = 0xff;
    for (const Press &p : presses)
      if (b.frames >= p.frame && b.frames < p.frame + p.count) (p.port ? b.in1 : b.in0) &= ~p.bit;
    for (const Aim &a : aims) if (b.frames >= a.frame) b.aim(a.player, a.x, a.y);
  }
  debug_jump::frame(b);                            /* DEBUG: on its way to a later wave, if asked */
  vc2::apply_language();                           /* LANGUAGE: the texts' country */
}

/* GUN OUTPUTS (game_outputs.h): what the players' guns feel, from the game's RAM */
static void gun_outputs_frame(const Model2Board &b)
{
  gun_outputs::Live &o = gun_outputs::live();
  if (!o.server.is_open() && !o.log) return;
  gun_outputs::Game g;
  for (int p = 0; p < 2; p++)
  {
    g.status[p] = vc2::status(p);
    g.lives[p] = vc2::lives(p);
    g.ammo[p] = vc2::ammo(p);
    g.lamp[p] = (b.io_port[5] >> (2 + p)) & 1;   /* the start lamps: bits 2 and 3 of the I/O chip's port 5 */
  }
  g.credits = vc2::credits();
  o.frame(g, b.frames);
}

/* RECORDS: what the results screens count, player 1's, for stats.h (only once stats_init ran) */
static void stats_frame()
{
  if (!stats_on()) return;
  using namespace vc2;
  static_assert(STAT_STATE_CLEAR == int(STAGE_CLEAR));
  StatsInput in;
  in.state = int(state());
  in.stage = int(mem_read(STAGE, 4));
  for (int p = 0; p < 2; p++) in.status[p] = status(p);
  in.lives = lives(0);
  in.game_kills = count(GANGSTERS, OF_GAME, 0);
  in.game_shots = count(SHOTS, OF_GAME, 0);
  in.game_hits = count(HITS, OF_GAME, 0);
  in.game_civilians = count(CIVILIANS, OF_GAME, 0);
  in.justice = int(mem_read(JUSTICE[0], 4));
  in.three_point = int(mem_read(THREE_POINT[0], 4));
  in.score = int(mem_read(SCORE[0], 4));
  in.stage_shots = count(SHOTS, OF_STAGE, 0);
  in.stage_hits = count(HITS, OF_STAGE, 0);
  in.stage_civilians = count(CIVILIANS, OF_STAGE, 0);
  in.route = int(mem_read(ROUTE, 4));
  in.debug = debug_jump::on();
  stats_tick(in);
}

static void on_frame(VideoHost &v, Model2Board &b)
{
  Machine &m = *g_machine;
  /* tests: VC2_SNAP_AT=FRAME presses F9 by itself at that frame */
  static const uint64_t snap_at = getenv("VC2_SNAP_AT") ? strtoull(getenv("VC2_SNAP_AT"), nullptr, 0) : 0;
  if (snap_at && b.frames == snap_at && !m.replay) v.snap(b);
  if (m.hud_dir && !m.host) v.compose(false);     /* --dump-hud without a window: the planes of every frame */
  if (!m.replay) gun_outputs_frame(b);            /* GUN OUTPUTS: the recoil and the rest for the guns' programs */
  if (!m.replay) stats_frame();                   /* RECORDS: the achievements */
  if (m.world_path && vc2::in_stage())             /* --world-path: stage, route, stretch, the camera's eye, the frame */
    fprintf(m.world_path, "%u %u %u %.3f %.3f %.3f %llu %08x\n", mem_read(0x502010, 4), mem_read(0x5060ec, 4), mem_read(0x50a06c, 4),
            as_f(mem_read(0x506054, 4)), as_f(mem_read(0x506058, 4)), as_f(mem_read(0x50605c, 4)), (unsigned long long)b.frames,
            mem_read(0x506090, 4));   /* (+ the camera's turn: yaw in the high half, pitch in the low, a whole turn = 0x10000) */
  if (m.wide_scan && !m.replay)                     /* --wide-scan: the sides of a wide picture (wide_scan.h) */
  {
    v.video->m_palram = reinterpret_cast<const uint16_t *>(bus_ram(Ram::Palette).data());   /* (export_polygons reads it; compose sets it in the window) */
    v.video->m_colorxlat = reinterpret_cast<const uint16_t *>(bus_ram(Ram::ColorXlat).data());
    v.video->m_sun.on = true;                       /* (its camera, exact from the scenery: m_cam) */
    if (vc2::in_stage()) m.wide_scan->frame(*v.video, b.frames, mem_read(0x502010, 4), mem_read(0x5060ec, 4), mem_read(0x50a06c, 4));
    v.video->m_wide = int(std::lround(m.aim_side * screen::WIDTH));   /* for the lists from now on, as the window does */
  }
  if (m.host) { m.host->frame(m, v, b); return; }
  if (m.replay)
  {
    if (!m.poly_dump) return;
    char name[64];
    snprintf(name, sizeof name, "/polys_%06llu.txt", (unsigned long long)b.frames);
    if (FILE *f = fopen((std::string(m.poly_dump) + name).c_str(), "w")) { v.video->dump_polygons(f); fclose(f); }
    return;
  }
  m.sound.catch_up(b);
  m.sound.drain();
  b.aim_side = m.aim_side;
  rt_gun_wide = m.aim_side > 0;
  rt_wide_side = m.aim_side;
  m.script(b);
}

bool Machine::start(std::string &error)
{
  g_machine = this;
  if (!bus_load(image))
  {
    error = std::string("cannot read ") + image + "\n(the data extracted from the ROM set with tools/romtool.py goes in the data directory)";
    return false;
  }
  if (!getenv("TGP_INTERPRETER")) { bus_board().wiring.tgp_native = &tgp_native; bus_board().connect(); }   /* the harness keeps the interpreter */
  const std::string datadir = files::dir_of(image);
  nvram.load();
  /* tests: VC2_STATS_TEST=FOLDER/ counts RECORDS without the menu, its save/ in that folder */
  if (const char *dir = getenv("VC2_STATS_TEST"); dir && !replay) stats_init(dir);
  const bool with_sound = wav != nullptr || host;
  if (getenv("M68K_INTERPRETER")) sound.sound.use_native = false;
  if (host) sound.split = true;                  /* MUSIC and EFFECTS in the menu */
  if (with_sound && !sound.start(datadir, bus_board(), wav))
  {
    error = "cannot read sound_program.bin / sound_samples.bin next to " + std::string(image) + (wav ? " or write the WAV file" : "");
    return false;
  }
  if (jump) debug_jump::start(jump_to, true, invincible);
  has_video = with_sound || video.every || !presses.empty() || !aims.empty() || host || replay || hud_dir || debug_jump::busy();
  if (has_video)
  {
    video.on_frame = on_frame;
    if ((host || getenv("VC2_SNAP_AT")) && !replay)   /* F9 */
    {
      video.recorder = std::make_unique<snapshot::Recorder>();
      if (const char *n = getenv("VC2_SNAP_FRAMES")) video.recorder->before = video.recorder->after = strtoul(n, nullptr, 0);   /* tests: a longer film */
    }
    if (!video.start(datadir, bus_board())) { error = std::string("cannot read textures.bin / polygons.bin next to ") + image; return false; }
    if (hud_dir) { hud_dumper.load(hud_dir, bus_data()); video.hud_dump = &hud_dumper; video.video->m_hud_texture = 0x1800; video.video->m_sight_texture = 0x1c10; }   /* the revolver's: the HUD's window; the lock-on sight's ring */
  }
  return true;
}

void Machine::reset()
{
  nvram.save();
  debug_jump::cancel();
  Model2Board &b = bus_board();
  const std::vector<uint8_t> backup = bus_ram(Ram::Backup1);
  const Eeprom93c46 eeprom = b.eeprom;
  bus_reset_ram();                                 /* the board too, its wiring to the hosts kept */
  bus_ram(Ram::Backup1) = backup;
  b.eeprom = eeprom;
  video.reset(b);
  sound.reset();
}

void Machine::play_back()
{
  snapshot::Film film;
  std::string error;
  if (!snapshot::read(replay, film, error) || film.frames.empty())
  {
    printf("%s\n", error.empty() ? "the snapshot has no frames" : error.c_str());
    return;
  }
  printf("replay: %zu frames, %llu to %llu, F9 at %llu\n", film.frames.size(), (unsigned long long)film.frames.front().regs.frame,
         (unsigned long long)film.frames.back().regs.frame, (unsigned long long)film.marked);
  replay_marked = film.marked;
  Model2Board &b = bus_board();
  const long n = long(film.frames.size());
  for (long i = 0, last = -1; i >= 0 && i < n; last = i, i = host ? host->replay_next(*this, i, n) : i + 1 < n ? i + 1 : -1)
  {
    /* not the frame after the last one: the two before it first, unseen, for MOTION SMOOTH's
     * previous list */
    if (i != last + 1)
    {
      const auto hook = video.on_frame; const uint64_t every = video.every;
      video.on_frame = nullptr; video.every = 0;
      for (long k = std::max(0L, i - 2); k < i; k++) if (video.load_frame(film, size_t(k), b, error)) video.vblank(b);
      video.on_frame = hook; video.every = every;
    }
    if (!video.load_frame(film, size_t(i), b, error)) { printf("%s\n", error.c_str()); return; }
    video.vblank(b);
  }
}

void Machine::run()
{
  if (replay)
  {
    play_back();
    if (has_video) video.report();
    if (hud_dir) hud_dumper.write(hud_dir);
    if (host) host->stop();
    return;
  }
  Ctx c;
  for (;;)
  {
    c = Ctx();                                    /* MAME device_reset */
    c.sat = rd32(0); c.prcb = rd32(4); c.ip = rd32(12);
    c.r[FP] = rd32(c.prcb + 24); c.r[SP] = c.r[FP] + 64;
    c.next_event = std::min<uint64_t>(bus_board().next_event(), limit);
    bus_board().wiring.clock = &c.insns;
    bus_board().wiring.notify = &c.next_event;
    for (;;)
    {
      try { rt_dispatch(c, c.ip, 0); printf("returned to the top with ip %08x\n", c.ip); break; }
      catch (Stop &) { break; }
      catch (Reinit &r) { c.sat = r.sat; c.prcb = r.prcb; c.ip = r.ip; printf("IAC reinit -> %08x\n", r.ip); }
    }
    if (host && host->restart())                  /* QUIT TO MAIN MENU: the machine from its reset, same window */
    {
      printf("reset after %llu frames\n", (unsigned long long)bus_board().frames);
      reset();
      host->restarted();
      limit = ~0ull;
      continue;
    }
    break;
  }
  printf("run: %llu instructions, %llu frames, ip %08x fp %08x sp %08x intena %x\n",
         (unsigned long long)c.insns, (unsigned long long)bus_board().frames, c.ip, c.r[FP], c.r[SP], bus_board().intena);
  bus_board().report();
  nvram.save();
  nvram.stop();
  stats_save();                                    /* RECORDS' files out (and every file the disk writer still holds) */
  if (has_video) video.report();
  if (hud_dir) hud_dumper.write(hud_dir);
  sound.catch_up(bus_board());
  sound.finish();
  if (host) host->stop();
  gun_outputs::live().close();                    /* "mame_stop" to the guns' programs */
  if (dump) dump_state(dump, c.r, c.ac);
  if (const char *t = getenv("TILES_OUT"))           /* raw tile RAM, for tools that read the screen text */
    if (FILE *f = fopen(t, "wb")) { const auto &v = bus_ram(Ram::Tile); fwrite(v.data(), 1, v.size(), f); fclose(f); }
}
