/* The playable program around the machine (SDL3). The game calls frame() once per vblank: it
 * reads the inputs, shows the picture, queues the sound made during the frame and waits. With
 * sound, the wait follows the sound card's clock; without it, a timer at the board's frame rate.
 *
 * SdlFront coordinates the pieces, each in its own file:
 *   game_window.h   the window, the Vulkan or CPU picture, ASPECT, MODE and RESOLUTION
 *   gun_inputs.h    mouse, gamepads, keys and a second mouse into the board's guns
 *   player_slots.h  the credit and start PLAY asks for, and whose each gamepad is
 *   frame_pacer.h   the game's frames at a steady clock
 *   refresh_pace.h  or by the monitor's refreshes (SYNC TO MONITOR)
 *   gpu_check.h     --gpu-check: the GPU's 3D against the CPU's
 * and keeps the PC menu (ui/frontend.h), the sound's way out and MOTION SMOOTH's pictures.
 *
 *   5 / 6        coin 1 / coin 2          1 / 2    start 1 / start 2
 *   F2 / 9       test / service           Tab      hold to run without the speed limit
 *   F11          full screen              Esc      the pause menu (without the menu: quit)
 *   + / -        volume
 *   F3           3D resolution: that of the window, or 1 to 4 times the board's 496x384
 *   F9           snapshot: the 30 frames up to now and the 30 after, to play back (snapshot.h)
 *   F7           with DEBUG shown: the new way of drawing the 3D on trial (scene_test)
 *
 * Playing a snapshot back (--replay FILE) the frames go round in a loop, with the settings of
 * settings.ini and no menu:
 *   Space        pause                    Left / Right   a frame back / on (paused)
 *   Up / Down    paused, MOTION SMOOTH's picture a quarter of the way more / less from the
 *                previous frame's list (1: the frame's own list)
 *   Esc          quit
 *
 * The PC menu is drawn over the window: the main menu when the game opens, over the cabinet's
 * attract loop (the power-on checks run fast meanwhile), and the pause menu with Esc or the
 * gamepad's Back, the game stopped behind it. PLAY puts a credit in and presses start 1; a
 * gamepad's Start does the same for its player, or opens the pause menu when its player is
 * playing (PlayerSlots::pad_start). The options are kept in settings.ini next to the
 * program. Test runs go without it (start()'s with_menu false).
 */
#pragma once
#include <SDL3/SDL.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "game_window.h"
#include "gun_inputs.h"
#include "crosshairs.h"
#include "player_slots.h"
#include "frame_pacer.h"
#include "refresh_pace.h"
#include "gpu_check.h"
#include "model2_board.h"
#include "../video/wide_hud.h"
#include "../video/hud_pack.h"
#include "../ui/frontend.h"
#include "../ui/menu_music.h"
#include "../ui/achievement_chime.h"

struct VideoHost;

struct SdlFront
{
  static constexpr int W = Model2Video::WIDTH, H = Model2Video::HEIGHT;
  static constexpr uint64_t BOOT_FRAMES = PlayerSlots::BOOT_FRAMES;
  static constexpr double TURBO_SHARE = 0.8;    /* at full speed: the game's share of each refresh (frame) */
  static constexpr int START_HOLD_MAX = 8;      /* SHOT FLASH off: game frames a stage's start may keep the FILE screen (show) */
  static constexpr double FRAME_HZ = Model2Board::FRAME_HZ;

  GameWindow win;
  /* the PC menu and the options (the options are used without the menu too) */
  Frontend fe;
  PlayerSlots slots{&fe.settings};
  GunInputs guns;
  FramePacer pacer;
  RefreshPace refresh_pace;               /* SYNC TO MONITOR */
  double by_refresh = 0;                  /* the refreshes a second the game goes by (0: its own clock) */
  GpuCheck check;                         /* --gpu-check: compare each GPU 3D picture (at scale 1) with the CPU rasterizer */

