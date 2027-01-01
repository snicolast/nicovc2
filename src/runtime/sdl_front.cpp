/* SdlFront (sdl_front.h) */
#include "sdl_front.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include "../video/video_host.h"
#include "../common/files.h"
#include "game_state.h"
#include "game_outputs.h"
#include "stats.h"
#include "debug_jump.h"
#include "bindings.h"
#include "bus.h"
#include "i960_rt.h"

std::string SdlFront::find_dir(const char *name)
{
  const char *base = SDL_GetBasePath();
  const std::string b = base ? base : "";
  for (const std::string &dir : {b, std::string(), b + "../../"})
  {
    const std::string path = dir + name;
    SDL_PathInfo info;
    if (SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) return path;
  }
  return std::string();
}

bool SdlFront::start(int scale, bool want_gpu, bool with_menu)
{
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) { printf("SDL_Init: %s\n", SDL_GetError()); return false; }
  started_at = SDL_GetPerformanceCounter();
  if (with_menu || replaying)                                    /* a replay: the player's settings, no menu */
  {
    if (with_menu)
    {
      const std::string fonts = find_dir("third_party/fonts"), res = find_dir("res");
      menu = !fonts.empty() && fe.init(fonts, res);
      if (menu) music.open(res);                                  /* the main menu's music, read in the background */
      if (!menu) printf("no menu: its fonts (third_party/fonts) are not next to the program\n");
    }
    const char *base = SDL_GetBasePath();
    settings_path = std::string(base ? base : "") + "settings.ini";
    fe.settings.load(settings_path.c_str());
    bind_init(std::string(base ? base : "") + "controls.ini");   /* the players' keys (bindings.h) */
    bind_set_mouse_reader(GunInputs::mouse_button_held, &guns);
    fe.settings.running = fe.settings.experience;
    if (menu) stats_init(base ? base : "");                      /* RECORDS: the achievements, counted in a player's games (stats.h) */
  }
  else fe.settings.look[0] = FrontendSettings::Look::arcade(), fe.settings.look[0].scale_3d = 0;   /* the cabinet's picture, as the tests expect */
  if (!menu && getenv("VC2_STATS_TEST"))                         /* tests: the achievements' notices without the menu (machine.cpp) */
  {
    const std::string fonts = find_dir("third_party/fonts");
    toasts_on = !fonts.empty() && fe.init(fonts, find_dir("res"));
  }
  if (menu) toasts_on = true;
  if (one_mouse) fe.settings.mice = false;
  fe.show_debug = debug_menu || fe.settings.debug_menu;          /* DEBUG: hidden for players */
  if (const char *mode = getenv("VC2_SCENE")) scene_test = !strcmp(mode, "world") ? SCENE_WORLD : !strcmp(mode, "draw") ? SCENE_NEW : !strcmp(mode, "plain") ? SCENE_PLAIN : SCENE_USUAL, scene_forced = true;
  world_map = fe.settings.world_map || getenv("VC2_WORLD_MAP") != nullptr;      /* WORLD MAP (tests, wide_scenery.cpp) */
  rt_world_map = world_map || scene_test == SCENE_WORLD;
  if (const char *r = getenv("VC2_WORLD_REACH")) rt_world_reach = atoi(r);
  if (const char *r = getenv("VC2_WORLD_FAR")) rt_world_far = atoi(r);
  if (const char *r = getenv("VC2_PROPS_AHEAD")) rt_props_ahead = atoi(r);
  if (scale_3d >= 0) fe.settings.cur().scale_3d = scale_3d;
  if (aspect >= 0) fe.settings.cur().aspect = aspect;
  if (hd_hud >= 0) fe.settings.cur().hd_hud = hd_hud != 0;
  if (alpha_blending >= 0) fe.settings.cur().alpha_blending = alpha_blending != 0;
  if (shot_flash >= 0) fe.settings.cur().shot_flash = shot_flash != 0;
  if (cutouts >= 0) fe.settings.cur().cutouts = cutouts != 0;
  if (sun_light >= 0) fe.settings.cur().sun = sun_light != 0;
  if (sun_shadows >= 0) fe.settings.cur().shadows = sun_shadows != 0;
  if (hdr >= 0) fe.settings.cur().hdr = hdr != 0;
  if (bloom >= 0) fe.settings.cur().bloom = bloom;
  if (sky >= 0) fe.settings.cur().sky = sky != 0;
  if (textures >= 0) fe.settings.cur().textures = textures != 0;
  if (aa >= 0) fe.settings.cur().aa = aa;
  if (msaa >= 0) fe.settings.cur().msaa = msaa;
  win.settings = &fe.settings;
  win.cabinet_only = check.on;
  {
    /* the pipelines the graphics card's driver compiles, kept for the next run (in save/ beside
     * the program, as RECORDS' files), the game's mark for the window while they are, and the
     * MSAA they are made for (apply_settings' want_samples, known before them) */
    const char *base = SDL_GetBasePath();
    win.vk.set_pipeline_cache_file(std::string(base ? base : "") + "save/pipeline_cache.bin");
    if (const std::string res = find_dir("res"); !res.empty()) nico::wait_mark_file(res + "/menu/logo.png");
    const FrontendSettings::Look &g = fe.settings.cur();
    win.vk.want_samples = check.on || g.aa != FrontendSettings::Aa::MSAA ? 1 : g.msaa;
    win.open_in_mode = menu;                       /* the window opens in MODE and RESOLUTION already (apply_display below) */
  }
  if (!win.open(scale, want_gpu, aspect)) return false;
  cursor_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
  fe.gpu = win.use_gpu;
  if (menu)                                                      /* the main menu's background: moving on the GPU, still on the CPU */
  {
    int bw = 0, bh = 0;
    const std::vector<uint32_t> &px = fe.backdrop_pixels(bw, bh);
    if (bw > 0 && win.use_gpu && !win.vk.set_backdrop(px.data(), bw, bh)) printf("vulkan: no menu background\n");
    if (bw > 0 && !win.use_gpu && !win.set_backdrop_cpu(px, bw, bh)) printf("no menu background: %s\n", SDL_GetError());
  }
  fe.has.widescreen = fe.has.color = fe.has.sharpen = win.use_gpu;   /* what the renderer does today; the rest shows as coming */
  fe.has.sun = true;                                             /* SUN: the geometry's light, either picture */
  fe.has.shadows = win.use_gpu;                                  /* SUN SHADOWS: a shadow map on the GPU */
  fe.has.hdr = fe.has.bloom = win.use_gpu;                       /* HDR LIGHTING, BLOOM: the GPU's picture */
  if (win.use_gpu)                                               /* HD HUD: its pictures on the GPU once */
  {
    const std::string dir = find_dir("textures/hud");
    if (!dir.empty() && hd_pack.load(dir, bus_data()) && !win.vk.set_hud(hd_pack)) hd_pack = hud_pack::Pack();
    hd_pack.drop_pictures();
  }
  fe.has.hd_hud = win.use_gpu && !hd_pack.empty();
  fe.has.msaa = win.use_gpu && win.vk.max_samples > 1;
  fe.has.msaa_counts = int(win.vk.sample_counts & 14u);
  fe.has.fxaa = win.use_gpu;
  fe.mice_available = RawMice::AVAILABLE;
  for (int st = 0; st < debug_jump::STAGES; st++)               /* DEBUG: the waves of each area, from the program */
    for (int a = 0; a < debug_jump::AREAS; a++) fe.debug_waves[st][a] = debug_jump::waves(st, a);
  if (!RawMice::AVAILABLE) fe.settings.mice = false;
  win.list_resolutions(fe);
  if (menu)
  {
    /* (already in them since the window opened, on the GPU) */
    if ((fe.settings.display_mode != FrontendSettings::Mode::WINDOW || fe.settings.res_w > 0) && !win.opened_in_mode) apply_display();
    /* PC EDITION: the logo, then the main menu; ARCADE ORIGINAL: straight to the cabinet */
    if (!fe.settings.running) fe.open_splash();
  }
  apply_settings();
  if (win.use_gpu) win.vk.save_pipeline_cache();   /* what start-up compiled, kept even if the run ends without stop() */
  guns.open_test_pads();
  const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 44100};
  audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  if (!audio) printf("no sound: %s\n", SDL_GetError());
  else SDL_ResumeAudioStreamDevice(audio);
  pacer.next_tick = pacer.fps_tick = SDL_GetPerformanceCounter();
  return true;
}

/* ---- options ---- */

void SdlFront::apply_display()
{
  park();
  win.apply_display(fe.settings);
  fe.invalidate();
}

