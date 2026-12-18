/* VirtuaCop2: the game. Started without options it opens a window (`--window [SCALE]`) and runs
 * at real speed, the PC menu first (sdl_front.h has the keys); with --steps, --dump or --shots
 * and no --window it runs as vcop2_headless does. Besides the options of machine.h it takes:
 *
 *   --no-menu  --cpu-3d  --3d-scale N  --aspect auto|32:9|21:9|16:9|4:3  --aa off|msaa|fxaa
 *   --msaa 2|4|8  --hd-hud on|off  --alpha-blending on|off  --cutouts smooth|sharp  --sky smooth|original  --sky-turn world|game
 *   --textures filtered|original
 *   --sun on|off  --sun-shadows on|off  --hdr on|off  --bloom off|low|medium|high
 *   --one-mouse  --debug  --unthrottled
 *   --gpu-check [DIR]
 *   --test-pads FRAME:PAD:WHAT:FRAMES,...
 *   --window-shot FILE FRAME  --window-shots PATTERN FIRST EVERY
 *
 * With --replay FILE (an F9 snapshot) it plays the snapshot back in the window, in a loop.
 *
 * --steps, --unthrottled and --gpu-check go without the menu too: measurements and comparisons
 * run the cabinet alone. */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "machine.h"
#include "memory.h"
#include "sdl_front.h"
#include "game_outputs.h"
#include "i960_rt.h"
#include "../common/files.h"
#include <SDL3/SDL_main.h>     /* on Windows, the WinMain that calls main() */
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>           /* AttachConsole */
#endif

/* the window as the machine's host */
struct GameHost : Host
{
  SdlFront front;

  void frame(Machine &m, VideoHost &v, Model2Board &b) override
  {
    if (m.replay) { std::vector<int16_t> none; front.frame(v, b, none); return; }   /* a snapshot: the picture alone */
    m.sound.music_gain = front.music_gain; m.sound.fx_gain = front.fx_gain;
    m.sound.catch_up(b);
    m.sound.record();
    front.frame(v, b, m.sound.sound.out);
    m.script(b);                                   /* tests: --press and --aim win over the window's inputs */
    if (b.frames % 300 == 0) m.nvram.save_later(); /* every few seconds, in case the program is killed; written on a thread */
    if (front.quit) Machine::limit = 0;
  }
  bool restart() override { return front.restart; }
  void restarted() override { front.restarted(); }
  void stop() override { front.stop(); }
  long replay_next(Machine &m, long i, long n) override { front.replay_marked = m.replay_marked; return front.replay_next(m.video, bus_board(), i, n); }
};

#ifdef _WIN32
/* Saves and settings already go next to the program (SDL_GetBasePath), but the
 * screenshots (out\snap), the logs and the dumps go to the current folder. A
 * shortcut or a frontend can start the game from another one (its "Start in"):
 * unless the current folder is a game folder (a developer's run from the source
 * tree, the tests), the game goes to the folder of the program. */