  /* options from the command line, -1: as the settings say */
  int aspect = -1;                        /* --aspect (FrontendSettings::Look::aspect) */
  int hd_hud = -1;                 /* --hd-hud on|off: HD HUD, whatever the settings say */
  bool sun = false;                /* SUN: the scene lit by a sun fixed in the world (apply_settings) */
  /* SCENE DRAWN on trial (vk_renderer.h): 0 the picture as always; 2 the 3D drawn from the models
   * and each list's objects (SCENE_NEW); 1 the picture as always but without what the new way
   * does not do yet (the scenery's joined corners), to compare the two
   * like for like (SCENE_PLAIN); 3 as 2, and the wide screen's sides added by the renderer itself
   * from the WORLD MAP (SCENE_WORLD; rt_world_host). Tests: VC2_SCENE=draw (2), =plain (1),
   * =world (3). With DEBUG shown (debug_menu), F7 goes round the four; a mark in the picture's top
   * left corner says which: none, one square, two, three */
  enum { SCENE_USUAL, SCENE_PLAIN, SCENE_NEW, SCENE_WORLD };
  bool world_map = false;          /* WORLD MAP asked for by the settings (whatever scene_test) */
  int scene_test = SCENE_USUAL;
  /* the new renderer, SCENE_WORLD, unless settings.ini's OLD RENDERER (no row) asks for the usual one. scene_asked
   * is what the settings asked for last (apply_settings), scene_forced the tests' VC2_SCENE given */
  int scene_asked = -1;
  bool scene_forced = false;
  int sun_light = -1, sun_shadows = -1;
  int hdr = -1, bloom = -1;               /* --hdr on|off, --bloom off|low|medium|high: HDR LIGHTING and BLOOM, whatever the settings say */   /* --sun / --sun-shadows on|off: SUN and SUN SHADOWS, whatever the settings say */
  int alpha_blending = -1;         /* --alpha-blending on|off: ALPHA BLENDING, whatever the settings say */
  int shot_flash = -1;             /* --shot-flash on|off: SHOT FLASH, whatever the settings say */
  int cutouts = -1;                /* --cutouts smooth|sharp: SMOOTH CUTOUTS, whatever the settings say */
  int sky = -1;                    /* --sky smooth|original: the smooth sky on or off, whatever the experience */
  int textures = -1;               /* --textures filtered|original: TEXTURE FILTERING on or off, whatever the experience */
  int sky_turn = -1;               /* --sky-turn world|game: SKY TURN (on in both experiences, no menu row) off for comparisons */
  int scale_3d = -1;                      /* 3D resolution as a multiple of 496x384; 0 = follow the window */
  int aa = -1, msaa = -1;                 /* --aa and --msaa (Look::aa, Look::msaa) */
  bool one_mouse = false;                 /* --one-mouse: SECOND MOUSE off */
  bool debug_menu = false;                /* --debug: DEBUG in the main menu, whatever settings.ini says */
  bool unthrottled = false;               /* draw every frame without waiting (speed measurements) */
  static constexpr int OUTPUTS_PORT = 8000;   /* GUN OUTPUTS: MAME's network outputs' port */
  bool outputs_by_option = false;         /* --outputs-port opened GUN OUTPUTS' server: the settings leave it open */
  std::string outputs_error;              /* why GUN OUTPUTS could not open its port */
  int outputs_clients = -1;               /* the programs connected when the note was made (-2 closed) */
  std::string shot_file;                  /* --window-shot FILE FRAME: one picture of the window */
  uint64_t shot_frame = 0;
  uint64_t shot_every = 0;                /* --window-shots PATTERN FIRST EVERY: one every so many frames (PATTERN has a %llu) */
  std::string shot_pattern;

  /* F9 (snapshot.h): asked, and until which frame the title says it was taken */
  bool snap_key = false;
  uint64_t snap_note_until = 0;
  /* --replay */
  bool replaying = false, replay_paused = false;
  long replay_step = 0;                   /* frames to move, asked while paused */
  float replay_t = 1.f;                   /* MOTION SMOOTH's place while paused */
  uint64_t replay_marked = 0;             /* the frame F9 was pressed on */