void SdlFront::apply_settings()
{
  park();                                          /* (the renderer's settings) */
  FrontendSettings &s = fe.settings;
  const FrontendSettings::Look &g = s.cur();
  scale_3d = std::clamp(g.scale_3d, 0, 8);
  gain = float(std::clamp(s.volume, 0, 10)) * 0.8f;          /* 5, the default: the board's low level times 4 */
  music_gain = float(std::clamp(s.music, 0, 10)) / 10.f;      /* each a part of VOLUME (sound_host.h) */
  fx_gain = float(std::clamp(s.effects, 0, 10)) / 10.f;
  guns.edge_reload = s.edge_reload;                            /* EDGE RELOAD */
  if (!vc2::text_language_forced) vc2::text_language = s.language;   /* LANGUAGE (game_state.h; --language wins) */
  guns.sight_speed = GunInputs::SIGHT_SPEED * float(std::clamp(s.pad_speed, 1, 10)) / 5.f;
  if (s.crosshair_style != crosshair_style) load_crosshairs();   /* CROSSHAIR STYLE */
  sun = g.sun || getenv("VC2_SUN") != nullptr;                 /* SUN (VC2_SUN: on whatever the settings say) */
  /* the new renderer, the 3D drawn by the graphics card, both editions'; OLD RENDERER (settings.ini,
   * no row) or no Vulkan: the usual one. Its key changing wins over F7's choice; the tests'
   * VC2_SCENE over both */
  if (const int asked = !s.old_renderer && win.use_gpu ? SCENE_WORLD : SCENE_USUAL; asked != scene_asked)
  {
    scene_asked = asked;
    if (!scene_forced) scene_test = asked, rt_world_map = world_map || scene_test == SCENE_WORLD;
  }
  win.gun_border = win.vk.gun_border = float(std::clamp(s.gun_border, 0, 5)) / 100.f;   /* WHITE BORDER, over the game and the menus */
  if (win.use_gpu)
  {
    VkRenderer &vk = win.vk;
    vk.set_smooth(g.smooth); vk.set_vsync(s.vsync);
    vk.set_lean_queue((g.motion || s.sync_monitor) && !check.on);   /* MOTION SMOOTH's pictures, or SYNC TO MONITOR's frames, at every refresh: none waiting longer than it must */
    vk.saturation = float(g.saturation) / 100.f; vk.gamma = float(g.gamma) / 100.f;
    vk.sharpen = g.sharpen ? 0.5f : 0.f;                         /* Sega Rally 2's amount */
    vk.want_samples = check.on || g.aa != FrontendSettings::Aa::MSAA ? 1 : g.msaa;      /* MSAA (2X, 4X, 8X); the comparison with the CPU has none */
    vk.fxaa = !check.on && g.aa == FrontendSettings::Aa::FXAA;                            /* FXAA, on the finished 3D picture */
    vk.smooth_checker = !check.on && g.alpha_blending;                                  /* ALPHA BLENDING */
    vk.texture_filter = !check.on && g.textures;                                         /* TEXTURE FILTERING */
    vk.soft_edges = !check.on && g.cutouts;                                              /* SMOOTH CUTOUTS */
    if (const char *w = getenv("VC2_EDGE_WIDTH")) vk.edge_width = float(atof(w));       /* (tests: the outline's width in pixels) */
    vk.real_depth = !check.on;                                                           /* REAL DEPTH: each pixel's own depth (the board's order for the comparison) */
    vk.scene_draw = scene_test >= SCENE_NEW;                                             /* SCENE DRAWN on trial */
    vk.sun_shadows = sun && g.shadows;                                                   /* SUN SHADOWS */
    vk.hdr = !check.on && g.hdr;                                                         /* HDR LIGHTING */
    static constexpr float BLOOM_LEVELS[4] = {0.f, 0.5f, 1.f, 1.6f};                     /* BLOOM: OFF, LOW, MEDIUM, HIGH */
    vk.bloom = check.on ? 0.f : BLOOM_LEVELS[std::clamp(g.bloom, 0, 3)];
    if (const char *sh = getenv("VC2_SHADOWS"))   /* range[,strength]: on whatever the settings say */
    {
      vk.sun_shadows = sun = true;
      sscanf(sh, "%f,%f", &vk.shadow_range, &vk.shadow_strength);
    }
  }
  else
  {
    SDL_SetTextureScaleMode(win.texture, g.smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    SDL_SetRenderVSync(win.renderer, s.vsync ? 1 : 0);
  }
  RawMice &mice = guns.mice;
  if (s.mice && !mice.on) { if (!mice.start(win.window)) s.mice = false; }
  else if (!s.mice && mice.on) { mice.stop(); guns.sight[0].shown = false; }
  if (mice.on) mice.set_saved(s.gun_p1, s.gun_p2);           /* the guns GUN TEST picked */
  /* GUN OUTPUTS: the server for the guns' force-feedback programs (not closed when the
   * command line opened it: --outputs-port) */
  gun_outputs::Server &server = gun_outputs::live().server;
  outputs_error.clear();
  if (s.gun_outputs && !server.is_open())
  {
    std::string why;
    if (server.open(OUTPUTS_PORT, why)) printf("GUN OUTPUTS: serving MAME network outputs on 127.0.0.1:%d\n", OUTPUTS_PORT);
    else { outputs_error = why; printf("GUN OUTPUTS: %s\n", why.c_str()); }
  }
  else if (!s.gun_outputs && server.is_open() && !outputs_by_option) server.close();
  outputs_clients = -1;
  outputs_note();
  pointer();
}

/* PLAYER 1 / 2 KEYS' rows in CONTROLS (bindings.h), and the one waiting for its key */
void SdlFront::key_rows()
{
  if (!fe.active()) return;
  std::vector<Frontend::KeyRow> rows;
  for (const BindRow &r : bind_rows()) rows.push_back({r.label, r.value, r.hint, {r.slot[0], r.slot[1]}, r.fixed});
  const int listen = bind_listening() ? bind_listen_act() : -1, slot = bind_listen_slot();
  const std::wstring text = bind_listen_text(), hint = bind_listen_note();
  const bool def[2] = {bind_is_default(0), bind_is_default(1)};
  if (rows == fe.key_rows && listen == fe.key_listen && slot == fe.key_listen_slot && text == fe.key_listen_text && hint == fe.key_listen_hint &&
      def[0] == fe.keys_default[0] && def[1] == fe.keys_default[1])
    return;
  fe.key_rows = std::move(rows);
  fe.key_listen = listen;
  fe.key_listen_slot = slot;
  fe.key_listen_text = text;
  fe.key_listen_hint = hint;
  fe.keys_default[0] = def[0];
  fe.keys_default[1] = def[1];
  fe.invalidate();
}

/* GUN OUTPUTS' line in the menu: what its server does now */
void SdlFront::outputs_note()
{
  const gun_outputs::Server &server = gun_outputs::live().server;
  const int n = server.is_open() ? server.clients() : -2;
  if (n == outputs_clients) return;
  outputs_clients = n;
  std::wstring note;
  if (!outputs_error.empty()) note = L"Not available: " + std::wstring(outputs_error.begin(), outputs_error.end());
  else if (n == 0) note = L"Waiting on port 8000 for Hook Of The Reaper or QMamehook (MAME network outputs, game \"vcop2\")";
  else if (n > 0) note = L"Connected: " + std::to_wstring(n) + (n == 1 ? L" program receives" : L" programs receive") +
                         L" the recoil, hits, bullets and lives (game \"vcop2\")";
  if (note != fe.outputs_note) { fe.outputs_note = note; fe.invalidate(); }
}

void SdlFront::fit_cursor()
{
  const SDL_Rect r = win.picture();
  const float k = std::round(float(r.h) / float(H) * 4.f) / 4.f;
  const int player = slots.mouse_player();
  const bool refit = r.h > 0 && r.h != crosshair_fit_h;
  if (refit)                                       /* the crosshair pictures: their pixels at 1080 lines */
  {
    crosshair_fit_h = r.h;
    park();                                        /* (the renderer's crosshair pictures) */
    for (int p = 0; p < 2; p++)
    {
      crosshair_fit[p] = Crosshairs::scaled(crosshairs.pic[p], float(r.h) / 1080.f);
      if (win.use_gpu) win.vk.set_sight(p, crosshair_fit[p].empty() ? nullptr : crosshair_fit[p].px.data(), crosshair_fit[p].w, crosshair_fit[p].h);
    }
  }
  if (r.h <= 0 || (cursor_cross && !refit && k == cursor_k && player == cursor_player)) return;
  SDL_Cursor *old = cursor_cross;
  const Crosshairs::Picture &own = crosshair_fit[player & 1];
  cursor_cross = own.empty() ? nullptr : GameWindow::picture_cursor(own.px.data(), own.w, own.h);
  if (!cursor_cross) cursor_cross = GameWindow::sight_cursor(k, player);
  cursor_k = k; cursor_player = player;
  pointer();
  if (old) SDL_DestroyCursor(old);
}

void SdlFront::load_crosshairs()
{
  crosshair_style = fe.settings.crosshair_style;
  crosshairs.load(crosshair_style == 1);
  for (int p = 0; p < 2; p++)                      /* the menu shows them (its preview) */
  {
    const Crosshairs::Picture &f = crosshairs.file[p];
    fe.set_crosshair(p, crosshairs.own[p], f.px, f.w, f.h);
  }
  crosshair_fit_h = -1;                            /* fit_cursor scales them again, and makes the pointer */
  fe.invalidate();
}

void SdlFront::pointer()
{
  if (fe.gun_test_open()) SDL_HideCursor();          /* each gun has its mark there */
  else if (fe.active()) { SDL_SetCursor(cursor_arrow); SDL_ShowCursor(); }
  else if (guns.mice.two() || !fe.settings.crosshair || guns.pointer_idle) SDL_HideCursor();   /* (pointer_idle: its player is out) */
  else if (cursor_cross) { SDL_SetCursor(cursor_cross); SDL_ShowCursor(); }
}

/* ---- the menu ---- */

void SdlFront::menu_key(MenuKey k, bool from_pad)
{
  if (fe.pad_prompts != from_pad) { fe.pad_prompts = from_pad; fe.invalidate(); }
  fe.key(k);
}

void SdlFront::open_pause()
{
  fe.can_quit_to_menu = !fe.settings.running;
  fe.open(Frontend::Screen::Pause);
  pointer();
}

void SdlFront::menu_event(const SDL_Event &e)
{
  int ww, wh, lw, lh;
  win.output_size(ww, wh);
  SDL_GetWindowSize(win.window, &lw, &lh);
  auto px = [&](float x) { return int(x * float(ww) / float(std::max(lw, 1))); };
  auto py = [&](float y) { return int(y * float(wh) / float(std::max(lh, 1))); };
  if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) menu_by_pad = false;
  if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) menu_by_pad = true;
  switch (e.type)
  {
  case SDL_EVENT_KEY_DOWN:
    switch (e.key.key)
    {
    case SDLK_UP: case SDLK_W: menu_key(MenuKey::Up, false); break;
    case SDLK_DOWN: case SDLK_S: menu_key(MenuKey::Down, false); break;
    case SDLK_LEFT: case SDLK_A: menu_key(MenuKey::Left, false); break;
    case SDLK_RIGHT: case SDLK_D: menu_key(MenuKey::Right, false); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: if (!e.key.repeat) menu_key(MenuKey::Enter, false); break;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: if (!e.key.repeat) menu_key(MenuKey::Back, false); break;
    case SDLK_Q: menu_key(MenuKey::TabPrev, false); break;
    case SDLK_E: menu_key(MenuKey::TabNext, false); break;
    case SDLK_TAB: menu_key((e.key.mod & SDL_KMOD_SHIFT) ? MenuKey::TabPrev : MenuKey::TabNext, false); break;
    case SDLK_PAGEUP: menu_key(MenuKey::PageUp, false); break;
    case SDLK_PAGEDOWN: menu_key(MenuKey::PageDown, false); break;
    case SDLK_DELETE: menu_key(MenuKey::Clear, false); break;
    case SDLK_R: menu_key(MenuKey::Reset, false); break;
    default: break;
    }
    break;
  case SDL_EVENT_MOUSE_MOTION: fe.mouse_move(px(e.motion.x), py(e.motion.y)); break;
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
    if (e.button.button == SDL_BUTTON_LEFT) fe.click(px(e.button.x), py(e.button.y));
    else if (e.button.button == SDL_BUTTON_RIGHT && !fe.gun_test_open()) fe.key(MenuKey::Back);   /* (there: a gun reloading) */
    break;
  case SDL_EVENT_MOUSE_WHEEL:
    if (e.wheel.y != 0) fe.wheel(px(e.wheel.mouse_x), py(e.wheel.mouse_y), e.wheel.y > 0 ? 1 : -1);
    break;
  case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    if (guns.pad_index(e.gbutton.which) >= 0) last_pad = guns.pad_index(e.gbutton.which);
    switch (e.gbutton.button)
    {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: menu_key(MenuKey::Up, true); break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: menu_key(MenuKey::Down, true); break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: menu_key(MenuKey::Left, true); break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: menu_key(MenuKey::Right, true); break;
    case SDL_GAMEPAD_BUTTON_START:                             /* Start again leaves the pause menu, as it opened it */
      menu_key(fe.screen() == Frontend::Screen::Pause ? MenuKey::Back : MenuKey::Enter, true); break;
    case SDL_GAMEPAD_BUTTON_SOUTH: menu_key(MenuKey::Enter, true); break;
    case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: menu_key(MenuKey::Back, true); break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: menu_key(MenuKey::TabPrev, true); break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: menu_key(MenuKey::TabNext, true); break;
    case SDL_GAMEPAD_BUTTON_NORTH: menu_key(MenuKey::Reset, true); break;
    default: break;
    }
    break;
  default: break;
  }
}

