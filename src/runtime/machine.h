/* What the game and vcop2_headless share: the recompiled program on the machine of memory.h from
 * its reset, the video and sound boards around it, the battery-backed memory and the scripted
 * inputs of the tests. Each program has its own main (main_game.cpp, main_headless.cpp); the
 * game hands the machine a Host, the window, which takes over at every frame.
 *
 * Options both take:
 *   [--image data/program.bin] [--steps N] [--dump FILE]
 *   [--shots DIR FIRST EVERY] [--press FRAME COUNT NAME]... [--aim FRAME X Y]... [--aim2 FRAME X Y]...
 *   [--aim-side SIDES] [--hold ADDR BYTE]... [--layers MASK]
 *   [--debug-jump STAGE AREA WAVE [--invincible] [--wave-time N]]   (DEBUG: a coin, start, that
 *                      stage (FILE 1-3) and on to that wave, numbered from 1; with --wave-time
 *                      the waves on the way played, their enemies shot from N frames on; debug_jump.h)
 *   [--steady-turns]  (STEADY TURNS, which the window has on: steady_turns.cpp)
 *   [--sky-turn world|game]  (SKY TURN, always on in the window: video_host.h)
 *   [--wav FILE]      (the sound board runs only with --wav or in the window)
 *   [--sound-split MUSIC EFFECTS]
 *   [--nvram FILE]    (battery RAM and EEPROM: loaded at the start, saved when they change;
 *                      the window uses vcop2.nv beside the data directory by default)
 *   [--replay FILE]   (an F9 snapshot, snapshot.h, played back in place of the program: once
 *                      through without a window, in a loop in one)
 *   [--poly-dump DIR] (with --replay: each frame's polygon list as text, DIR/polys_FRAME.txt)
 *   [--dump-hud [DIR]] (every tile of the front planes and texture of the HUD's polygons seen
 *                      in the run, as new sheets DIR/hud_NN.png and hud_NN.txt at the end;
 *                      out/hud by default. hud_pack.h)
 *   [--world-path FILE] (each frame of a stage: stage, route, stretch, the camera's eye, the
 *                      frame; tools/world_report.py --path draws it on the plan)
 *   [--world-map [REACH]] (WORLD MAP: the wide sides' scenery from the whole stage's world,
 *                      within REACH stretches, 6 by default; wide_scenery.cpp)
 *   [--wide-scan FILE] (with --aim-side: the picture made as wide, and its sides measured each
 *                      frame of a stage: holes and pops, wide_scan.h; tools/wide_scan.py)
 *
 * --dump writes the machine state as tests/i960_ref/harness.cpp does, to compare the two. */
#pragma once
#include <condition_variable>
#include "wide_scan.h"
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "../video/video_host.h"
#include "../audio/sound_host.h"
#include "debug_jump.h"

struct Machine;

/* the window around the machine, in the game */
struct Host
{
  virtual ~Host() = default;
  /* at every vblank, after the geometrizer: sound, inputs, the picture, the wait */
  virtual void frame(Machine &m, VideoHost &v, Model2Board &b) = 0;
  /* the program stopped: true to run it again from its reset (QUIT TO MAIN MENU) */
  virtual bool restart() { return false; }
  /* the machine was reset for it */
  virtual void restarted() {}
  /* the run is over, before the state is written */
  virtual void stop() {}
  /* --replay: the frame of the film to show after frame i of n (-1: the end) */
  virtual long replay_next(Machine &, long i, long n) { return i + 1 < n ? i + 1 : -1; }
};

/* What the board keeps without power: the 16 KB of battery RAM (settings, bookkeeping,
 * high scores) and the 93C46 EEPROM. One small file: "VC2NV1", EEPROM words, RAM. */
struct Nvram
{
  std::string path;

  std::vector<uint8_t> image() const;
  void load();
  /* writes the file if something changed since the last time, and waits until it is written */
  void save();
  /* the same without waiting: the memory is copied now and written by a thread of its own, so
   * a slow disk (or the antivirus looking at the new file) never holds the game (issue #54) */
  void save_later();
  /* the last save written, and the thread gone */
  void stop();
  ~Nvram() { stop(); }

private:
  std::vector<uint8_t> queued;   /* the last image handed to the writer (or read at the start) */
  bool pending = false, busy = false, failed = false, quitting = false;
  std::mutex lock;
  std::condition_variable wake, done;
  std::thread writer;
  void write_loop();
};

struct Machine
{
  /* the run stops once the program has run this many instructions (rt_event) */
  static inline uint64_t limit = 1000000;

  const char *image = "data/program.bin";
  const char *dump = nullptr;
  const char *wav = nullptr;
  const char *replay = nullptr;            /* --replay FILE */
  const char *poly_dump = nullptr;         /* --poly-dump DIR */
  const char *hud_dir = nullptr;           /* --dump-hud DIR */
  FILE *world_path = nullptr;              /* --world-path FILE: the camera's ride (tools/world_report.py) */
  std::unique_ptr<WideScan> wide_scan;     /* --wide-scan FILE (wide_scan.h), with --aim-side */
  hud_pack::Dumper hud_dumper;
  uint64_t replay_marked = 0;              /* the replayed film's F9 frame */
  bool batch = false;                      /* --steps, --dump or --shots: a run without a window */
  bool steps_given = false;
  VideoHost video;
  SoundHost sound;
  Nvram nvram;
  Host *host = nullptr;                    /* the window, if any; set before start() */
  bool has_video = false;

  /* scripted inputs for tests (in a window too): a button held for some frames, or the gun of
   * player 1 (--aim) or 2 (--aim2) moved (0..1 from the top left, outside = off screen) from a frame on */
  struct Press { uint64_t frame, count; int port; uint8_t bit; };
  struct Aim { uint64_t frame; float x, y; int player; };
  struct Hold { uint32_t addr; uint8_t value; };
  std::vector<Press> presses;
  std::vector<Aim> aims;
  std::vector<Hold> holds;                 /* --hold ADDR BYTE: a byte of RAM kept (tests: 0x502090 4, vc2::P1_LIVES) */
  float aim_side = 0.f;
  debug_jump::Point jump_to;               /* --debug-jump, --invincible */
  bool jump = false, invincible = false;
  int sky_turn = -1;                       /* --sky-turn world|game: SKY TURN (VideoHost::sky_world) on or off; -1 not given */

  /* an option of the list above at argv[i] (i is moved past its values): 1 taken, 0 not one of
   * them, -1 wrong (said why) */
  int option(int argc, char **argv, int &i);
  /* the program and the data the run needs (sound, video), from the directory of `image`; on
   * failure what is missing */
  bool start(std::string &error);
  /* the scripted inputs, if any, in place of the player's */
  void script(Model2Board &b);
  /* QUIT TO MAIN MENU: the machine reset, in place of starting the program anew. RAM, board and
   * sound boards from their power-on state; the battery RAM and the EEPROM keep what they hold */
  void reset();
  /* runs the program until `limit` or the window closes, then reports and writes what was asked */
  void run();
  /* --replay: the film's frames through the video (and the window), the program stopped */
  void play_back();
};