  bool quit = false;
  bool restart = false;                   /* quit to start again from the main menu (Machine::run resets the machine, then restarted()) */
  bool menu = false;                      /* the menu is in use (not in test runs, nor without its fonts) */
  std::string settings_path;
  std::vector<uint32_t> overlay;          /* the menu's picture, the window's size */
  bool overlay_shown = false;
  std::vector<uint32_t> hud = std::vector<uint32_t>(size_t(wide_hud::WIDTH) * wide_hud::H);   /* the front planes as shown (wide_hud.h) */
  /* HD HUD (hud_pack.h): textures/hud beside the program, if it is there; the front planes'
   * tiles laid out as `hud` for the GPU (hud_ref_ok: this picture has them) */
  hud_pack::Pack hd_pack;
  std::vector<uint32_t> hud_ref, hud_before;
  bool hud_ref_ok = false;
  bool planes_stale = false;              /* a new frame came while the game was out of sight: its planes not made yet */
  int start_held = 0;                     /* SHOT FLASH off: game frames the stage's start kept the picture before it (holds_start) */
  bool start_polys = true;                /* the last game frame's list had polygons (holds_start) */
  bool holds_start(const VideoHost &v, bool fresh);
  uint64_t last_parsed = ~0ull;           /* the list the last 3D picture came from */
  SDL_Cursor *cursor_cross = nullptr, *cursor_arrow = nullptr;
  float cursor_k = 0.f;                   /* the pointer's sight: the picture's scale and the mouse's player it was made for */
  int cursor_player = -1;
  /* CROSSHAIR STYLE CUSTOM: the players' own pictures (crosshairs.h), the style they were read
   * for, and each at the picture's present size (fit_cursor: for the pointer and the GPU) */
  Crosshairs crosshairs;
  int crosshair_style = -1;
  Crosshairs::Picture crosshair_fit[2];
  int crosshair_fit_h = -1;               /* the picture's height they were scaled for (-1: again) */
  void load_crosshairs();
  /* PC EDITION never shows the attract: the main menu's background instead (and no sound of it),
   * while the game boots, after PLAY until the game has taken the credit (starting), and the
   * main menu again when a game over takes the game back to it */
  bool hide_attract = false;
  int attract_frames = 0;                 /* frames in a row in the attract (state 0-1) with nobody playing */
  int starting = 0;                       /* frames since PLAY, while the game is still in its attract */
  /* for the console: when the program (or the reset) began, when PLAY was chosen, the power-on checks over */
  uint64_t started_at = 0, play_at = 0;
  bool checks_done = false;
  double stick_next = 0; int stick_dir = -1;       /* the gamepad's stick in the menu: repeats */
  int last_pad = 0;                       /* the pad that last pressed a button in the menu */
  bool menu_by_pad = false;               /* the menu's last key or click came from a pad (not the mouse or keys) */
  MenuMusic music;                        /* the main menu's own tune (menu_music.h) */
  Limiter limiter;                        /* the peaks of all the sound, before the card (limiter.h) */
  /* Its gain: the game's music's own, VOLUME times MUSIC (gain * music_gain), so the same
   * settings play both at the same level; times the file brought down to the game's music
   * (RMS of music.mp3 3560, of the stage tunes 01-05 about 380 out of the sound board) */
  static constexpr float MENU_MUSIC_MATCH = 380.f / 3560.f;
  float gain = 4.f, music_gain = 1.f, fx_gain = 1.f;
  SDL_AudioStream *audio = nullptr;       /* 44.1 kHz stereo; SDL converts to what the sound card takes */
  /* RECORDS (stats.h): the achievements unlocked, one notice after the other (toast_motion.h),
   * over the game and the menus, with their chime; PC EDITION only (ARCADE ORIGINAL counts them
   * all the same). toast_from: when the one on screen appeared (SDL_GetTicksNS seconds, -1 none),
   * drawn for a window toast_ww x toast_wh */
  std::deque<int> toasts;
  bool toasts_on = false;                 /* the menu's fonts are there to draw them */
  double toast_from = -1;
  int toast_ww = 0, toast_wh = 0;
  std::vector<uint32_t> toast_px;
  AchievementChime chime;
  void achievements();                    /* the game's thread, every frame and in the menu's loops */
  void show_toast(bool on);               /* the front notice into the renderer, or none */
  /* MOTION SMOOTH: the 3D drawn again between the game's frames, `interp_t` of the way from the
   * previous list to the newest (which came at `list_at`); drawn_t: where the last 3D picture was */
  bool interp_on = false;
  float interp_t = 1.f, drawn_t = 1.f;
  uint64_t list_at = 0, list_parsed = ~0ull, next_between = 0, between_shown = 0, between_polys = 0;
  uint64_t last_show = 0, shown = 0;
  uint64_t show_took = 0;                 /* at full speed: the last picture's time (frame) */
  /* At full speed with the menu up (the power-on checks behind the menu at launch, a GAME OVER's
   * blank): the menu is what is seen, so it gets a picture at every refresh and the game the time
   * left, a frame begun only if it ends before the picture is due. Kept: a game frame's time and
   * a picture's own work (without its waits), averaged, in performance counter ticks */
  static constexpr double MENU_MARGIN = 0.15;   /* of a refresh, kept free before the picture is due */
  double game_avg = 0, picture_avg = 0;
  uint64_t t_out = 0, t_game = 0, t_draw = 0, t_show = 0, frames = 0;   /* time spent, for the report at the end */
  uint64_t handed = 0;                     /* frames whose pictures were the painter's (their making counts as drawing) */
  /* Behind time by more than a game frame (a picture that took too long, the PC busy elsewhere):
   * the frame without its picture, at most SKIP_MAX in a row, so the game and its sound keep
   * time instead of slowing down with the pictures */
  static constexpr int SKIP_MAX = 3;
  int skipped_in_row = 0;
  uint64_t skipped = 0;
  /* SLOW FRAMES: a game frame that took more than SLOW_AT of its time is written to
   * out/slow_frames.log (this run's), with where its time went: the game's own work (the CPUs
   * and the sound boards) grows with the PC busy elsewhere, the pictures with a GPU that cannot
   * keep up */
  static constexpr double SLOW_AT = 1.5;
  FILE *slow_log = nullptr;
  int slow_lines = 0;
  uint64_t between_ticks = 0, between_count = 0;   /* this frame's MOTION SMOOTH pictures */
  void note_slow(const Model2Board &b, uint64_t wall, uint64_t game, uint64_t picture, int queued, bool skip);