void SdlFront::menu_stick()
{
  if (!guns.any_pad() || !fe.active()) { stick_dir = -1; return; }
  const int dir = guns.stick();
  const double now = double(SDL_GetPerformanceCounter()) / double(SDL_GetPerformanceFrequency());
  if (dir < 0) { stick_dir = -1; return; }
  if (dir == stick_dir && now < stick_next) return;
  stick_next = now + (dir == stick_dir ? 0.12 : 0.4);
  stick_dir = dir;
  static constexpr MenuKey KEYS[4] = {MenuKey::Up, MenuKey::Down, MenuKey::Left, MenuKey::Right};
  menu_key(KEYS[dir], true);
}

void SdlFront::menu_actions()
{
  for (Frontend::Action a : fe.take_actions())
    switch (a)
    {
    case Frontend::Action::Play:
      fe.loading_hint.clear();
      fe.close(); slots.play_asked = true; guns.hold_fire = true; play_at = SDL_GetPerformanceCounter();
      if (slots.pads_auto() && menu_by_pad && guns.pads[last_pad]) slots.play_with_pad(last_pad);   /* chosen with a pad: player 1's */
      pointer();
      break;
    case Frontend::Action::StartDebug:             /* DEBUG: PLAY's credit, then the game on its own to the wave */
    {
      const FrontendSettings &st = fe.settings;
      debug_jump::start({st.debug_stage, st.debug_area, st.debug_wave}, false, st.debug_invincible);
      fe.loading_hint = L"DEBUG:  FILE " + std::to_wstring(st.debug_stage + 1) + L",  AREA " + std::to_wstring(st.debug_area + 1) +
                        L",  WAVE " + std::to_wstring(st.debug_wave + 1) + (st.debug_invincible ? L",  INVINCIBLE" : L"") +
                        L".  The game plays itself up to there";
      save_settings();
      fe.close(); slots.play_asked = true; guns.hold_fire = true; play_at = SDL_GetPerformanceCounter();
      if (slots.pads_auto() && menu_by_pad && guns.pads[last_pad]) slots.play_with_pad(last_pad);
      pointer();
      break;
    }
    case Frontend::Action::Resume: fe.close(); guns.hold_fire = true; pointer(); break;
    case Frontend::Action::Quit: quit = true; break;
    case Frontend::Action::QuitToMenu: case Frontend::Action::Restart: quit = restart = true; break;
    case Frontend::Action::SettingsChanged: apply_settings(); save_settings(); break;
    case Frontend::Action::DisplayChanged: apply_display(); save_settings(); break;
    case Frontend::Action::PickCrosshair: crosshairs.pick(win.window, fe.crosshair_pick); break;
    case Frontend::Action::BindKey: bind_listen(fe.key_row, fe.key_slot); break;
    case Frontend::Action::BindClear: bind_clear(fe.key_row, fe.key_slot); break;
    case Frontend::Action::BindCancel: bind_listen_cancel(); break;
    case Frontend::Action::BindReset: bind_reset(fe.key_row); break;
    default: break;
    }
  if (const int got = crosshairs.picked())         /* PLAYER 1 / 2 PICTURE: copied beside the game; shown from now on */
  {
    const int p = crosshairs.picked_for;
    const std::wstring name = p ? L"crosshair_p2.png" : L"crosshair.png";
    if (got > 0)
    {
      fe.settings.crosshair_style = 1;
      load_crosshairs();
      save_settings();
      const Crosshairs::Picture &f = crosshairs.file[p];
      fe.crosshair_note[p] = L"Saved as " + name + L" (" + std::to_wstring(f.w) + L" x " + std::to_wstring(f.h) +
                             L").  Player " + std::to_wstring(p + 1) + L"'s crosshair from now on, as shown here";
    }
    else fe.crosshair_note[p] = L"That file is not a picture the game can read: " + name + L" stays as it was.  Pick a PNG";
    fe.invalidate();
  }
}

bool SdlFront::launching() const
{
  /* DEBUG: until the game is at the wave */
  return menu && !fe.settings.running &&
         ((hide_attract && (slots.play_asked || starting > 0 || slots.auto_start[0] >= 0)) || debug_jump::busy());
}

int SdlFront::backdrop_mode() const
{
  return !menu ? -1 : fe.backdrop() >= 0 ? fe.backdrop() : (hide_attract || debug_jump::busy()) && !fe.over_game() ? 0 : -1;
}

bool SdlFront::loading() const
{
  return !fe.active() && launching();
}

void SdlFront::cancel_play()
{
  printf("LOADING: PLAY given up, back to the main menu\n");
  quit = restart = true;
}

void SdlFront::gun_test()
{
  const bool open = fe.gun_test_open();
  if (open != gun_test_was) { gun_test_was = open; gun_presses.clear(); pointer(); }
  if (!open) return;
  int ww, wh;
  win.output_size(ww, wh);
  const double now = double(SDL_GetTicksNS()) / 1e9;
  std::vector<Frontend::GunView> view;
  int hidden = 0;
  for (const RawMice::Device &d : guns.mice.devices())
  {
    const auto known = gun_presses.find(d.path);
    const bool fired = known != gun_presses.end() && d.presses > known->second;
    gun_presses[d.path] = d.presses;
    if (fired && fe.picking_guns()) fe.gun_fired(d.path);
    if (!d.last_input) { hidden++; continue; }   /* nothing from it yet: the pointer side of a keyboard, say, until it moves */
    view.push_back({d.path, d.name, d.absolute, now - d.last_input < 1.0, d.has_pos, int(d.x * float(ww)), int(d.y * float(wh)),
                    d.trigger, d.reload, d.player});
  }
  if (view != fe.guns || hidden != fe.quiet_mice) { fe.guns = view; fe.quiet_mice = hidden; fe.invalidate(); }
}

void SdlFront::show_toast(bool on)
{
  park();                                          /* (the renderer's notice) */
  toast_motion::Box box;
  if (on)
  {
    win.output_size(toast_ww, toast_wh);
    const AchievementInfo &a = achievement_table()[size_t(toasts.front())];
    box = fe.draw_toast(a.name, a.text, toast_ww, toast_wh, toast_px);
  }
  else toast_px.clear();
  if (win.use_gpu) win.vk.set_toast(on ? toast_px.data() : nullptr, box, toast_from);
  else win.set_toast_cpu(toast_px, box, toast_from);
}

void SdlFront::achievements()
{
  if (!stats_on()) return;
  for (int i : stats_take_new_achievements())
    if (toasts_on && !fe.settings.running && i >= 0 && size_t(i) < achievement_table().size()) toasts.push_back(i);   /* (ARCADE ORIGINAL: counted, not shown) */
  /* the main menu's count and the RECORDS page: up to date while they are open */
  if (fe.screen() == Frontend::Screen::Main || fe.records_open())
  {
    StatsView v = stats_view();
    if (!(v.stats == fe.records.stats) || v.unlocked != fe.records.unlocked) { fe.records = std::move(v); fe.invalidate(); }
  }
  const double now = double(SDL_GetTicksNS()) / 1e9;
  if (toast_from >= 0)
  {
    int ww, wh;
    win.output_size(ww, wh);
    if (now - toast_from >= toast_motion::SHOW) { toasts.pop_front(); toast_from = -1; if (toasts.empty()) show_toast(false); }
    else if (ww != toast_ww || wh != toast_wh) show_toast(true);   /* a new window size: drawn for it, where it was in its movement */
  }
  if (toast_from < 0 && !toasts.empty())
  {
    toast_from = now;
    show_toast(true);
    chime.start(0.3f * std::min(float(fe.settings.volume) / 5.f, 2.f) * float(fe.settings.effects) / 10.f);
  }
}