static void enter_game_folder()
{
  if (GetFileAttributesW(L"res\\menu") != INVALID_FILE_ATTRIBUTES) return;
  wchar_t exe[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return;
  std::wstring dir(exe, n);
  dir.resize(dir.find_last_of(L"\\/") + 1);
  if (GetFileAttributesW((dir + L"res\\menu").c_str()) == INVALID_FILE_ATTRIBUTES) return;
  if (SetCurrentDirectoryW(dir.c_str())) printf("[files] started from another folder: using the game's own\n");
}
#endif

static Machine g_machine;
static GameHost g_host;

int main(int argc, char **argv)
{
#ifdef _WIN32
  /* a windowed program has no console: use the one of the terminal it was started from, if
   * any, unless the output already goes to a file or a pipe */
  if (!GetStdHandle(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS))
  { freopen("CONOUT$", "w", stdout); freopen("CONOUT$", "w", stderr); }
  enter_game_folder();
#endif
  Machine &m = g_machine;
  SdlFront &front = g_host.front;
  bool window = false, want_gpu = true, want_menu = true;
  int scale = 2;
  for (int i = 1; i < argc; i++)
  {
    if (const int taken = m.option(argc, argv, i)) { if (taken < 0) return 1; continue; }
    if (!strcmp(argv[i], "--unthrottled")) front.unthrottled = true;
    else if (!strcmp(argv[i], "--one-mouse")) front.one_mouse = true;   /* SECOND MOUSE off */
    else if (!strcmp(argv[i], "--debug")) front.debug_menu = true;      /* DEBUG in the main menu (debug_jump.h) */
    else if (!strcmp(argv[i], "--test-pads") && i + 1 < argc)            /* FRAME:PAD:WHAT:FRAMES,... (gun_inputs.h) */
      for (char *t = strtok(argv[++i], ","); t; t = strtok(nullptr, ","))
      {
        unsigned long long f = 0, n = 0; int pad = 0; char what[16] = {};
        if (sscanf(t, "%llu:%d:%15[a-z]:%llu", &f, &pad, what, &n) == 4) front.guns.pad_script.push_back({f, pad - 1, what, n});
      }
    else if (!strcmp(argv[i], "--window-shot") && i + 2 < argc)
    { front.shot_file = argv[++i]; front.shot_frame = strtoull(argv[++i], nullptr, 0); }
    else if (!strcmp(argv[i], "--window-shots") && i + 3 < argc)
    { front.shot_pattern = argv[++i]; front.shot_frame = strtoull(argv[++i], nullptr, 0); front.shot_every = strtoull(argv[++i], nullptr, 0); }
    else if (!strcmp(argv[i], "--no-menu")) want_menu = false;          /* straight to the cabinet's own screens */
    else if (!strcmp(argv[i], "--cpu-3d")) want_gpu = false;            /* the CPU rasterizer, not Vulkan */
    else if (!strcmp(argv[i], "--3d-scale") && i + 1 < argc) front.scale_3d = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--aspect") && i + 1 < argc)            /* --aspect auto|32:9|21:9|16:9|4:3, whatever the settings say */
    {
      for (int a = 0; a < FrontendSettings::ASPECT_COUNT; a++)
        if (!strcmp(argv[i + 1], FrontendSettings::ASPECTS[a].key)) front.aspect = a;
      i++;
    }
    else if (!strcmp(argv[i], "--aa") && i + 1 < argc)                /* --aa off|msaa|fxaa, whatever the settings say */
    {
      const char *n = argv[++i];
      using Aa = FrontendSettings::Aa;
      front.aa = !strcmp(n, "msaa") ? Aa::MSAA : !strcmp(n, "fxaa") ? Aa::FXAA : Aa::OFF;
    }
    else if (!strcmp(argv[i], "--msaa") && i + 1 < argc) front.msaa = atoi(argv[++i]);   /* --msaa 2|4|8: MSAA SAMPLES */
    else if (!strcmp(argv[i], "--hd-hud") && i + 1 < argc) front.hd_hud = strcmp(argv[++i], "off") != 0;   /* --hd-hud on|off */
    else if (!strcmp(argv[i], "--sun") && i + 1 < argc) front.sun_light = strcmp(argv[++i], "off") != 0;                   /* --sun on|off */
    else if (!strcmp(argv[i], "--sun-shadows") && i + 1 < argc) front.sun_shadows = strcmp(argv[++i], "off") != 0;   /* --sun-shadows on|off */
    else if (!strcmp(argv[i], "--hdr") && i + 1 < argc) front.hdr = strcmp(argv[++i], "off") != 0;                   /* --hdr on|off */
    else if (!strcmp(argv[i], "--bloom") && i + 1 < argc)                                                           /* --bloom off|low|medium|high */
    {
      const char *n = argv[++i];
      front.bloom = !strcmp(n, "off") ? 0 : !strcmp(n, "low") ? 1 : !strcmp(n, "high") ? 3 : 2;
    }
    else if (!strcmp(argv[i], "--alpha-blending") && i + 1 < argc) front.alpha_blending = strcmp(argv[++i], "off") != 0;   /* --alpha-blending on|off */
    else if (!strcmp(argv[i], "--shot-flash") && i + 1 < argc) front.shot_flash = strcmp(argv[++i], "off") != 0;   /* --shot-flash on|off */
    else if (!strcmp(argv[i], "--cutouts") && i + 1 < argc) front.cutouts = strcmp(argv[++i], "sharp") != 0;   /* --cutouts smooth|sharp */
    else if (!strcmp(argv[i], "--sky") && i + 1 < argc) front.sky = strcmp(argv[++i], "original") != 0;   /* --sky smooth|original */
    else if (!strcmp(argv[i], "--textures") && i + 1 < argc) front.textures = strcmp(argv[++i], "original") != 0;   /* --textures filtered|original */
    else if (!strcmp(argv[i], "--gpu-check"))                           /* --gpu-check [DIR]: GPU against CPU */
    { front.check.on = true; if (i + 1 < argc && argv[i + 1][0] != '-') front.check.dir = argv[++i]; }
    else if (!strcmp(argv[i], "--window"))
    {
      window = true;
      if (i + 1 < argc && argv[i + 1][0] >= '1' && argv[i + 1][0] <= '9') scale = atoi(argv[++i]);
    }
  }
  front.sky_turn = m.sky_turn;
  if (!m.batch) window = true;                     /* started with no options: play (or --replay) */
  front.replaying = m.replay && window;
  if (window && !m.steps_given) Machine::limit = ~0ull;
  std::string beside;                              /* data/ next to the program when it is not in the current directory */
  if (FILE *f = fopen(m.image, "rb")) fclose(f);
  else if (const char *base = SDL_GetBasePath()) { beside = std::string(base) + m.image; m.image = beside.c_str(); }
  if (window)
  {
    m.host = &g_host;
    if (m.nvram.path.empty())                      /* beside the data directory, that is, next to the program */
    {
      const std::string datadir = files::dir_of(m.image);
      const std::string dir = datadir.empty() ? datadir : datadir.substr(0, datadir.size() - 1);
      m.nvram.path = files::dir_of(dir) + "vcop2.nv";
    }
  }
  std::string error;
  if (!m.start(error))
  {
    printf("%s\n", error.c_str());
    if (window) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Virtua Cop 2", error.c_str(), nullptr);
    return 1;
  }
  if (window)
  {
    front.outputs_by_option = gun_outputs::live().server.is_open();   /* --outputs-port: open whatever the settings say */
    /* measurements and comparisons run the cabinet alone */
    if (!front.start(scale, want_gpu, want_menu && !m.steps_given && !front.unthrottled && !front.check.on && !m.replay)) return 1;
    rt_steady_turns = !front.check.on;            /* STEADY TURNS, in both editions (steady_turns.cpp) */
    rt_missing_hook = [](const char *message) {
      std::string text = std::string("The game reached code that is not recompiled yet:\n") + message +
                         "\n\nThe address was added to missing_code.txt.";
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Virtua Cop 2", text.c_str(), g_host.front.window());
    };
  }
  m.run();
  return 0;
}