  /* ---- the window's pictures ----
   * What a picture is made from besides the game's lists and planes, set once a game frame
   * (prepare) and drawn as often as pictures are shown (stage): by show() for one picture at a
   * time, or by the painter below for one at every refresh of the monitor */
  struct Picture
  {
    int backdrop = -1;                    /* backdrop_mode() */
    bool unseen = false, hold_start = false, fx_scene = false, sky_wide = false, hud_on = false;
    float sky_squeeze = 0.f;
    SDL_Rect r{0, 0, 0, 0};               /* the picture's place in the window */
    int want = 1, wide = 0;               /* the 3D's scale and the sides' width */
    int ww = 0, wh = 0;                   /* the window's pixels */
    VkRenderer::SightAt sight_at[2];
    float fixed_t = -1.f;                 /* tests: every picture this far from the previous list (-1: by the clock) */
    std::string shot;                     /* tests: the picture numbered shot_serial written to this file */
    uint64_t shot_serial = 0;
  };
  Picture pic;
  uint64_t t_prepared = 0;                /* when prepare() had the planes made */
  void game_options(VideoHost &v);        /* the settings the next lists are parsed with */
  void prepare(VideoHost &v, Model2Board &b, bool fresh);
  bool stage(VideoHost &v, Model2Board &b, const Picture &p, float t);   /* false: Vulkan failed */