bool SdlFront::menu_draw()
{
  park();                                          /* (the renderer's overlay) */
  gun_test();
  key_rows();
  if (!fe.active() && loading())
  {
    int w, h;
    win.output_size(w, h);
    if (w <= 0 || h <= 0) return false;
    if (!fe.draw_loading(w, h, overlay)) return false;
    if (win.use_gpu) overlay_shown = win.vk.set_overlay(overlay.data(), w, h, fe.loading_rows[0], fe.loading_rows[1]);
    else overlay_shown = win.set_overlay_cpu(overlay, w, h);
    return true;
  }
  if (!fe.active())
  {
    const bool was = overlay_shown;
    if (overlay_shown && win.use_gpu) win.vk.set_overlay(nullptr, 0, 0);
    fe.loading_step_ = -1;
    overlay_shown = false;
    return was;
  }
  fe.loading_step_ = -1;                           /* (`overlay` gets the menu: LOADING draws all of itself next time) */
  int w, h;
  win.output_size(w, h);
  if (w <= 0 || h <= 0) return false;
  fe.client_w = w; fe.client_h = h;
  if (const double hz = FramePacer::refresh_hz(win.window); int(std::lround(hz)) != fe.refresh_hz || RefreshPace::fits(hz, FRAME_HZ) != fe.refresh_fits)
  {
    fe.refresh_hz = int(std::lround(hz)); fe.refresh_fits = RefreshPace::fits(hz, FRAME_HZ);
    fe.invalidate();
  }
  if (!overlay_shown) fe.invalidate();
  if (!fe.draw(w, h, overlay)) return false;
  if (win.use_gpu) overlay_shown = win.vk.set_overlay(overlay.data(), w, h);
  else overlay_shown = win.set_overlay_cpu(overlay, w, h);
  return true;
}

/* ---- input ---- */

void SdlFront::set_volume(int v)
{
  fe.settings.volume = std::clamp(v, 0, 10);
  apply_settings(); save_settings(); fe.invalidate();
}

void SdlFront::events()
{
  for (SDL_Event e; SDL_PollEvent(&e);)
  {
    if (e.type == SDL_EVENT_QUIT) quit = true;
    if (const int i = guns.pad_event(e); i >= 0) slots.pad_owner[i] = -1;
    bind_joystick_event(e);                        /* every joystick opened: its buttons can be the players' (issue #77) */
    if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED)
    {
      fe.gamepads = guns.gamepad_names();
      if (!guns.any_pad() && fe.pad_prompts) fe.pad_prompts = false;
      fe.invalidate();
    }
    if (e.type == SDL_EVENT_DISPLAY_ADDED || e.type == SDL_EVENT_DISPLAY_REMOVED || e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) win.list_resolutions(fe);
    if (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || e.type == SDL_EVENT_WINDOW_RESTORED || e.type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
        e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED)
    { park(); win.keep_composited(); }
    if (fe.active() && bind_listening())           /* PLAYER 1 / 2 KEYS waits for a key: the next one is it, Esc cancels */
    {
      if (e.type == SDL_EVENT_KEY_DOWN)
      {
        if (!e.key.repeat) { if (e.key.scancode == SDL_SCANCODE_ESCAPE) bind_listen_cancel(); else bind_take_key(int(e.key.scancode)); }
        continue;
      }
      /* a joystick's button, a light gun's or a gamepad's: SDL sends it before the gamepad's own */
      if (e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN) { bind_take_joy(unsigned(e.jbutton.which), int(e.jbutton.button)); continue; }
      /* a mouse's or light gun's button: the right one, the middle one, 4 and 5 are taken, and the
       * prompt says what the trigger was (issue #77); Esc cancels. With the raw mice they come from there,
       * with their device (below), else from SDL, of any mouse */
      if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) { if (!guns.mice.on) bind_take_mouse(int(e.button.button), ""); continue; }
      if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) continue;
    }
    /* the gamepad's press that a row just took is not the menu's too */
    if (fe.active() && bind_listen_act() >= 0 && (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN)) continue;
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat)
    {
      if (e.key.key == SDLK_PLUS || e.key.key == SDLK_KP_PLUS || e.key.key == SDLK_EQUALS) set_volume(fe.settings.volume + 1);
      if (e.key.key == SDLK_MINUS || e.key.key == SDLK_KP_MINUS) set_volume(fe.settings.volume - 1);
      if (e.key.key == SDLK_F3)                                /* 3D resolution: window, x1..x4 */
      { fe.settings.cur().scale_3d = scale_3d >= 4 ? 0 : scale_3d + 1; apply_settings(); save_settings(); fe.invalidate(); }
      if (e.key.key == SDLK_F9) snap_key = true;
      if (e.key.key == SDLK_F7 && fe.show_debug && win.use_gpu)   /* SCENE DRAWN on trial */
      {
        scene_test = (scene_test + 1) % 4;
        rt_world_map = world_map || scene_test == SCENE_WORLD;
        printf("3D: %s\n", scene_test == SCENE_WORLD ? "drawn from the models, the wide screen's sides from the world map (new)" : scene_test == SCENE_NEW ? "drawn from the models (new)" :
                           scene_test == SCENE_PLAIN ? "as always, without what the new way lacks" : "as always");
        apply_settings();
      }
      if (replaying)
      {
        if (e.key.key == SDLK_SPACE) replay_paused = !replay_paused;
        if (e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT) { replay_paused = true; replay_step = e.key.key == SDLK_LEFT ? -1 : 1; }
        if (e.key.key == SDLK_UP) replay_t = std::min(replay_t + 0.25f, 1.f);
        if (e.key.key == SDLK_DOWN) replay_t = std::max(replay_t - 0.25f, 0.f);
      }
      if (e.key.key == SDLK_F11)
      {
        using Mode = FrontendSettings::Mode;
        fe.settings.display_mode = fe.settings.display_mode != Mode::WINDOW ? Mode::WINDOW : Mode::BORDERLESS;
        apply_display(); save_settings();
      }
    }
    if (fe.active()) { menu_event(e); continue; }
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_ESCAPE)
    { if (launching()) cancel_play(); else if (menu) open_pause(); else quit = true; }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
    {
      if (e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK && menu)
      { if (launching()) cancel_play(); else { open_pause(); fe.pad_prompts = true; } }
      if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START)        /* credit and start, or the pause for a player in the game */
      {
        const int i = guns.pad_index(e.gbutton.which);
        const int status[2] = {vc2::status(0), vc2::status(1)};      /* (on CONTINUE?, Start continues) */
        switch (slots.pad_start(i, status, menu, i >= 0 && guns.pad_played[i]))
        {
        case PlayerSlots::PadStart::Pause: if (!launching()) { open_pause(); fe.pad_prompts = true; } break;   /* (LOADING: nothing) */
        case PlayerSlots::PadStart::Joined: pointer(); break;
        default: break;
        }
      }
    }
  }
  /* the raw mice's presses, each with its device: the prompt of PLAYER 1 / 2 KEYS takes them
   * (issue #77); otherwise they are let go */
  for (const RawMice::Press &p : guns.mice.take_presses())
    if (fe.active() && bind_listening()) bind_take_mouse(p.button, p.device);
  menu_stick();
  menu_actions();
}

GunInputs::Area SdlFront::aim_area() const
{
  GunInputs::Area a;
  SDL_GetWindowSize(win.window, &a.lw, &a.lh);
  win.output_size(a.ww, a.wh);
  a.r = win.screen();
  a.side = float(win.wide()) / float(W);         /* the wide picture's sides, in screen widths */
  return a;
}

void SdlFront::inputs(Model2Board &b)
{
  bool coin[2] = {false, false}, start_button[2] = {false, false};
  /* a credit, and start a moment later (PLAY, the gamepad's Start) */
  slots.credits(vc2::takes_credits(), coin, start_button);
  if (fe.active()) { guns.still(b); return; }    /* the menu has the keys and the pointer */
  if (guns.read(b, slots, aim_area(), win.window, menu, coin, start_button)) pointer();
  if (launching()) b.in0 |= Model2Board::TEST | Model2Board::SERVICE;   /* LOADING: not the game's test menu (pressed low) */
}

void SdlFront::play(std::vector<int16_t> &samples, bool turbo)
{
  music.update(menu && fe.active() && !fe.over_game() && !fe.splash(),      /* the main menu's tune over the attract's sound */
               gain * music_gain * MENU_MUSIC_MATCH);
  if (audio && !turbo)
  {
    music.mix(samples, hide_attract ? 0.f : gain, limiter);
    chime.mix(samples);                            /* a new achievement's */
    SDL_PutAudioStreamData(audio, samples.data(), int(samples.size() * sizeof(int16_t)));
  }
  else if (audio && (music.level() > 0 || (menu && fe.active() && music.ready())))
  {
    /* the game runs faster than time (the power-on checks behind the menu): only the tune,
     * a tenth of a second ahead */
    const int queued = SDL_GetAudioStreamQueued(audio) / 4, ahead = 4410;
    if (queued < ahead)
    {
      std::vector<int16_t> quiet(size_t(ahead - queued) * 2, 0);
      music.mix(quiet, 0.f, limiter);
      SDL_PutAudioStreamData(audio, quiet.data(), int(quiet.size() * sizeof(int16_t)));
    }
  }
  else if (audio) SDL_ClearAudioStream(audio);
  samples.clear();
}

/* SHOT FLASH off: from the FILE screen to the stage's scene the game flashes the screen white
 * (the gun loaded, as for a shot) and then shows a frame or two of one colour or of the sky alone,
 * a blink at every stage's start. The picture before it (the FILE screen) stays until a second
 * list with polygons in it (the first can come a frame before the scene's picture); a few frames
 * at most, in case the game ever waits there */
bool SdlFront::holds_start(const VideoHost &v, bool fresh)
{
  if (!fresh) return start_held > 0;               /* the pictures between frames as the frame's */
  const bool polys = v.video->polygon_count() != 0;
  const bool hold = v.no_flash && vc2::stage_begins() && (!polys || !start_polys) && start_held < START_HOLD_MAX;
  start_held = hold ? start_held + 1 : 0; start_polys = polys;
  return hold;
}

void SdlFront::game_options(VideoHost &v)
{
  v.video->m_scene_draw = win.use_gpu && scene_test >= SCENE_NEW;   /* SCENE DRAWN on trial */
  static const bool world_sent = getenv("VC2_WORLD_SENT") != nullptr;   /* (tests: the world's pieces sent by the game, as the usual path) */
  rt_world_host = rt_world_map && v.video->m_scene_draw && !world_sent;   /* WORLD MAP: the sides' scenery drawn by the renderer itself */
  v.video->m_close_cracks = scene_test == SCENE_USUAL;
  static const bool weld_off = getenv("VC2_WORLD_WELD_OFF") != nullptr;   /* (tests) */
  v.video->m_weld_world = rt_world_host && !weld_off;   /* SEAMS with the world's pieces joined once */
  static const bool with_polygons = getenv("VC2_SCENE_POLYGONS") != nullptr;   /* (tests: the board's path's polygons made all the same) */
  v.video->m_scene_only = rt_world_host && !with_polygons && !v.hud_dump;   /* (the HUD's dump reads the polygons' colours) */
  v.no_flash = !fe.settings.cur().shot_flash;     /* SHOT FLASH */
  v.video->m_sun.on = sun;                       /* SUN, for the lists from now on */
  v.video->m_steady_light = !fe.settings.running && !check.on;   /* STEADY LIGHT: PC EDITION's */
  v.video->m_seen_inside = !fe.settings.running && !check.on;    /* SEEN INSIDE: PC EDITION's */
  static const bool between_test = getenv("VC2_SHOT_T") != nullptr;   /* (tests: --gpu-check's pictures between two lists) */
  v.video->m_steady_cockpit = !check.on || between_test;   /* STEADY COCKPIT: both editions */
  v.video->m_heli_front = !check.on;             /* HELICOPTER IN FRONT: both editions, as REAL DEPTH */
}

