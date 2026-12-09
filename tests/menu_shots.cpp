// Draws the pages of the PC menu (src/ui/frontend.*) to PPM files, with no
// window: over a plain backdrop that stands for the game's picture.
//   menu_shots FONT_DIR RES_DIR OUT_DIR [WIDTH HEIGHT]
#include <cmath>
#include <cstdlib>
#include "frontend.h"
#include "../runtime/bindings.h"
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

static int g_w = 1920, g_h = 1080;
static std::string g_out;

// an achievement's notice over the shot, in its place (toast_motion.h; empty: none)
static std::vector<uint32_t> g_toast;
static toast_motion::Box g_toast_box;

static void shot(Frontend& fe, const char* name) {
    // the entries slide and glide into place: let them finish
    std::vector<uint32_t> over;
    for (int i = 0; i < 40; i++) {
        fe.draw(g_w, g_h, over);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    fe.invalidate();
    fe.draw(g_w, g_h, over);
    if (over.size() != size_t(g_w) * g_h) over.assign(size_t(g_w) * g_h, 0);   // (no menu: only the notice)
    const toast_motion::Box& tb = g_toast_box;
    if (!g_toast.empty())   // premultiplied over premultiplied
        for (int y = 0; y < tb.h; y++)
            for (int x = 0; x < tb.w; x++) {
                const int ox = tb.rest_x + x, oy = tb.rest_y + y;
                if (ox < 0 || oy < 0 || ox >= g_w || oy >= g_h) continue;
                const uint32_t t = g_toast[size_t(y) * tb.w + x], a = t >> 24;
                uint32_t& d = over[size_t(oy) * g_w + ox];
                uint32_t r = 0;
                for (int c = 0; c < 32; c += 8)
                    r |= std::min(255u, ((t >> c) & 255) + ((d >> c) & 255) * (255 - a) / 255) << c;
                d = r;
            }
    std::vector<uint8_t> rgb(size_t(g_w) * g_h * 3);
    static const bool dark = getenv("MENU_SHOTS_DARK") != nullptr;   // a plain dark backdrop instead
    for (int y = 0; y < g_h; y++)
        for (int x = 0; x < g_w; x++) {
            // backdrop: a dull blue to brown gradient with a checker, like a scene behind
            int br = 70 + 60 * x / g_w, bg = 80 + 30 * y / g_h, bb = 110 - 50 * y / g_h;
            if (((x / 64) + (y / 64)) & 1) { br += 14; bg += 14; bb += 14; }
            if (dark) br = 10, bg = 12, bb = 18;
            uint32_t p = over[size_t(y) * g_w + x];
            int a = p >> 24;
            uint8_t* o = &rgb[(size_t(y) * g_w + x) * 3];
            o[0] = uint8_t(std::min(255, int((p >> 16) & 255) + br * (255 - a) / 255));
            o[1] = uint8_t(std::min(255, int((p >> 8) & 255) + bg * (255 - a) / 255));
            o[2] = uint8_t(std::min(255, int(p & 255) + bb * (255 - a) / 255));
        }
    std::string path = g_out + "/" + name + ".ppm";
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path.c_str()); return; }
    fprintf(f, "P6\n%d %d\n255\n", g_w, g_h);
    fwrite(rgb.data(), 1, rgb.size(), f);
    fclose(f);
}

// PLAYER 1 / 2 KEYS' rows from runtime/bindings.h, as the window gives them (SdlFront::key_rows)
static void sync_keys(Frontend& fe) {
    fe.key_rows.clear();
    for (const BindRow& r : bind_rows()) fe.key_rows.push_back({r.label, r.value, r.hint, {r.slot[0], r.slot[1]}, r.fixed});
    fe.key_listen = bind_listening() ? bind_listen_act() : -1;
    fe.key_listen_slot = bind_listen_slot();
    fe.key_listen_text = bind_listen_text();
    fe.key_listen_hint = bind_listen_note();
    fe.keys_default[0] = bind_is_default(0);
    fe.keys_default[1] = bind_is_default(1);
    fe.invalidate();
}