  /* MOTION SMOOTH's pictures on a thread of their own (the painter), one at every refresh of the
   * monitor whatever the game's frame takes: before, they were drawn by the game's own thread in
   * the time each frame left over, so a monitor faster than the game only got them from a PC
   * with time to spare (57.5 pictures a second otherwise), unevenly placed.
   * The game's thread makes each frame's lists and planes and publishes them (publish); the
   * painter draws from the newest two lists, each picture placed for the moment it is drawn at.
   * Only in a game with MOTION SMOOTH, nothing of the menu on screen: whatever else touches the
   * renderer or shows a picture itself stops the painter first (park), and show() does.
   *   vk_mutex     the renderer: the painter holds it for each whole picture, the game's
   *                thread only takes it in park()
   *   frame_mutex  the lists, VideoHost's buffers, `hud` and `pic`: the game's thread from
   *                the vblank (hold_frame, VideoHost::before_frame) until publish(), the
   *                painter while it takes what a picture needs
   *   wake_mutex   live, need_sync and the painter's sleep */
  std::thread painter;
  std::mutex vk_mutex, frame_mutex, wake_mutex;
  std::condition_variable wake;
  std::atomic<bool> live{false};          /* the painter draws (only the game's thread sets it) */
  std::atomic<bool> painter_quit{false};
  std::atomic<bool> need_sync{false};     /* the painter cannot go on by itself (the swapchain has to be made again): a show() first */
  std::atomic<bool> painter_failed{false};
  std::atomic<uint64_t> parks{0};         /* times parked: the painter starts its clock again after each */
  std::atomic<uint64_t> pictures{0};      /* pictures shown, by either thread */
  std::atomic<uint64_t> painted{0}, painted_late{0}, painted_serial{0}, shots_taken{0};
  std::atomic<uint64_t> published{0}, painted_ticks{0};
  std::atomic<bool> one_each{false};       /* (tests) a picture of each frame published, no more */
  std::atomic<double> refresh_now{60.0};
  std::atomic<int> window_w{0}, window_h{0};
  bool frame_held = false;                /* the game's thread holds frame_mutex */
  bool sync_until_ready = false;          /* pictures by show() until the renderer has its swapchain again */
  VideoHost *painter_video = nullptr;
  Model2Board *painter_board = nullptr;
  /* The painter's timeline (under frame_mutex). Only the newest two lists are kept, so the way
   * from list N-1 to N can be shown only until N+1 is parsed: it is shown from pub_tick + pub_lag,
   * pub_tick when frame N was due to begin and pub_lag how long after that a frame's lists are
   * usually published (averaged), so that it ends as the next one arrives. A frame that comes
   * later than usual finds the pictures waiting at its list; one that comes sooner cuts the way
   * short by as much */
  uint64_t pub_tick = 0, pub_serial = 0;
  double pub_period = 1.0, pub_lag = 0.0;
  void hold_frame();                      /* before a frame is touched (VideoHost::before_frame) */
  void release_frame();
  void park();                            /* the painter stopped, its picture finished: the renderer is this thread's */
  void publish(VideoHost &v, Model2Board &b, double period, double refresh, bool lockstep);
  void paint();                           /* the painter's thread */
  void end_painter();
  ~SdlFront() { end_painter(); }
  uint64_t title_pictures = 0, title_tick = 0;   /* for the pictures a second in the title */
  /* What the painter's pictures took, for out/pictures.log (note_pictures): each second with
   * fewer pictures than the monitor's refreshes, and the whole run at the end. A picture is late
   * when it starts more than a refresh and a half after the one before; it is put down to
   * whichever took longest since then: the wait for the frame (LOCK, the game's thread making
   * its own), the drawing with the frame in hand (DRAW: the polygons placed, the planes taken),
   * the rest of the picture's commands (SEND) or the GPU still at the picture before (GPU); or to
   * none of them when all four took less than half a refresh (the driver or the monitor kept it) */
  struct Paints
  {
    enum { LOCK, DRAW, SEND, GPU, PARTS };
    uint64_t pictures = 0, late = 0, late_by[PARTS] = {0, 0, 0, 0}, late_else = 0;
    uint64_t sum[PARTS] = {0, 0, 0, 0}, worst[PARTS] = {0, 0, 0, 0};
    uint64_t held = 0, held_sum = 0, held_worst = 0;     /* the game's thread with the frame: times, ticks */
    void add(const Paints &o);
  };
  std::mutex paints_mutex;
  Paints paints_second, paints_run;       /* since the last second's line; the whole run */
  uint64_t held_from = 0;                 /* when the game's thread took the frame */
  FILE *pictures_log = nullptr;
  int pictures_lines = 0;
  bool open_pictures_log();
  void note_pictures(const Model2Board &b, double shown_fps, double refresh);
  void report_pictures(FILE *to, const Paints &p, double ms) const;

  /* fonts and pictures of the menu: next to the program, in the current directory, or two
   * folders up (the program inside build/NAME of the source tree) */
  static std::string find_dir(const char *name);
  /* want_gpu false keeps the CPU rasterizer and an SDL renderer; with_menu false: no PC menu
   * and no settings file, the options at their defaults */
  bool start(int scale, bool want_gpu = true, bool with_menu = true);
  SDL_Window *window() const { return win.window; }