void SdlFront::prepare(VideoHost &v, Model2Board &b, bool fresh)
{
  const VkRenderer &vk = win.vk;                   /* (only what the settings put there: the painter may be drawing) */
  Picture &p = pic;
  const bool sights = fe.settings.crosshair && !fe.active();
  /* players whose sight is their own picture, drawn by the GPU over the picture (not in the HUD) */
  const unsigned own_sights = (vk.sight_ok[0] ? 1u : 0u) | (vk.sight_ok[1] ? 2u : 0u);
  p.backdrop = backdrop_mode();
  /* The game out of sight behind it: its planes, its 3D and its HUD are not made for this
   * picture (the menu at launch is drawn while the power-on checks run behind it, and they
   * took most of its time), and the first picture that shows the game makes them again */
  p.unseen = p.backdrop >= 0;
  p.hold_start = holds_start(v, fresh);
  /* (a wider picture than the back planes were made for, ASPECT changed in the pause menu: again) */
  const bool compose = !p.unseen && !p.hold_start && (fresh || planes_stale || win.wide() > v.back_side);
  if (fresh && p.unseen) planes_stale = true;
  if (compose) planes_stale = false;
  if (compose) v.back_side = win.wide();           /* the back planes as wide as the picture */
  v.back_stretch = vc2::stage_with_file();         /* from the FILE screen's first frame */
  p.fx_scene = v.back_stretch;                     /* HDR LIGHTING, BLOOM: in a stage, not on the title, the menus or the attract's screens */
  v.back_smooth = !check.on && fe.settings.cur().sky;     /* the smooth sky (PC EDITION) */
  v.sky_world = !check.on && sky_turn != 0;        /* SKY TURN: both experiences, always */
  v.sky_open = interp_on;                          /* (with pictures between frames: the sky for the more open view) */
  const bool hd = !hd_pack.empty() && fe.settings.cur().hd_hud;      /* HD HUD */
  v.hud = hd ? &hd_pack : nullptr;
  if (compose) v.compose(false);                   /* 2D planes and packed texture RAM */
  p.sky_squeeze = v.back_squeeze;
  p.sky_wide = v.back_wide;
  v.video->m_hud_pack = hd ? &hd_pack : nullptr;
  v.video->m_sun_shadows = vk.sun_shadows;         /* SUN SHADOWS */
  if (hd && compose) hd_pack.begin_textures(v.tex0.data(), v.tex1.data());
  t_prepared = SDL_GetPerformanceCounter();
  p.r = win.picture();
  p.want = check.on ? 1 : scale_3d ? scale_3d : std::clamp((p.r.h + H - 1) / H, 1, 8);
  p.wide = win.wide();
  SDL_GetWindowSizeInPixels(win.window, &p.ww, &p.wh);
  v.video->m_wide = p.wide;                        /* for the lists from now on, and this picture's width */
  v.video->m_hud_texture = 0x1800; v.video->m_hud_shift = win.hud_shift();   /* the revolver */
  if (compose)
  {
    hud_ref_ok = hd && v.front_ref.size() == v.front.size();
    if (hud_ref_ok) hud_ref.resize(hud.size());
    wide_hud::spread(v.front.data(), hud.data(), win.hud_shift(), v.flash, hud_ref_ok ? v.front_ref.data() : nullptr, hud_ref_ok ? hud_ref.data() : nullptr);
    if (sights && hud_ref_ok) hud_before = hud;
    if (sights) guns.draw_sights(hud.data() + wide_hud::MARGIN, wide_hud::WIDTH, win.wide(), own_sights);
    /* SCENE DRAWN on trial: its mark, one square (as always, like for like), two (the new way) or
     * three (the new way, the wide screen's sides from the world map) */
    if (fe.show_debug)
      for (int k = 0; k < scene_test; k++)
        for (int y = 6; y < 14; y++)
          for (int x = 0; x < 8; x++) hud[size_t(y) * wide_hud::WIDTH + size_t(wide_hud::MARGIN - win.wide() + 6 + k * 12 + x)] = scene_test >= SCENE_NEW ? 0xff30e060u : 0xffe0c030u;
    if (sights && hud_ref_ok)                      /* the sights over the HUD's pictures */
      for (size_t i = 0; i < hud.size(); i++) if (hud[i] != hud_before[i]) hud_ref[i] = 0;
  }
  p.hud_on = hud_ref_ok;
  if (shot_every && shot_file.empty() && b.frames >= shot_frame)
  {
    char name[512];
    snprintf(name, sizeof name, shot_pattern.c_str(), (unsigned long long)b.frames);
    shot_file = name;
  }
  {                                                /* the crosshair pictures, where the guns aim now (window pixels) */
    const SDL_Rect s = win.screen();
    for (int i = 0; i < 2; i++)
    {
      const GunInputs::Sight &g = guns.sight[i];
      p.sight_at[i] = {sights && (own_sights >> i & 1) && g.shown, int(std::lround(float(s.x) + g.x * float(s.w))),
                       int(std::lround(float(s.y) + g.y * float(s.h)))};
    }
  }
}

bool SdlFront::stage(VideoHost &v, Model2Board &b, const Picture &p, float t)
{
  VkRenderer &vk = win.vk;
  vk.backdrop_mode = p.backdrop;
  vk.fx_scene = p.fx_scene;
  vk.sky_squeeze = p.sky_squeeze;
  vk.sky_wide = p.sky_wide;
  bool fine = vk.resize(p.want, p.wide);
  const bool new_list = v.parsed != last_parsed || !vk.have_3d;   /* a new list since the last 3D picture */
  v.sky_between(t, vk.sky_shift, vk.sky_zoom);     /* SKY TURN between frames, as the 3D */
  if (fine && !p.unseen && !p.hold_start && (new_list || t != drawn_t))
  {
    fine = vk.draw_3d(*v.video, v.tex0.data(), v.tex1.data(), v.luma.data(), t, !new_list);
    if (fine && check.on && v.parsed != last_parsed) check.compare(vk, v, b);
    last_parsed = v.parsed; drawn_t = t;
  }
  for (int i = 0; i < 2; i++) vk.sight_at[i] = p.sight_at[i];
  vk.backdrop_time = float(double(SDL_GetTicks()) / 1000.0);
  vk.hud_on = p.hud_on; vk.hud_ref = hud_ref.data(); vk.hud_palette = v.pens;
  return fine;
}

bool SdlFront::show(VideoHost &v, Model2Board &b, bool fresh, uint64_t t_in)
{
  park();                                          /* this picture is this thread's */
  if (fresh) fit_cursor();
  uint64_t t_drawn;
  game_options(v);
  if (win.use_gpu)
  {
    prepare(v, b, fresh);
    t_drawn = t_prepared;
    bool fine = stage(v, b, pic, interp_on ? interp_t : 1.f);
    const bool shot = !shot_file.empty() && b.frames >= shot_frame;    /* the window as it is about to be shown */
    fine = fine && win.vk.present(v.back.data(), hud.data(), pic.r.x, pic.r.y, pic.r.w, pic.r.h, shot ? &shot_file : nullptr);
    if (shot) { shot_file.clear(); shot_frame += shot_every; }
    if (!fine) { printf("Vulkan stopped working\n"); quit = true; return false; }
    pictures++;
  }
  else
  {
    const bool sights = fe.settings.crosshair && !fe.active();
    const bool hold_start = holds_start(v, fresh);
    if (fresh && !hold_start) { v.compose(); if (sights) guns.draw_sights(v.frame.data(), W); }
    if (!shot_file.empty() && b.frames >= shot_frame)               /* the F9 picture (the GPU's comes from present()) */
    {
      files::write_ppm(shot_file, W, H, [&](int x, int y) { return v.frame[size_t(y) * W + x]; });
      shot_file.clear();
    }
    t_drawn = SDL_GetPerformanceCounter();
    win.present_cpu(v.frame.data(), !hide_attract && !debug_jump::busy(), overlay_shown, backdrop_mode());
  }
  t_draw += t_drawn - t_in;
  shown++;
  t_show += SDL_GetPerformanceCounter() - t_drawn;
  return true;
}

/* ---- the painter ---- */

void SdlFront::Paints::add(const Paints &o)
{
  pictures += o.pictures; late += o.late; late_else += o.late_else;
  for (int i = 0; i < PARTS; i++) { late_by[i] += o.late_by[i]; sum[i] += o.sum[i]; worst[i] = std::max(worst[i], o.worst[i]); }
  held += o.held; held_sum += o.held_sum; held_worst = std::max(held_worst, o.held_worst);
}

void SdlFront::hold_frame()
{
  if (live.load() && !frame_held) { frame_mutex.lock(); frame_held = true; held_from = SDL_GetPerformanceCounter(); }
}

void SdlFront::release_frame()
{
  if (!frame_held) return;
  frame_held = false;
  frame_mutex.unlock();
  const uint64_t took = SDL_GetPerformanceCounter() - held_from;
  std::lock_guard<std::mutex> lock(paints_mutex);
  paints_second.held++; paints_second.held_sum += took; paints_second.held_worst = std::max(paints_second.held_worst, took);
}

void SdlFront::park()
{
  release_frame();                                 /* (the painter may be waiting for it with the renderer in hand) */
  if (!painter.joinable()) return;
  { std::lock_guard<std::mutex> w(wake_mutex); live = false; }
  std::lock_guard<std::mutex> renderer(vk_mutex);  /* its picture ends */
  { std::lock_guard<std::mutex> w(wake_mutex); need_sync = false; }
  parks++;
}