int main(int argc, char** argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: menu_shots FONT_DIR RES_DIR OUT_DIR [WIDTH HEIGHT]\n");
        return 2;
    }
    g_out = argv[3];
    if (argc >= 6) { g_w = atoi(argv[4]); g_h = atoi(argv[5]); }
    Frontend fe;
    if (!fe.init(argv[1], argv[2])) {
        fprintf(stderr, "fonts missing in %s\n", argv[1]);
        return 1;
    }
    fe.resolutions = {{640, 480}, {800, 600}, {1024, 768}, {1280, 720}, {1280, 960}, {1600, 1200},
                      {1920, 1080}, {2560, 1440}, {3840, 2160}};
    fe.client_w = g_w; fe.client_h = g_h;
    fe.desktop_w = 1920; fe.desktop_h = 1080;
    fe.gamepads = L"Xbox Wireless Controller";
    fe.has.color = fe.has.msaa = fe.has.fxaa = fe.has.sharpen = fe.has.widescreen = fe.has.sun = fe.has.shadows = fe.has.hdr = fe.has.bloom = true;   // as the window with Vulkan
    fe.has.msaa_counts = 2 | 4 | 8;

    sync_keys(fe);   // (the defaults: no controls.ini)
    fe.show_debug = false;   // DEBUG's pages at the end (the keys below go as the menu was without it)
    fe.open(Frontend::Screen::Main);
    shot(fe, "main");
    fe.key(MenuKey::Down);
    shot(fe, "main_options");
    fe.key(MenuKey::Enter);
    shot(fe, "experience");
    fe.key(MenuKey::Down);
    shot(fe, "experience_new_renderer");      // EXPERIMENTAL: NEW RENDERER, off
    fe.key(MenuKey::Right);
    shot(fe, "experience_new_renderer_on");
    fe.key(MenuKey::Left);
    fe.key(MenuKey::TabNext);
    shot(fe, "display");
    fe.key(MenuKey::Down);
    shot(fe, "display_resolution");
    fe.key(MenuKey::Enter);
    shot(fe, "display_drop");
    fe.key(MenuKey::Back);
    for (int k = 0; k < 5; k++) fe.key(MenuKey::Down);
    shot(fe, "display_aa");          // ANTI-ALIASING: MSAA
    fe.key(MenuKey::Enter);
    shot(fe, "display_aa_list");     // its values over the description, MSAA in use
    fe.key(MenuKey::Back);
    fe.key(MenuKey::Down);
    fe.key(MenuKey::Right);
    shot(fe, "display_msaa");        // MSAA SAMPLES: 8X
    fe.key(MenuKey::Up);
    fe.key(MenuKey::Left);
    shot(fe, "display_fxaa");        // ANTI-ALIASING: FXAA (MSAA SAMPLES greyed)
    fe.key(MenuKey::Right);
    fe.key(MenuKey::TabNext);
    fe.key(MenuKey::Down);
    shot(fe, "graphics");
    for (int k = 0; k < 8; k++) fe.key(MenuKey::Down);
    shot(fe, "graphics_alpha_blending");   // with its description
    fe.key(MenuKey::Down);
    shot(fe, "graphics_cutouts");          // the last row
    for (int k = 0; k < 9; k++) fe.key(MenuKey::Up);
    fe.key(MenuKey::TabNext);
    shot(fe, "audio");
    fe.key(MenuKey::Enter);
    shot(fe, "audio_volume_list");   // VOLUME: 0 to 10
    fe.key(MenuKey::Back);
    fe.key(MenuKey::TabNext);
    fe.key(MenuKey::Down);
    fe.key(MenuKey::Down);
    fe.pad_prompts = true;
    shot(fe, "controls");    // CONTROLS: the gamepad and the sight (the guns went to GUNS)
    {   // the crosshair rows' preview: player 1's own picture (a drawn ring), player 2 with player 1's
        const int n = 72;
        std::vector<uint32_t> ring(size_t(n) * n);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                const float r = std::hypot(x - n / 2 + 0.5f, y - n / 2 + 0.5f);
                ring[size_t(y) * n + x] = r > 24 && r < 28 ? 0xFFFFD640 : r > 22 && r < 30 ? 0xE0000000 : r < 3 ? 0xFFFF3028 : 0;
            }
        fe.set_crosshair(0, true, ring, n, n);
        fe.set_crosshair(1, false, ring, n, n);
    }
    fe.pad_prompts = false;
    for (int k = 0; k < 3; k++) fe.key(MenuKey::Down);
    shot(fe, "controls_crosshair_style");
    fe.key(MenuKey::Down);
    fe.crosshair_note[0] = L"Saved as crosshair.png (72 x 72).  Player 1's crosshair from now on, as shown here";
    shot(fe, "controls_crosshair_p1");
    fe.crosshair_note[0].clear();

    // GUNS (as The Lost World's and Star Wars Trilogy's): MICE AND GUNS, KEYS AND BUTTONS, RECOIL AND BORDER
    fe.key(MenuKey::TabNext);
    shot(fe, "guns");
    fe.key(MenuKey::Down);   // GUN TEST (SECOND MOUSE on): two guns and a mouse, one of them firing
    fe.pad_prompts = true;
    fe.key(MenuKey::Enter);
    fe.guns = {{"\\\\?\\hid#vid_16c0&pid_0f38", L"SindenLightgun", true, true, true, g_w * 3 / 10, g_h * 2 / 5, true, false, 0},
               {"\\\\?\\hid#vid_16c0&pid_0f39", L"SindenLightgun", true, true, true, g_w * 7 / 10, g_h / 2, false, true, 1},
               {"\\\\?\\hid#vid_046d&pid_c077", L"USB Optical Mouse", false, false, true, g_w / 2, g_h * 3 / 4, false, false, -1}};
    fe.quiet_mice = 1;
    shot(fe, "gun_test");
    fe.key(MenuKey::Enter);
    fe.pad_prompts = false;
    shot(fe, "gun_test_pick");
    fe.gun_fired(fe.guns[0].path);
    fe.gun_fired(fe.guns[1].path);
    shot(fe, "gun_test_picked");
    fe.key(MenuKey::Back);
    shot(fe, "guns_after_gun_test");
    fe.key(MenuKey::Down);
    shot(fe, "guns_edge_reload");   // EDGE RELOAD (issue #34)
    for (int k = 0; k < 3; k++) fe.key(MenuKey::Down);
    shot(fe, "guns_gun_outputs");      // GUN OUTPUTS, off
    fe.key(MenuKey::Right);
    fe.outputs_note = L"Connected: 1 program receives the recoil, hits, bullets and lives (game \"vcop2\")";
    shot(fe, "guns_gun_outputs_on");   // on, Hook Of The Reaper connected
    fe.key(MenuKey::Left);
    fe.outputs_note.clear();
    fe.key(MenuKey::Down);
    fe.key(MenuKey::Right);
    fe.key(MenuKey::Right);
    shot(fe, "guns_white_border");     // WHITE BORDER 2 %
    fe.key(MenuKey::Left);
    fe.key(MenuKey::Left);

    // KEYS AND BUTTONS > PLAYER 1 / 2 KEYS (issues #59, #77): player 1's page, SHOOT's first cell
    // waiting, Left Ctrl taken, Right Shift taken from player 2 (not theirs any more); player 2's page
    for (int k = 0; k < 3; k++) fe.key(MenuKey::Up);
    shot(fe, "guns_keys");
    auto actions = [&] {
        for (Frontend::Action a : fe.take_actions())
            if (a == Frontend::Action::BindKey) bind_listen(fe.key_row, fe.key_slot);
            else if (a == Frontend::Action::BindClear) bind_clear(fe.key_row, fe.key_slot);
            else if (a == Frontend::Action::BindReset) bind_reset(fe.key_row);
            else if (a == Frontend::Action::BindCancel) bind_listen_cancel();
        sync_keys(fe);
    };
    fe.key(MenuKey::Enter);
    shot(fe, "keys_p1");
    for (int k = 0; k < 4; k++) fe.key(MenuKey::Down);
    fe.key(MenuKey::Enter);
    actions();
    shot(fe, "keys_p1_listen");
    SDL_Delay(200);
    bind_take_key(SDL_SCANCODE_F11);   // the game's: said, still listening
    sync_keys(fe);
    shot(fe, "keys_p1_refused");
    bind_take_key(SDL_SCANCODE_LCTRL);
    sync_keys(fe);
    shot(fe, "keys_p1_taken");
    bind_listen_cancel();
    fe.key(MenuKey::Down);
    fe.key(MenuKey::Right);
    fe.key(MenuKey::Enter);
    actions();
    SDL_Delay(200);
    bind_take_key(SDL_SCANCODE_RSHIFT);
    sync_keys(fe);
    shot(fe, "keys_p1_moved");   // Right Shift was player 2's RELOAD
    bind_listen_cancel();
    sync_keys(fe);
    bind_reset(1);   // (player 2's Right Shift back)
    sync_keys(fe);
    fe.key(MenuKey::TabNext);
    fe.pad_prompts = true;
    shot(fe, "keys_p2");
    fe.pad_prompts = false;
    {   // COIN and START on a light gun's buttons in gamepad mode (issue #77), and its mouse buttons
        const std::string was = bind_text();
        bind_load_text(was + "p2_coin = BUTTON 8 @ GUN4IR Pro Micro #2, MOUSE 5 @ GUN4IR Pro Micro P2\n"
                             "p2_start = BUTTON 9 @ GUN4IR Pro Micro #2, MOUSE 4 @ GUN4IR Pro Micro P2\n");
        sync_keys(fe);
        for (int k = 0; k < 2; k++) fe.key(MenuKey::Down);
        shot(fe, "keys_p2_gun_buttons");
        bind_listen(P2_START, 1);   // what came: the gun's trigger, kept
        SDL_Delay(200);
        bind_take_mouse(SDL_BUTTON_LEFT, "GUN4IR Pro Micro P2");
        sync_keys(fe);
        shot(fe, "keys_p2_listen_said");
        bind_listen_cancel();
        bind_load_text(was);
        sync_keys(fe);
    }
    fe.key(MenuKey::Reset);   // player 2's as they came
    actions();
    fe.key(MenuKey::Back);
    shot(fe, "guns_back_from_keys");
    bind_reset();
    sync_keys(fe);
    fe.key(MenuKey::TabNext);
    shot(fe, "game");                    // GAME: LANGUAGE, English (issue #46)
    fe.key(MenuKey::Right);
    shot(fe, "game_japanese");
    fe.key(MenuKey::Left);
    fe.open(Frontend::Screen::Pause);
    shot(fe, "pause");
    fe.settings.running = 1;   // ARCADE ORIGINAL's
    fe.open(Frontend::Screen::Pause);
    shot(fe, "pause_arcade");
    fe.settings.running = 0;
    {   // RECORDS: a whole game played once (as the autofire test run's), some achievements unlocked
        StatsView v;
        Stats& st = v.stats;
        st.games = 3, st.games_finished = 1, st.play_frames = 57.52 * 60 * 52, st.continues = 2;
        st.shots = 4210, st.hits = 2950, st.kills = 1840, st.civilians = 9, st.justice = 140, st.three_point = 96, st.lives_lost = 11;
        st.stage[0] = {2, 812, 43961}, st.stage[1] = {1, 744, 49053}, st.stage[2] = {1, 702, 37586}, st.stage[3] = {1, -1, 11736};
        st.best_score = 382361, st.one_credit_finishes = 0;
        v.unlocked.assign(achievement_table().size(), 0);
        const int64_t day = 1796688000;   // 8 Dec 2026
        for (size_t i = 0; i < v.unlocked.size(); i++) {
            const std::string k = achievement_table()[i].key;
            if (k == "first_takedown" || k == "beat_cop" || k == "supercop" || k == "justice_shot" || k == "peacekeeper" || k == "triple_tap" ||
                k == "file1" || k == "file2" || k == "file3" || k == "finish" || k == "sharpshooter" || k == "high_score" || k == "top_cop")
                v.unlocked[i] = day + int64_t(i) * 600;
        }
        fe.records = v;
        fe.open(Frontend::Screen::Main);
        shot(fe, "main_records_chip");   // ACHIEVEMENTS n/N at the top left
        fe.key(MenuKey::Down);
        fe.key(MenuKey::Down);
        shot(fe, "main_records");
        fe.key(MenuKey::Enter);
        shot(fe, "records");
        for (int k = 0; k < 13; k++) fe.key(MenuKey::Down);
        shot(fe, "records_locked");      // the first locked one, its progress
        fe.key(MenuKey::TabNext);
        shot(fe, "records_stats");
        for (int k = 0; k < 11; k++) fe.key(MenuKey::Down);
        shot(fe, "records_stats_stage"); // BEST STAGES: FILE 1
        fe.key(MenuKey::Back);
        // the notice of a new one, in its corner, over the main menu and over the game alone
        const AchievementInfo& a = achievement_table()[0];
        g_toast_box = fe.draw_toast(a.name, a.text, g_w, g_h, g_toast);
        shot(fe, "toast_menu");
        const AchievementInfo& b = achievement_table()[11];
        g_toast_box = fe.draw_toast(b.name, b.text, g_w, g_h, g_toast);
        fe.close();
        shot(fe, "toast_game");
        g_toast.clear();
        fe.records = StatsView{};
    }
    fe.show_debug = true;   // DEBUG: the waves of each FILE's areas, as the program has them
    const int waves[3][3] = {{12, 18, 27}, {17, 18, 10}, {33, 13, 20}};
    for (int f = 0; f < 3; f++) for (int a = 0; a < 3; a++) fe.debug_waves[f][a] = waves[f][a];
    fe.open(Frontend::Screen::Main);
    fe.key(MenuKey::Down);
    shot(fe, "main_debug");
    fe.key(MenuKey::Enter);
    shot(fe, "debug");
    fe.key(MenuKey::Up); fe.key(MenuKey::Up); fe.key(MenuKey::Up); fe.key(MenuKey::Up);   // FILE: 2
    fe.key(MenuKey::Right);
    fe.key(MenuKey::Down); fe.key(MenuKey::Left);   // AREA: the last (3)
    fe.key(MenuKey::Down); fe.key(MenuKey::Left);   // WAVE: the last (10 of 10)
    fe.key(MenuKey::Down); fe.key(MenuKey::Enter);  // INVINCIBLE: ON
    shot(fe, "debug_file2_area3");
    return 0;
}