  /* ---- options ---- */
  void save_settings() const { if (!settings_path.empty()) fe.settings.save(settings_path.c_str()); }
  /* MODE and RESOLUTION, on the window */
  void apply_display();
  /* everything else, whenever one changes */
  void apply_settings();
  void outputs_note();                    /* GUN OUTPUTS' line in the menu (fe.outputs_note) */
  void key_rows();                        /* PLAYER 1 / 2 KEYS' rows (fe.key_rows, bindings.h) */
  /* the pointer's sight at the picture's present scale and for the mouse's player (the
   * crosshair pictures too) */
  void fit_cursor();
  /* the system pointer: an arrow in the menu, the sight of player 1 in the game unless every
   * gun draws its own or CROSSHAIRS is off */
  void pointer();

  /* ---- the menu ---- */
  void menu_key(MenuKey k, bool from_pad);
  void open_pause();
  /* an event while the menu is up */
  void menu_event(const SDL_Event &e);
  /* the gamepad's left stick moves through the menu, repeating while it is held */
  void menu_stick();
  /* what the menu chose */
  void menu_actions();
  /* PC EDITION, after PLAY until the game's own screens: LOADING on the main menu's background */
  bool loading() const;
  /* the same time, whatever draws the window: the game is still in its attract (its warning,
   * its demo), out of sight. The pause would show it, so ESC and the pad's Back leave PLAY
   * instead (cancel_play) and the game's TEST and SERVICE are not pressed */
  bool launching() const;
  /* The main menu's background in place of the game: -1 the game, 0 the background, 1 blurred
   * (OPTIONS); also for an attract not to be seen, or DEBUG's ride to its wave */
  int backdrop_mode() const;
  /* PLAY given up during LOADING: the machine reset, back to the main menu (as QUIT TO MAIN
   * MENU), so a credit already put in does not start a game behind it */
  void cancel_play();
  /* the menu's picture, when it changed, to whoever draws the window */
  bool menu_draw();
  /* GUN TEST open: what every mouse and gun does, into the menu; a press picks a player's gun */
  void gun_test();
  std::map<std::string, unsigned> gun_presses;    /* each device's trigger presses at the last look */
  bool gun_test_was = false;

  /* ---- input ---- */
  void set_volume(int v);
  void events();
  void inputs(Model2Board &b);
  /* where the guns aim on the window */
  GunInputs::Area aim_area() const;

  /* takes the samples made since the last frame (interleaved stereo) */
  void play(std::vector<int16_t> &samples, bool turbo);
  /* The window's picture. fresh: the game made a new frame (else the last one again, under the
   * menu). False when it cannot be drawn any more. */
  bool show(VideoHost &v, Model2Board &b, bool fresh, uint64_t t_in);
  /* the pause menu and its settings: the game waits here, its last picture behind the menu */
  void pause(VideoHost &v, Model2Board &b);
  /* the machine was reset (QUIT TO MAIN MENU, or the other EXPERIENCE): the same window from the
   * start, without the logo */
  void restarted();
  /* PC EDITION, the main menu up over an attract nobody sees: the game waits (as SR2's does)
   * and the menu is drawn at the monitor's rate, not at the game's 57.5 frames a second */
  bool menu_alone(const Model2Board &b) const;
  /* the game, out of sight, not yet where PLAY's credit would count (its power-on checks, the
   * blank after a GAME OVER): it runs at full speed meanwhile */
  bool getting_ready(const Model2Board &b) const;
  void hold(VideoHost &v, Model2Board &b);
  void wait_refresh(uint64_t &next);             /* until `next` plus one refresh of the monitor (pause, hold) */
  /* PC EDITION: the attract kept out of sight (hide_attract) */
  void watch_attract(Model2Board &b);
  void frame(VideoHost &v, Model2Board &b, std::vector<int16_t> &samples);
  /* --replay: after frame i of n has been shown, the next one to show (-1: quit); paused, it
   * waits here with the picture */
  long replay_next(VideoHost &v, Model2Board &b, long i, long n);
  void stop();
};