void SdlFront::end_painter()
{
  if (!painter.joinable()) return;
  park();
  { std::lock_guard<std::mutex> w(wake_mutex); painter_quit = true; }
  wake.notify_all();
  painter.join();
}

void SdlFront::publish(VideoHost &v, Model2Board &b, double period, double refresh, bool lockstep)
{
  /* (frame_mutex is this thread's since the vblank, or the painter is parked) */
  const uint64_t now = SDL_GetPerformanceCounter();
  const uint64_t tick = pacer.next_tick ? pacer.next_tick : now;
  const double freq = double(SDL_GetPerformanceFrequency());
  const double late = std::clamp(double(int64_t(now - tick)), 0.0, period);
  /* (eased: a frame that took long does not move the others' pictures) */
  if (!live.load() || pub_lag <= 0.0) pub_lag = late;
  else pub_lag += std::clamp(0.1 * (late - pub_lag), -0.00025 * freq, 0.0005 * freq);
  pub_tick = tick; pub_period = period;
  const uint64_t serial = ++pub_serial;
  published = serial; one_each = lockstep;
  refresh_now = refresh;
  window_w = pic.ww; window_h = pic.wh;
  painter_video = &v; painter_board = &b;
  release_frame();
  if (!painter.joinable()) painter = std::thread([this] { paint(); });
  if (!live.load())
  {
    { std::lock_guard<std::mutex> w(wake_mutex); live = true; }
    wake.notify_one();
  }
  /* tests: a picture of every frame before the game goes on, as show() gives */
  while (lockstep && painted_serial.load() != serial && !need_sync.load() && !painter_failed.load()) SDL_Delay(1);
}

void SdlFront::paint()
{
  VkRenderer &vk = win.vk;
  const double freq = double(SDL_GetPerformanceFrequency());
  /* the monitor's clock as acquire() shows it: when each picture began, evened out */
  double clock = 0.0, step = 0.0;
  uint64_t last = 0, due = 0, seen_parks = ~0ull, shot_done = 0, staged = 0;
  uint64_t before[Paints::PARTS] = {0, 0, 0, 0};   /* what the picture before took, but the GPU */
  int odd = 0, quick = 0;
  bool own_pace = false;                           /* VSYNC that does not make acquire() wait */
  for (;;)
  {
    {
      std::unique_lock<std::mutex> w(wake_mutex);
      wake.wait(w, [this] { return painter_quit.load() || (live.load() && !need_sync.load()); });
      if (painter_quit.load()) return;
    }
    /* (tests: one picture of each frame, as show() gives: what a picture leaves for the next,
     * HDR LIGHTING's exposure, is then the same) */
    if (one_each.load() && painted_serial.load() == published.load()) { SDL_Delay(1); continue; }
    std::lock_guard<std::mutex> renderer(vk_mutex);
    if (!live.load() || need_sync.load()) continue;
    const double nominal = freq / refresh_now.load();
    if (parks.load() != seen_parks) { seen_parks = parks.load(); last = due = 0; quick = 0; own_pace = false; staged = 0; }
    /* without VSYNC nothing waits for the monitor: a picture every refresh by the clock */
    if (!vk.vsync || own_pace)
    {
      uint64_t now = SDL_GetPerformanceCounter();
      due = due && now < due + uint64_t(nominal) ? due + uint64_t(nominal) : now;
      if (now < due) SDL_DelayPrecise(uint64_t(double(due - now) * 1e9 / freq));
    }
    const int got = vk.acquire(false, window_w.load(), window_h.load());
    if (got <= 0)
    {
      if (!got) painter_failed = true;
      std::lock_guard<std::mutex> w(wake_mutex);
      need_sync = true;
      continue;
    }
    const uint64_t at = SDL_GetPerformanceCounter();
    if (!last) { clock = double(at); step = nominal; odd = 0; }
    else
    {
      const double dt = double(at - last), off = double(at) - (clock + step);
      if (std::fabs(off) > step) clock = double(at); else clock += step + 0.1 * off;
      if (dt > 0.6 * step && dt < 1.6 * step) { step += 0.05 * (dt - step); odd = 0; }
      else if (++odd >= 4) { step = std::clamp(dt, 0.25 * nominal, 8.0 * nominal); odd = 0; }
      quick = dt < 0.5 * nominal ? quick + 1 : 0;
      if (vk.vsync && quick >= 8) own_pace = true;
      const bool late = dt > 1.5 * nominal;
      if (late) painted_late++;
      painted_ticks += at - last;
      before[Paints::GPU] = vk.waited_gpu;
      std::lock_guard<std::mutex> lock(paints_mutex);
      Paints &n = paints_second;
      n.pictures++;
      for (int i = 0; i < Paints::PARTS; i++) { n.sum[i] += before[i]; n.worst[i] = std::max(n.worst[i], before[i]); }
      if (late)
      {
        n.late++;
        if (double(before[0] + before[1] + before[2] + before[3]) < 0.5 * nominal) n.late_else++;
        else n.late_by[std::max_element(before, before + Paints::PARTS) - before]++;
      }
    }
    last = at;
    Picture p;
    uint64_t serial;
    bool fine;
    {
      std::lock_guard<std::mutex> frame(frame_mutex);
      const uint64_t got_frame = SDL_GetPerformanceCounter();
      before[Paints::LOCK] = got_frame - at;
      p = pic;
      serial = pub_serial;
      const float t = p.fixed_t >= 0.f ? p.fixed_t : float(std::clamp((clock - pub_lag - double(pub_tick)) / pub_period, 0.0, 1.0));
      fine = stage(*painter_video, *painter_board, p, t);
      /* (the planes are the same for every picture of a game frame) */
      if (fine && serial != staged) { vk.stage_planes(painter_video->back.data(), hud.data()); staged = serial; }
      before[Paints::DRAW] = SDL_GetPerformanceCounter() - got_frame;
    }
    const bool shot = !p.shot.empty() && p.shot_serial != shot_done;
    const uint64_t send_from = SDL_GetPerformanceCounter();
    fine = fine && vk.finish(p.r.x, p.r.y, p.r.w, p.r.h, shot ? &p.shot : nullptr);
    before[Paints::SEND] = SDL_GetPerformanceCounter() - send_from;
    before[Paints::SEND] -= std::min(before[Paints::SEND], vk.presenting);
    if (!fine)
    {
      painter_failed = true;
      std::lock_guard<std::mutex> w(wake_mutex);
      need_sync = true;
      continue;
    }
    if (shot) { shot_done = p.shot_serial; shots_taken = p.shot_serial; }
    pictures++; painted++;
    painted_serial = serial;
  }
}

void SdlFront::pause(VideoHost &v, Model2Board &b)
{
  if (audio) SDL_ClearAudioStream(audio);
  gun_outputs::live().quiet();                     /* GUN OUTPUTS: no recoil or rumble left on in the menu */
  guns.mice.join_allowed = false;                  /* a gun's click in the menu is no player 2 joining */
  bool fresh = true;
  uint64_t next = SDL_GetPerformanceCounter();
  for (int idle = 0; fe.over_game() && !quit;)
  {
    achievements();
    const bool changed = menu_draw();
    if (changed || fresh || toast_from >= 0 || ++idle >= 12)   /* and now and then, should the window need it (an achievement's notice moving: always) */
    {
      if (!show(v, b, fresh, SDL_GetPerformanceCounter())) return;
      fresh = false; idle = 0;
    }
    wait_refresh(next);                            /* the entries moving at the monitor's rate, as the main menu's */
    events();
    gun_outputs::live().quiet();                   /* (and a program that connects now welcomed) */
    outputs_note();
  }
  guns.input_tick = 0;
}

void SdlFront::restarted()
{
  park();
  quit = restart = false;
  guns.hold_fire = false;
  slots.reset();
  starting = 0; hide_attract = false; attract_frames = 0;
  checks_done = false; started_at = SDL_GetPerformanceCounter(); play_at = 0;
  last_parsed = ~0ull; pacer.next_tick = 0; guns.input_tick = 0;
  if (audio) SDL_ClearAudioStream(audio);
  if (!menu) return;
  fe.settings.running = fe.settings.experience;
  apply_settings();
  if (!fe.settings.running) fe.open(Frontend::Screen::Main);
  else if (fe.active()) fe.close();
  pointer();
}

bool SdlFront::menu_alone(const Model2Board &) const
{
  /* not while the game could not take PLAY's credit yet (its power-on checks, after a GAME
   * OVER): it runs on unseen until it can (getting_ready), so PLAY starts at once */
  return menu && !fe.settings.running && hide_attract && fe.active() && !fe.over_game() &&
         !slots.asked() && starting == 0 && !quit && vc2::takes_credits();
}

bool SdlFront::getting_ready(const Model2Board &b) const
{
  if (!menu) return false;
  if (debug_jump::busy()) return !fe.active();     /* DEBUG on its way to the wave: at full speed, unseen */
  /* the power-on checks (state 0, until frame 685 or so) behind the logo or the main menu, or
   * with PLAY already chosen; they end where the game takes a credit */
  if (b.frames < BOOT_FRAMES && !vc2::takes_credits()) return fe.active() || slots.play_asked || fe.settings.running;
  if (fe.settings.running || !hide_attract || fe.over_game()) return false;
  /* PC EDITION, the game unseen: a GAME OVER's blank behind the main menu; after PLAY (LOADING)
   * the credit and start until the game begins */
  return fe.active() ? !vc2::takes_credits() : slots.asked() || starting > 0;
}

void SdlFront::hold(VideoHost &v, Model2Board &b)
{
  uint64_t next = SDL_GetPerformanceCounter();
  std::vector<int16_t> none;
  while (menu_alone(b))
  {
    achievements();
    menu_draw();
    if (!show(v, b, false, SDL_GetPerformanceCounter())) return;
    play(none, true);                              /* the tune alone */
    wait_refresh(next);
    events();
  }
  guns.input_tick = 0; pacer.next_tick = 0;
}

void SdlFront::wait_refresh(uint64_t &next)
{
  const uint64_t freq = SDL_GetPerformanceFrequency();
  next += uint64_t(double(freq) / FramePacer::refresh_hz(win.window));
  uint64_t now = SDL_GetPerformanceCounter();
  if (now > next + freq / 10) next = now;         /* late: no catching up */
  while (now < next)
  {
    const uint64_t left_ms = (next - now) * 1000 / freq;
    if (left_ms > 1) SDL_Delay(uint32_t(left_ms - 1)); else SDL_DelayPrecise(50000);
    now = SDL_GetPerformanceCounter();
  }
}

void SdlFront::watch_attract(Model2Board &b)
{
  if (!menu || fe.settings.running) { hide_attract = false; return; }
  /* A game also goes through the attract's states for a few frames on its way to a stage, its
   * players in: the attract is those states with nobody playing for a third of a second (a game
   * over), and the main menu comes back only then, not after a stage. Nor in the ending: the game
   * also clears its players there, for the staff roll and their rank (issue #72) */
  attract_frames = vc2::in_attract() && !vc2::anyone_playing() && !vc2::in_ending() ? attract_frames + 1 : 0;
  hide_attract = (b.frames < BOOT_FRAMES && !vc2::anyone_playing()) || attract_frames >= 20 || (hide_attract && attract_frames > 0);
  if (!checks_done && vc2::takes_credits())
  {
    checks_done = true;
    printf("power-on checks over at frame %llu, %.1f s after the start\n", (unsigned long long)b.frames,
           double(SDL_GetPerformanceCounter() - started_at) / double(SDL_GetPerformanceFrequency()));
  }
  if (!hide_attract)
  {
    if (play_at && vc2::anyone_playing())
      printf("PLAY: the game began %.1f s after it (frame %llu)\n",
             double(SDL_GetPerformanceCounter() - play_at) / double(SDL_GetPerformanceFrequency()), (unsigned long long)b.frames);
    play_at = 0; starting = 0; return;
  }
  if (slots.asked()) starting = std::max(starting, 1);
  else if (starting > 0 && ++starting > 600) starting = 0;     /* ten seconds and still no game: given up */
  if (!fe.active() && starting == 0)              /* a game over: the menu, and the pads shared again */
  { fe.open(Frontend::Screen::Main); slots.share(); pointer(); }
}

void SdlFront::frame(VideoHost &v, Model2Board &b, std::vector<int16_t> &samples)
{
  /* (whatever way out: the frame is the painter's again, and no painter when the game stops) */
  struct Leave { SdlFront &f; ~Leave() { f.release_frame(); if (f.quit) f.park(); } } leave{*this};
  if (!v.before_frame) v.before_frame = [this] { hold_frame(); };
  if (!guns.pad_script.empty()) guns.press_test_pads(b.frames);
  uint64_t t_in = SDL_GetPerformanceCounter();
  const uint64_t was_out = t_out, game_took = t_out ? t_in - t_out : 0;
  if (t_out) t_game += game_took;
  const int queued = audio ? SDL_GetAudioStreamQueued(audio) : -1;     /* sound still to play, for SLOW FRAMES */
  bool held = false;                               /* the menu over the game, or the game held behind it */
  events();
  if (fe.over_game() && !quit) { pause(v, b); samples.clear(); t_in = SDL_GetPerformanceCounter(); held = true; }
  if (quit) return;
  watch_attract(b);
  outputs_note();
  achievements();
  if (menu_alone(b)) { hold(v, b); samples.clear(); t_in = SDL_GetPerformanceCounter(); held = true; if (quit) return; }
  inputs(b);
  if (snap_key)                                    /* F9: the film around this frame, and the window's picture of it */
  {
    snap_key = false;
    const std::string name = v.snap(b);
    if (!name.empty()) { shot_file = name + ".ppm"; shot_frame = b.frames; snap_note_until = b.frames + 3 * 58; }
  }
  /* the power-on checks, or a GAME OVER's blank, behind the main menu: at full speed */
  const bool booting = getting_ready(b);
  const bool turbo = unthrottled || booting || (!fe.active() && SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_TAB]);
  const uint64_t freq = SDL_GetPerformanceFrequency();
  const double refresh = FramePacer::refresh_hz(win.window);
  /* MOTION SMOOTH: while the game waits for its next frame, the 3D between its last two
   * lists at the monitor's rate (the picture one game frame behind) */
  const bool attract = vc2::in_attract();
  interp_on = win.use_gpu && fe.settings.smooth_motion() && !attract && !turbo && !check.on && shot_pattern.empty() && shot_file.empty();
  const double period = double(freq) / FRAME_HZ;
  if (v.parsed != list_parsed) { list_parsed = v.parsed; list_at = t_in; }
  auto t_at = [&](uint64_t now) { return float(std::clamp(double(now - list_at) / period, 0.0, 1.0)); };
  interp_t = t_at(t_in);
  /* tests: VC2_SHOT_T=T draws every picture T of the way from the previous list (window shots) */
  static const char *const shot_t = getenv("VC2_SHOT_T");
  if (shot_t && win.use_gpu) { interp_on = true; interp_t = float(atof(shot_t)); }
  /* At full speed (the power-on checks behind the main menu, LOADING, Tab) a picture at the
   * monitor's rate, so the menu and LOADING go on moving smoothly, and the game's frames in
   * between. With VSYNC a picture waits for the monitor: the time is counted from when it was
   * shown, and the next one is due a little before the next refresh (TURBO_SHARE of it for the
   * game), else the waits took all the time and held the game to the monitor's rate. A picture
   * that takes longer than that (a slow GPU) gets as much time of game after it.
   * With the menu up (not LOADING, not Tab) the menu comes first instead: the next picture is due
   * so that it is ready before the next refresh (its own work, without its waits, and
   * MENU_MARGIN), and a game frame is begun only if it ends by then; one at least a picture */
  const double refresh_ticks = double(freq) / refresh;
  if (game_took) game_avg = game_avg > 0 ? game_avg * 0.8 + double(game_took) * 0.2 : double(game_took);
  const bool menu_first = turbo && !unthrottled && fe.active();
  const bool due = !turbo || unthrottled ||
                   (menu_first ? double(t_in - last_show) + game_avg >= refresh_ticks * (1.0 - MENU_MARGIN) - picture_avg
                               : t_in - last_show >= std::max(uint64_t(refresh_ticks * TURBO_SHARE), show_took));
  /* more than a game frame behind time (pacer.next_tick: when this frame was due to begin): no
   * picture this time (not while an F9 picture or the tests' are being taken) */
  const bool skip = !turbo && !held && pacer.next_tick && t_in > pacer.next_tick + uint64_t(period) && skipped_in_row < SKIP_MAX &&
                    shot_file.empty() && shot_pattern.empty() && !check.on;
  skipped_in_row = skip ? skipped_in_row + 1 : 0;
  skipped += skip;
  /* MOTION SMOOTH in a game, nothing of the menu on screen: the pictures are the painter's, at
   * the monitor's rate. VC2_PICTURES=sync: never (to compare); =thread, for the tests: whenever
   * the game is seen, a replay too, and a picture of every frame before the game goes on */
  static const char *const pictures_mode = getenv("VC2_PICTURES");
  static const bool never_painter = pictures_mode && !strcmp(pictures_mode, "sync");
  static const bool test_painter = pictures_mode && !strcmp(pictures_mode, "thread");
  if (painter_failed.load()) { park(); printf("Vulkan stopped working\n"); quit = true; return; }
  if (need_sync.load()) sync_until_ready = true;
  const bool seen_alone = win.use_gpu && !fe.active() && !overlay_shown && !loading() && backdrop_mode() < 0 && !check.on;
  bool threaded = seen_alone && !never_painter && !sync_until_ready &&
                  (test_painter ? !turbo : interp_on && !shot_t && !replaying);
  const uint64_t pictures_before = pictures.load();
  uint64_t picture_took = 0;
  /* SYNC TO MONITOR: each game frame is one picture (no MOTION SMOOTH), and its wait for the
   * monitor is the game's clock while the monitor runs at about the game's rate (refresh_pace.h) */
  const bool sync_asked = fe.settings.sync_monitor && fe.settings.vsync && win.use_gpu;
  if (!sync_asked) refresh_pace = {};              /* (asked for again: another try) */
  const bool sync_can = sync_asked && !turbo && !held && !threaded && !interp_on && !fe.active() && !check.on && !replaying &&
                        win.vk.swap_ready() && !(SDL_GetWindowFlags(win.window) & SDL_WINDOW_MINIMIZED);
  if (threaded)
  {
    last_show = t_in;
    fit_cursor();
    game_options(v);
    prepare(v, b, !skip);
    pic.fixed_t = shot_t ? interp_t : interp_on ? -1.f : 1.f;
    const bool shot = test_painter && !shot_file.empty() && b.frames >= shot_frame;
    if (shot) { pic.shot = shot_file; pic.shot_serial++; }
    const uint64_t wanted = pic.shot_serial;
    t_draw += SDL_GetPerformanceCounter() - t_in; handed++;
    publish(v, b, period, refresh, test_painter);
    while (shot && shots_taken.load() != wanted && !need_sync.load() && !painter_failed.load()) SDL_Delay(1);
    if (shot && shots_taken.load() == wanted) { shot_file.clear(); shot_frame += shot_every; }
    picture_took = SDL_GetPerformanceCounter() - t_in;
    /* the swapchain is this thread's to make: this frame's picture with it, here */
    if (need_sync.load()) { sync_until_ready = true; threaded = false; }
  }
  if (!threaded) park();
  if (!threaded && !skip && due)
  {
    last_show = t_in;
    menu_draw();
    if (!show(v, b, true, t_in)) return;
    if (sync_until_ready && win.use_gpu && win.vk.swap_ready()) sync_until_ready = false;
    picture_took = SDL_GetPerformanceCounter() - t_in;
    const double was = by_refresh;
    by_refresh = refresh_pace.step(double(SDL_GetPerformanceCounter()) / double(freq), sync_asked, sync_can, refresh, FRAME_HZ);
    if (sync_can && (was > 0) != (by_refresh > 0)) printf("SYNC TO MONITOR: %s (%.3f Hz)\n", by_refresh > 0 ? "on" : "off", refresh_pace.sync.rate());
    if (turbo && !unthrottled)
    {
      const uint64_t now = SDL_GetPerformanceCounter(), waited = win.use_gpu ? win.vk.waited : 0;
      show_took = now - last_show;
      const double work = double(show_took > waited ? show_took - waited : 0);
      picture_avg = picture_avg > 0 ? picture_avg * 0.8 + work * 0.2 : work;
      last_show = now;
    }
    next_between = SDL_GetPerformanceCounter() + uint64_t(double(freq) / refresh * 0.95);
  }
  if (!sync_can) by_refresh = 0;
  play(samples, turbo);
  between_ticks = between_count = 0;
  /* waiting: a picture between the lists whenever the monitor is ready for one (VSYNC waits
   * in show(); otherwise at its refresh rate), else a millisecond's rest */
  auto rest = [&]() {
    const uint64_t now = SDL_GetPerformanceCounter();
    if (threaded || !interp_on || shot_t || now < next_between) { SDL_Delay(1); return; }
    interp_t = t_at(now);
    show(v, b, false, now);
    between_shown++; between_polys += v.video->interpolated;
    between_ticks += SDL_GetPerformanceCounter() - now; between_count++;
    next_between = std::max(next_between + uint64_t(double(freq) / refresh), SDL_GetPerformanceCounter() + uint64_t(double(freq) / refresh * 0.5));
  };
  pacer.wait(audio, turbo, interp_on && !threaded, period, by_refresh, rest);
  if (threaded) between_count = pictures.load() - pictures_before;
  if (double fps; pacer.count(fps) && !replaying)
  {
    /* the pictures shown a second, and the game's own frames when MOTION SMOOTH shows more */
    const uint64_t now = SDL_GetPerformanceCounter(), count = pictures.load();
    const double shown_fps = title_tick && now > title_tick ? double(count - title_pictures) * double(freq) / double(now - title_tick) : fps;
    title_tick = now; title_pictures = count;
    char title[160];
    if (win.use_gpu && shown_fps > fps + 1.0)
      snprintf(title, sizeof title, "Virtua Cop 2 - %.1f fps (game %.1f) - 3D %dx%d", shown_fps, fps, W * pic.want, H * pic.want);
    else if (win.use_gpu) snprintf(title, sizeof title, "Virtua Cop 2 - %.1f fps - 3D %dx%d", fps, W * pic.want, H * pic.want);
    else snprintf(title, sizeof title, "Virtua Cop 2 - %.1f fps - CPU", fps);
    if (b.frames < snap_note_until)
      snprintf(title + strlen(title), sizeof title - strlen(title), " - snapshot %s", v.recorder && v.recorder->recording() ? "being taken" : "saved in out/snap");
    SDL_SetWindowTitle(win.window, title);
    note_pictures(b, shown_fps, refresh);
  }
  frames++;
  t_out = SDL_GetPerformanceCounter();
  if (!turbo && !held && was_out && double(t_out - was_out) > period * SLOW_AT)
    note_slow(b, t_out - was_out, game_took, picture_took, queued, skip);
}

void SdlFront::note_slow(const Model2Board &b, uint64_t wall, uint64_t game, uint64_t picture, int queued, bool skip)
{
  if (slow_lines >= 5000) return;
  if (!slow_log)
  {
    std::error_code ec;
    std::filesystem::create_directories("out", ec);
    if (!(slow_log = fopen("out/slow_frames.log", "w"))) { slow_lines = 5000; return; }
    const time_t now = time(nullptr);
    char when[32];
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&now));
    fprintf(slow_log, "Virtua Cop 2: game frames that took more than %.1f times their %.1f ms (this run, from %s)\n"
                      "game: the CPUs and the sound boards; picture: drawing and showing it; between: MOTION SMOOTH's\n"
                      "pictures; sound: what was still queued for the sound card when the frame began (0: a gap heard)\n\n",
            SLOW_AT, 1000.0 / FRAME_HZ, when);
  }
  const double ms = 1000.0 / double(SDL_GetPerformanceFrequency());
  const time_t now = time(nullptr);
  char when[16];
  strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
  const uint64_t f9 = snap_note_until >= 3 * 58 ? snap_note_until - 3 * 58 : 0;
  fprintf(slow_log, "%s frame %llu: %.1f ms (game %.1f, picture %.1f, between %.1f x%llu, sound %d ms)%s%s\n", when,
          (unsigned long long)b.frames, wall * ms, game * ms, picture * ms, between_ticks * ms, (unsigned long long)between_count,
          queued < 0 ? -1 : int(int64_t(queued) * 1000 / (44100 * 4)), skip ? " picture skipped" : "",
          snap_note_until && b.frames >= f9 && b.frames <= f9 + 32 ? " (F9 snapshot)" : "");
  fflush(slow_log);
  slow_lines++;
}

void SdlFront::report_pictures(FILE *to, const Paints &p, double ms) const
{
  const double n = double(std::max<uint64_t>(p.pictures, 1)), h = double(std::max<uint64_t>(p.held, 1));
  fprintf(to, "%llu late: %llu waiting for the frame, %llu drawing, %llu sending, %llu GPU, %llu none of them | ms, average and longest: wait %.2f %.1f, drawing %.2f %.1f, sending %.2f %.1f, GPU %.2f %.1f | game held the frame %.2f %.1f\n",
          (unsigned long long)p.late, (unsigned long long)p.late_by[Paints::LOCK], (unsigned long long)p.late_by[Paints::DRAW],
          (unsigned long long)p.late_by[Paints::SEND], (unsigned long long)p.late_by[Paints::GPU], (unsigned long long)p.late_else,
          double(p.sum[Paints::LOCK]) * ms / n, double(p.worst[Paints::LOCK]) * ms, double(p.sum[Paints::DRAW]) * ms / n, double(p.worst[Paints::DRAW]) * ms,
          double(p.sum[Paints::SEND]) * ms / n, double(p.worst[Paints::SEND]) * ms, double(p.sum[Paints::GPU]) * ms / n, double(p.worst[Paints::GPU]) * ms,
          double(p.held_sum) * ms / h, double(p.held_worst) * ms);
}

bool SdlFront::open_pictures_log()
{
  if (pictures_log) return true;
  if (pictures_lines >= 3000) return false;
  std::error_code ec;
  std::filesystem::create_directories("out", ec);
  if (!(pictures_log = fopen("out/pictures.log", "w"))) { pictures_lines = 3000; return false; }
  const time_t now = time(nullptr);
  char when[32];
  strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&now));
  fprintf(pictures_log, "Virtua Cop 2: seconds of MOTION SMOOTH with fewer pictures than the monitor shows (this run, from %s)\n"
                        "late: pictures begun more than a refresh and a half after the one before, each put down to what took\n"
                        "longest since then: the wait for the game's thread to let go of the frame, the drawing with the frame\n"
                        "in hand, the sending of the picture's commands, or the GPU still at the picture before (none of them\n"
                        "when all four took less than half a refresh: the driver or the monitor kept the picture)\n\n", when);
  return true;
}

void SdlFront::note_pictures(const Model2Board &b, double shown_fps, double refresh)
{
  Paints second;
  {
    std::lock_guard<std::mutex> lock(paints_mutex);
    second = paints_second;
    paints_second = Paints();
    paints_run.add(second);
  }
  /* a second of the painter's (not one with the menu or a pause in it) short of pictures */
  if (double(second.pictures) < 0.5 * refresh || shown_fps >= 0.97 * refresh || pictures_lines >= 3000) return;
  if (!open_pictures_log()) return;
  const time_t now = time(nullptr);
  char when[16];
  strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
  fprintf(pictures_log, "%s frame %llu: %.1f pictures a second (monitor %.1f), ", when, (unsigned long long)b.frames, shown_fps, refresh);
  report_pictures(pictures_log, second, 1000.0 / double(SDL_GetPerformanceFrequency()));
  fflush(pictures_log);
  pictures_lines++;
}

long SdlFront::replay_next(VideoHost &v, Model2Board &b, long i, long n)
{
  auto title = [&] {
    char t[160];
    snprintf(t, sizeof t, "Virtua Cop 2 - replay - frame %llu (%ld of %ld)%s%s", (unsigned long long)b.frames, i + 1, n,
             b.frames == replay_marked ? " - F9" : "", replay_paused ? " - paused" : "");
    if (replay_paused && replay_t < 1.f) snprintf(t + strlen(t), sizeof t - strlen(t), " - %.2f of the way from the frame before", replay_t);
    SDL_SetWindowTitle(win.window, t);
  };
  title();
  for (float shown_t = -1.f; replay_paused && replay_step == 0 && !quit;)
  {
    if (win.use_gpu && fe.settings.cur().motion) { interp_on = replay_t < 1.f; interp_t = replay_t; }
    if (replay_t != shown_t) { title(); shown_t = replay_t; }
    if (!show(v, b, false, SDL_GetPerformanceCounter())) return -1;
    SDL_Delay(15);
    events();
  }
  if (quit) return -1;
  const long step = replay_step ? replay_step : 1;
  replay_step = 0;
  return ((i + step) % n + n) % n;
}

void SdlFront::stop()
{
  const double ms = 1000.0 / double(SDL_GetPerformanceFrequency());
  end_painter();
  check.report();
  if (painted.load())
  {
    paints_run.add(paints_second);
    open_pictures_log();
    for (FILE *to : {stdout, pictures_log})
    {
      if (!to) continue;
      fprintf(to, "%swindow: %llu pictures by their own thread, %.1f a second, ", to == stdout ? "" : "\nthe whole run: ", (unsigned long long)painted.load(),
              painted_ticks.load() ? double(painted.load()) * 1000.0 / (double(painted_ticks.load()) * ms) : 0.0);
      report_pictures(to, paints_run, ms);
    }
  }
  if (pictures_log) { fclose(pictures_log); pictures_log = nullptr; }
  if (frames && shown)
    printf("window: %llu frames, %llu pictures between them (%llu polygons moved in each); per frame: game %.2f ms, drawing %.2f ms, showing %.2f ms\n", (unsigned long long)frames,
           (unsigned long long)between_shown, (unsigned long long)(between_shown ? between_polys / between_shown : 0), t_game * ms / frames, t_draw * ms / (shown + handed), t_show * ms / shown);
  if (skipped || slow_lines) printf("window: %llu pictures skipped to keep time, %d slow frames in out/slow_frames.log\n", (unsigned long long)skipped, slow_lines);
  if (slow_log) { fclose(slow_log); slow_log = nullptr; }
  guns.close();
  bind_close_joysticks();
  if (audio) SDL_DestroyAudioStream(audio);
  win.close();
  SDL_Quit();
}
