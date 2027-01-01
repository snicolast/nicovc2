#include "frontend.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>

#include "../common/files.h"
#include "../common/msaa.h"

// stb, compiled here: its functions the menu does not call are not warnings of ours
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG   // the menu background
#include "stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace {

// Virtua Cop 2: the yellow going orange of INSERT COIN(S) with a dark outline,
// cool blue-white letters, and police blue for the bands behind what is chosen
constexpr uint32_t GOLD_TOP = 0xFFF06A, GOLD_BOTTOM = 0xFF9A1E, EDGE = 0x020308;
constexpr uint32_t PALE_TOP = 0xEAF2FF, PALE_BOTTOM = 0xAFC2DA, DIM = 0x56606E;
constexpr uint32_t HINT = 0xC4CAD2, FOOT = 0x7A8088;
constexpr uint32_t ACCENT = 0x1C58D0, ACCENT_BRIGHT = 0x5AA0FF, PANEL = 0x040914;
constexpr uint32_t SIREN_RED = 0xE8281E, SIREN_BLUE = 0x2A6CF0;
constexpr uint32_t SIGHT_RING = 0xFFE830, SIGHT_TICK = 0xF03020;
constexpr uint32_t DEBUG_TOP = 0xFF8A7A, DEBUG_BOTTOM = 0xD8402E;   // DEBUG: red, not part of the game (as Star Wars Trilogy's)

// The early preview release: police tape across the main menu's top-left
// corner says so (Frontend::police_tape). false for the full release
constexpr bool PREVIEW_RELEASE = false;

double now_seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

float chan(uint32_t rgb, int shift) { return float((rgb >> shift) & 0xFF) / 255.0f; }

uint32_t mix(uint32_t a, uint32_t b, float t) {
    uint32_t r = 0;
    for (int s = 0; s <= 16; s += 8) {
        float v = chan(a, s) + (chan(b, s) - chan(a, s)) * t;
        r |= uint32_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f) << s;
    }
    return r;
}

// Frontend::Family: the font file of each
const char* const FONT_FILES[] = {"SairaExtraCondensed-Bold.ttf", "BarlowCondensed-Bold.ttf", "ShareTechMono-Regular.ttf",
                                  "BarlowCondensed-SemiBold.ttf", "BarlowCondensed-Medium.ttf", "Barlow-Regular.ttf",
                                  "BarlowCondensed-BoldItalic.ttf"};

}  // namespace

// A font file, read once. Its height is the one Windows gives a font (the
// OS/2 table's usWinAscent + usWinDescent), which the layout below was made
// for: `px` is the size of the em square, the text box is a little taller
struct MenuFont {
    std::vector<unsigned char> data;
    stbtt_fontinfo info{};
    int units_per_em = 1000, win_ascent = 800, win_descent = 200;
    bool ok = false;

    bool load(const std::string& path) {
        data = files::read(path);
        if (data.empty() || !stbtt_InitFont(&info, data.data(), stbtt_GetFontOffsetForIndex(data.data(), 0))) return false;
        units_per_em = ttUSHORT(data.data() + info.head + 18);
        int ascent, descent, gap;
        stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
        win_ascent = ascent, win_descent = -descent;
        if (stbtt_uint32 os2 = stbtt__find_table(data.data(), stbtt_uint32(info.fontstart), "OS/2")) {
            win_ascent = ttUSHORT(data.data() + os2 + 74);
            win_descent = ttUSHORT(data.data() + os2 + 76);
        }
        return ok = units_per_em > 0;
    }
};

// ---- Settings file ----

FrontendSettings::Look FrontendSettings::Look::arcade() {
    Look a;
    a.aspect = AspectId::R4_3;   // the cabinet's 4:3 screen
    a.aa = Aa::OFF;              // no anti-aliasing: the Model 2 had none
    a.saturation = a.gamma = 100;
    a.sharpen = a.sun = a.shadows = a.hdr = a.ao = a.reflections = a.hd_hud = a.alpha_blending = a.cutouts = a.sky = a.textures = false;
    a.bloom = a.ray_tracing = 0;
    a.shot_flash = true;         // the cabinet's white flash at each shot
    return a;
}

namespace {
const char* const AA_KEYS[FrontendSettings::Aa::COUNT] = {"msaa", "dlaa", "none", "dlss", "dlss_balanced", "dlss_performance", "dlss_ultra", "fxaa"};
const char* const LEVEL_KEYS[4] = {"off", "low", "medium", "high"};

std::wstring msaa_list(int counts) {
    std::wstring t;
    for (int n = 2; n <= 8; n *= 2) if (counts & n) t += (t.empty() ? L"" : L", ") + std::to_wstring(n) + L"X";
    return t.empty() ? std::wstring(L"none") : t;
}
const char* const RT_KEYS[3] = {"off", "shadows", "ao"};

// One "key = value" line of a look; false when the key is not one of its
bool read_look(FrontendSettings::Look& l, const std::string& k, const std::string& v, const char* value) {
    bool on = v == "1" || v == "on" || v == "true";
    if (k == "aspect") { for (int a = 0; a < FrontendSettings::ASPECT_COUNT; a++) if (v == FrontendSettings::ASPECTS[a].key) l.aspect = a; }
    else if (k == "3d_resolution") l.scale_3d = v == "auto" ? 0 : std::clamp(atoi(value), 0, 8);
    else if (k == "filter") l.smooth = v != "sharp";
    else if (k == "aa") { for (int a = 0; a < FrontendSettings::Aa::COUNT; a++) if (v == AA_KEYS[a]) l.aa = a; if (v == "off") l.aa = FrontendSettings::Aa::OFF; }
    else if (k == "msaa") l.msaa = atoi(value) >= 8 ? 8 : atoi(value) >= 4 ? 4 : 2;
    else if (k == "saturation") l.saturation = std::clamp(atoi(value), 0, 200);
    else if (k == "gamma") l.gamma = std::clamp(int(atof(value) * 100 + 0.5), 50, 150);
    else if (k == "sharpen") l.sharpen = on;
    else if (k == "sun") l.sun = on;
    else if (k == "shadows") l.shadows = on;
    else if (k == "hdr") l.hdr = on;
    else if (k == "ao") l.ao = on;
    else if (k == "bloom") { l.bloom = on ? 2 : 0; for (int a = 0; a < 4; a++) if (v == LEVEL_KEYS[a]) l.bloom = a; }
    else if (k == "ray_tracing") l.ray_tracing = v == "shadows" ? 1 : v == "off" || v == "0" ? 0 : 2;
    else if (k == "rt_reflections") l.reflections = on;
    else if (k == "hd_hud") l.hd_hud = on;
    else if (k == "shot_flash") l.shot_flash = on;
    else if (k == "alpha_blending") l.alpha_blending = on;
    else if (k == "cutout_edges") l.cutouts = v != "sharp";
    else if (k == "frame_motion") l.motion = v != "original";   // ("motion" was ARCADE ORIGINAL's off by default: not read)
    else return false;
    return true;
}

std::string look_text(const FrontendSettings::Look& l) {
    char buf[640];
    std::string scale = l.scale_3d ? std::to_string(l.scale_3d) : "auto";
    snprintf(buf, sizeof(buf),
             "aspect = %s\n3d_resolution = %s\nfilter = %s\naa = %s\nmsaa = %d\nsaturation = %d\ngamma = %.2f\nsharpen = %d\n"
             "sun = %d\nshadows = %d\nhdr = %d\nao = %d\nbloom = %s\nray_tracing = %s\nrt_reflections = %d\nhd_hud = %d\nshot_flash = %d\nalpha_blending = %d\ncutout_edges = %s\nframe_motion = %s\n",
             FrontendSettings::ASPECTS[std::clamp(l.aspect, 0, FrontendSettings::ASPECT_COUNT - 1)].key, scale.c_str(), l.smooth ? "smooth" : "sharp", AA_KEYS[std::clamp(l.aa, 0, FrontendSettings::Aa::COUNT - 1)],
             l.msaa, l.saturation, l.gamma / 100.0, l.sharpen, l.sun, l.shadows, l.hdr, l.ao, LEVEL_KEYS[std::clamp(l.bloom, 0, 3)],
             RT_KEYS[std::clamp(l.ray_tracing, 0, 2)], l.reflections, l.hd_hud, l.shot_flash, l.alpha_blending, l.cutouts ? "smooth" : "sharp",
             l.motion ? "smooth" : "original");
    return buf;
}
}  // namespace

void FrontendSettings::load(const char* path) {
    look[1] = Look::arcade();
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[1024];
    bool arcade = false;   // inside [arcade]
    while (fgets(line, sizeof(line), f)) {
        char name[64];
        if (sscanf(line, " [%63[^]]]", name) == 1) {
            arcade = std::string(name) == "arcade";
            continue;
        }
        char key[64], value[512];   // (GUN TEST's device paths are long)
        if (sscanf(line, " %63[^= ] = %511s", key, value) != 2) continue;
        std::string k = key, v = value;
        if (read_look(look[arcade ? 1 : 0], k, v, value) || arcade) continue;
        bool on = v == "1" || v == "on" || v == "true";
        if (k == "experience") experience = v == "arcade" ? 1 : 0;
        else if (k == "display_mode") display_mode = v == "fullscreen" ? Mode::FULLSCREEN : v == "borderless" ? Mode::BORDERLESS : Mode::WINDOW;
        else if (k == "resolution") { if (sscanf(value, "%dx%d", &res_w, &res_h) != 2) res_w = res_h = 0; }
        else if (k == "vsync") vsync = on;
        else if (k == "sync_to_monitor") sync_monitor = on;
        else if (k == "volume") volume = std::clamp(atoi(value), 0, 10);
        else if (k == "music") music = std::clamp(atoi(value), 0, 10);
        else if (k == "effects") effects = std::clamp(atoi(value), 0, 10);
        else if (k == "second_mouse") mice = on;
        else if (k == "edge_reload") edge_reload = on;
        else if (k == "language") language = v == "japanese" ? 1 : 0;
        else if (k == "gun_outputs") gun_outputs = on;
        else if (k == "gun_border") gun_border = std::clamp(atoi(value), 0, 5);
        else if (k == "crosshairs") crosshair = on;
        else if (k == "crosshair_style") crosshair_style = v == "default" ? 0 : 1;
        else if (k == "gamepad_speed") pad_speed = std::clamp(atoi(value), 1, 10);
        else if (k == "gamepad_player") { if (v == "2") pad_player = 2; }   // before AUTO: 1 (the default) or 2
        else if (k == "gamepads") pad_player = v == "1" ? 1 : v == "2" ? 2 : 0;
        else if (k == "gun_p1") gun_p1 = v;
        else if (k == "gun_p2") gun_p2 = v;
        else if (k == "debug_menu") debug_menu = on;
        else if (k == "old_renderer") old_renderer = on;
        else if (k == "world_map") world_map = on;
        else if (k == "debug") {   // FILE,AREA,WAVE,INVINCIBLE from 1 (the window keeps the wave within its area)
            int fi = 1, a = 1, wv = 1, inv = 0;
            if (sscanf(value, "%d,%d,%d,%d", &fi, &a, &wv, &inv) >= 3) {
                debug_stage = std::clamp(fi - 1, 0, 2), debug_area = std::clamp(a - 1, 0, 2), debug_wave = std::max(0, wv - 1);
                debug_invincible = inv != 0;
            }
        }
    }
    fclose(f);
}

std::string FrontendSettings::text() const {
    static const char* const MODES[3] = {"window", "borderless", "fullscreen"};
    char buf[512];
    snprintf(buf, sizeof(buf),
             "experience = %s\ndisplay_mode = %s\nresolution = %dx%d\nvsync = %d\nsync_to_monitor = %d\nvolume = %d\n"
             "music = %d\neffects = %d\nsecond_mouse = %d\nedge_reload = %d\ncrosshairs = %d\ncrosshair_style = %s\ngamepad_speed = %d\ngamepads = %s\n"
             "gun_outputs = %d\ngun_border = %d\nlanguage = %s\n",
             experience ? "arcade" : "pc", MODES[std::clamp(display_mode, 0, Mode::COUNT - 1)], res_w, res_h, vsync, sync_monitor, volume, music, effects, mice, edge_reload, crosshair,
             crosshair_style ? "custom" : "default", pad_speed, pad_player == 1 ? "1" : pad_player == 2 ? "2" : "auto",
             gun_outputs, gun_border, language ? "japanese" : "english");
    std::string guns;   // GUN TEST's picks, when there are
    if (!gun_p1.empty()) guns += "gun_p1 = " + gun_p1 + "\n";
    if (!gun_p2.empty()) guns += "gun_p2 = " + gun_p2 + "\n";
    if (debug_menu) guns += "debug_menu = 1\n";   // DEBUG shown (only written when on: players never see the key)
    if (world_map) guns += "world_map = 1\n";   // WORLD MAP (tests; only written when on)
    if (old_renderer) guns += "old_renderer = 1\n";   // OLD RENDERER (no row; only written when on)
    if (debug_stage || debug_area || debug_wave || debug_invincible)   // DEBUG's last choice, once it was used
        guns += "debug = " + std::to_string(debug_stage + 1) + "," + std::to_string(debug_area + 1) + "," +
                std::to_string(debug_wave + 1) + "," + (debug_invincible ? "1" : "0") + "\n";
    return std::string(buf) + guns + look_text(look[0]) + "\n[arcade]\n" + look_text(look[1]);
}

void FrontendSettings::save(const char* path) const {
    FILE* f = fopen(path, "w");
    if (!f) return;
    fputs(text().c_str(), f);
    fclose(f);
}

// ---- Setup ----

Frontend::Frontend() = default;
Frontend::~Frontend() = default;

bool Frontend::init(const std::string& font_dir, const std::string& res_dir) {
    bool ok = true;
    for (int f = 0; f < FAMILY_COUNT; f++) {
        fonts_[f] = std::make_unique<MenuFont>();
        if (!fonts_[f]->load(font_dir + "/" + FONT_FILES[f])) {
            fprintf(stderr, "[menu] could not load the font %s/%s\n", font_dir.c_str(), FONT_FILES[f]);
            ok = false;
        }
    }
    res_dir_ = res_dir;
    load_image(res_dir + "/menu/snicolast.png", credit_.px, credit_.w, credit_.h);
    load_image(res_dir + "/menu/logo.png", logo_.px, logo_.w, logo_.h);
    load_image(res_dir + "/menu/splash_snicolast.png", splash_pic_.px, splash_pic_.w, splash_pic_.h);
    if (!load_image(res_dir + "/menu/background.jpg", backdrop_.px, backdrop_.w, backdrop_.h))
        load_image(res_dir + "/menu/background.png", backdrop_.px, backdrop_.w, backdrop_.h);
    return ok;
}

void Frontend::set_crosshair(int player, bool own, const std::vector<uint32_t>& px, int w, int h) {
    player &= 1;
    crosshair_own[player] = own;
    crosshair_pic_[player].px = px;
    crosshair_pic_[player].w = px.empty() ? 0 : w;
    crosshair_pic_[player].h = px.empty() ? 0 : h;
    dirty_ = true;
}

// A PNG file as BGRA with straight alpha
bool Frontend::load_image(const std::string& path, std::vector<uint32_t>& px, int& w_out, int& h_out) {
    int w = 0, h = 0, n = 0;
    px.clear();
    w_out = h_out = 0;
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!data) return false;
    px.resize(size_t(w) * h);
    for (size_t i = 0; i < px.size(); i++) {
        const unsigned char* p = data + i * 4;
        px[i] = uint32_t(p[3]) << 24 | uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
    }
    stbi_image_free(data);
    w_out = w, h_out = h;
    return true;
}

// ---- Menu contents and navigation ----

const wchar_t* const Frontend::TAB_NAMES[Frontend::TAB_COUNT] = {L"EXPERIENCE", L"DISPLAY", L"GRAPHICS", L"AUDIO", L"CONTROLS", L"GUNS", L"GAME"};

// Every settings option: its section, within the section the order shown, and
// the heading of each group of rows (on its first one). This is the one place
// to put a new option (besides `all` in items()); an option missing here is
// not shown. A section whose rows do not fit the page scrolls.
const Frontend::OptionTab Frontend::OPTION_TABS[] = {
    {OPT_EXPERIENCE, EXPERIENCE_TAB, L"EDITION"},
    // (as Sega Rally 2's, with 3D RESOLUTION for its RENDER SCALE and FILTER added to PICTURE)
    {OPT_DISPLAY, DISPLAY_TAB, L"SCREEN"}, {OPT_RESOLUTION, DISPLAY_TAB}, {OPT_ASPECT, DISPLAY_TAB}, {OPT_SCALE, DISPLAY_TAB}, {OPT_MOTION, DISPLAY_TAB},
    {OPT_VSYNC, DISPLAY_TAB}, {OPT_SYNC, DISPLAY_TAB}, {OPT_AA, DISPLAY_TAB}, {OPT_MSAA, DISPLAY_TAB},
    {OPT_SAT, DISPLAY_TAB, L"PICTURE"}, {OPT_GAMMA, DISPLAY_TAB}, {OPT_SHARPEN, DISPLAY_TAB}, {OPT_FILTER, DISPLAY_TAB},
    {OPT_SUN, GRAPHICS_TAB, L"LIGHTING"}, {OPT_SHADOWS, GRAPHICS_TAB}, {OPT_HDR, GRAPHICS_TAB}, {OPT_AO, GRAPHICS_TAB}, {OPT_BLOOM, GRAPHICS_TAB},
    {OPT_RT, GRAPHICS_TAB, L"RAY TRACING"}, {OPT_REFLECT, GRAPHICS_TAB},
    {OPT_HUD, GRAPHICS_TAB, L"ARCADE ART"}, {OPT_FLASH, GRAPHICS_TAB}, {OPT_ALPHA, GRAPHICS_TAB}, {OPT_CUTOUTS, GRAPHICS_TAB},
    {OPT_VOLUME, AUDIO_TAB, L"VOLUME"}, {OPT_MUSIC, AUDIO_TAB}, {OPT_EFFECTS, AUDIO_TAB},
    {OPT_CONNECTED, CONTROLS_TAB, L"GAMEPAD"}, {OPT_PAD_PLAYER, CONTROLS_TAB}, {OPT_PAD_SPEED, CONTROLS_TAB},
    {OPT_CROSSHAIR, CONTROLS_TAB, L"SIGHT"}, {OPT_CROSS_STYLE, CONTROLS_TAB}, {OPT_CROSS_P1, CONTROLS_TAB}, {OPT_CROSS_P2, CONTROLS_TAB},
    // (as The Lost World's and Star Wars Trilogy's GUNS)
    {OPT_MICE, GUNS_TAB, L"MICE AND GUNS"}, {OPT_GUN_TEST, GUNS_TAB}, {OPT_EDGE_RELOAD, GUNS_TAB},
    {OPT_KEYS_OPEN_P1, GUNS_TAB, L"KEYS AND BUTTONS"}, {OPT_KEYS_OPEN_P2, GUNS_TAB},
    {OPT_GUN_OUTPUTS, GUNS_TAB, L"RECOIL AND BORDER"}, {OPT_GUN_BORDER, GUNS_TAB},
    {OPT_LANGUAGE, GAME_TAB, L"TEXTS"},
};

// Under each section's name in the column at the left
static const wchar_t* const TAB_ABOUT[] = {L"PC edition or the arcade as it was", L"Screen, smoothing, picture",
                                           L"Lighting, ray tracing, arcade art", L"Volume, music, effects", L"Gamepad, sight",
                                           L"Light guns, players' keys",
                                           L"Language of the texts"};

const wchar_t* const Frontend::RECORD_TAB_NAMES[Frontend::RECORD_TAB_COUNT] = {L"ACHIEVEMENTS", L"STATS"};
static const wchar_t* const RECORD_TAB_ABOUT[] = {L"Unlocked and still to get", L"Totals and best stages"};
static const wchar_t* const RECORD_GROUPS[] = {L"UNLOCKED", L"LOCKED", L"TOTALS", L"BEST STAGES"};

const wchar_t* Frontend::group_of(Id id) {
    for (const OptionTab& o : OPTION_TABS)
        if (o.id == id) return o.group;
    return nullptr;
}

int Frontend::tab_of(Id id) {
    for (const OptionTab& o : OPTION_TABS)
        if (o.id == id) return o.tab;
    return -1;   // not shown
}

void Frontend::set_tab(int t) {
    tab_ = (t + tab_count()) % tab_count();
    scroll_ = 0;
    // the settings page and the records: their first row (the column of sections is not a row)
    selected_ = page() ? 1 : std::min(selected_, int(items().size()) - 1);
    hovered_ = -1;
    drop_open_ = false;
    dirty_ = true;
}

std::vector<Frontend::Item> Frontend::items() const {
    auto on_off = [](bool v) { return std::wstring(v ? L"ON" : L"OFF"); };
    switch (screen_) {
    case Screen::Main: {
        std::vector<Item> list = {{PLAY, L"PLAY", L"", L"A credit goes in and the game starts: pick your stage"},
                                  {OPTIONS, L"OPTIONS", L"", L"Display, graphics, sound, controls and the experience"},
                                  {RECORDS, L"RECORDS", L"", L"Achievements and statistics"},
                                  {QUIT, L"QUIT", L"", L"Close the game"}};
        if (show_debug) list.insert(list.begin() + 1, {DEBUG, L"DEBUG", L"", L"For testing: a game that starts further on in a stage, at the wave you pick"});
        return list;
    }
    case Screen::Debug: {
        static const wchar_t* const FILES[3] = {L"FILE 1  BEGINNER", L"FILE 2  MEDIUM", L"FILE 3  EXPERT"};
        const int st = std::clamp(settings.debug_stage, 0, 2), ar = std::clamp(settings.debug_area, 0, 2);
        int areas = 0;
        while (areas < 3 && debug_waves[st][areas] > 0) areas++;
        const int waves = debug_waves[st][ar];
        return {{DEBUG_STAGE, FILES[st], L"", L"The stage, as the stage select shows it.  LEFT and RIGHT change it"},
                {DEBUG_AREA, L"AREA " + std::to_wstring(ar + 1) + L" OF " + std::to_wstring(std::max(areas, 1)), L"",
                 L"Each stage is three areas, each one a number of waves of enemies.  LEFT and RIGHT change it"},
                {DEBUG_WAVE, L"WAVE " + std::to_wstring(settings.debug_wave + 1) + L" OF " + std::to_wstring(std::max(waves, 1)), L"",
                 L"The wave the game starts at: the camera where it comes out.  LEFT and RIGHT change it"},
                {DEBUG_INVINCIBLE, std::wstring(L"INVINCIBLE  ") + (settings.debug_invincible ? L"ON" : L"OFF"), L"",
                 L"ON: the lives you have when the stage begins come back whenever you lose one, until the game is over"},
                {DEBUG_START, L"START", L"", L"The game plays itself up to that wave, unseen and at full speed, then it is yours.  F9 takes a snapshot"},
                {BACK, L"BACK", L"", L"Return to the main menu"}};
    }
    case Screen::Pause: {
        if (settings.running)   // ARCADE ORIGINAL: no main menu to go back to; its own entries last
            return {{RESUME, L"RESUME", L"", L"Back to the game"},
                    {SETTINGS, L"SETTINGS", L"", L"Display, sound, controls and the experience"},
                    {PAUSE_QUIT, L"QUIT GAME", L"", L"Close the game"},
                    {PAUSE_RESTORE, L"RESTORE ORIGINAL", L"", L"The arcade's original picture settings again (not the screen or the controls)"},
                    {PC_EDITION, L"BACK TO PC EDITION", L"", L"Leaves this game and starts again with the PC menu"}};
        std::vector<Item> list = {{RESUME, L"RESUME", L"", L"Back to the game"},
                                  {SETTINGS, L"SETTINGS", L"", L"Display, sound, controls and the experience"}};
        if (can_quit_to_menu) list.push_back({QUIT_TO_MENU, L"QUIT TO MAIN MENU", L"", L"Leave this game and go back to the main menu"});
        list.push_back({PAUSE_QUIT, L"QUIT GAME", L"", L"Close the game"});
        return list;
    }
    case Screen::Options: {
        std::wstring connected = gamepads.empty() ? L"NONE" : gamepads;
        if (connected.size() > 24) connected = connected.substr(0, 22) + L"...";
        for (wchar_t& c : connected) c = wchar_t(towupper(c));   // as the other values
        static const wchar_t* const MODES[3] = {L"WINDOW", L"BORDERLESS", L"FULLSCREEN"};
        static const wchar_t* const MODE_HINTS[3] = {
            L"A window you can move and resize",
            L"Full screen at the desktop's resolution, the monitor left as it is: quick to switch to other windows",
            L"Exclusive full screen: the monitor switches to the RESOLUTION below while the game runs"};
        using Mode = FrontendSettings::Mode;
        using AspectId = FrontendSettings::AspectId;
        using Aa = FrontendSettings::Aa;
        const int mode = std::clamp(settings.display_mode, 0, Mode::COUNT - 1);
        auto size_text = [](int w, int h) { return std::to_wstring(w) + L" x " + std::to_wstring(h); };
        // the chosen mode (the window without one: its inside); BORDERLESS the desktop's
        std::wstring res = mode == Mode::BORDERLESS ? size_text(desktop_w, desktop_h)
                           : settings.res_w > 0 ? size_text(settings.res_w, settings.res_h)
                           : mode == Mode::WINDOW ? size_text(client_w, client_h) : size_text(desktop_w, desktop_h);
        static const wchar_t* const RES_HINTS[3] = {
            L"The size of the window's picture.  Enter: the list",
            L"BORDERLESS always uses the desktop's resolution",
            L"The mode the monitor switches to.  Enter: the list"};
        const FrontendSettings::Look& g = settings.cur();
        // an option this build cannot do yet: greyed, with what it will be
        auto soon = [](bool have, const std::wstring& value) { return have ? value : std::wstring(L"COMING SOON"); };
        auto soon_hint = [](bool have, const std::wstring& hint) { return have ? hint : L"Not in this build yet.  " + hint; };
        static const wchar_t* const ASPECTS[5] = {L"AUTO", L"32:9", L"21:9", L"16:9", L"4:3"};
        const std::wstring aspect_hint = g.aspect == AspectId::AUTO   ? L"Fills the window, up to 32:9"
                                         : g.aspect == AspectId::R4_3 ? L"The original arcade picture, the HUD in its place"
                                                         : std::wstring(L"The picture at most ") + ASPECTS[g.aspect] + L" wide: black bars at the sides of a wider window";
        static const wchar_t* const AA[Aa::COUNT] = {L"MSAA", L"DLAA", L"OFF", L"DLSS QUALITY", L"DLSS BALANCED", L"DLSS PERFORMANCE", L"DLSS ULTRA PERF.", L"FXAA"};
        static const wchar_t* const AA_HINTS[Aa::COUNT] = {
            L"Classic edge smoothing: the polygons' edges drawn several times over, as many as MSAA SAMPLES",
            L"NVIDIA DLAA: the cleanest edges, at full size",
            L"No edge smoothing: the fastest, with jagged edges, as the cabinet",
            L"NVIDIA DLSS: draws the 3D smaller and sharpens it back; much faster, nearly as sharp",
            L"NVIDIA DLSS: draws the 3D smaller still and sharpens it back; faster, slightly softer",
            L"NVIDIA DLSS: draws the 3D at half size and sharpens it back; for 4K or slower cards",
            L"NVIDIA DLSS: draws the 3D at a third of the size; the fastest, the softest",
            L"Fast edge smoothing on the finished 3D picture: also the edges inside textures, a little softer"};
        const int aa = std::clamp(g.aa, 0, Aa::COUNT - 1);
        const bool aa_have = aa_available(aa);
        const int msaa_n = msaa_samples(g.msaa, unsigned(has.msaa_counts));
        const int msaa_max = has.msaa_counts & 8 ? 8 : has.msaa_counts & 4 ? 4 : 2;
        const bool msaa_choice = ((has.msaa_counts & 14) & ((has.msaa_counts & 14) - 1)) != 0;   // more than one count
        static const wchar_t* const LEVELS[4] = {L"OFF", L"LOW", L"MEDIUM", L"HIGH"};
        static const wchar_t* const RT_MODES[3] = {L"OFF", L"SHADOWS", L"SHADOWS + AO"};
        static const wchar_t* const RT_HINTS[3] = {
            L"Shadows from a shadow map and occlusion from the depth, as without ray tracing",
            L"Shadows traced through the scene: every enemy, car and wall, soft with distance",
            L"Also the ambient occlusion: corners and the ground under things, even off screen"};
        wchar_t gamma_text[16];
        swprintf(gamma_text, 16, L"%.2f", g.gamma / 100.0);
        const int s3d = std::clamp(g.scale_3d, 0, 8);
        std::wstring scale = !gpu ? std::wstring(L"496 x 384")
                             : s3d == 0 ? std::wstring(L"AUTO") : size_text(496 * s3d, 384 * s3d);
        std::wstring scale_hint = !gpu ? L"Without Vulkan 1.3 the 3D is drawn by the processor at the cabinet's own resolution"
                                  : s3d == 0 ? L"The 3D drawn at the window's size, in whole steps of the cabinet's 496 x 384"
                                  : s3d == 1 ? L"The 3D as the cabinet drew it: 496 x 384"
                                             : L"The 3D drawn at " + std::to_wstring(s3d) + L" times the cabinet's 496 x 384";
        std::vector<Item> all = {
            {OPT_DISPLAY, L"MODE", MODES[mode], std::wstring(MODE_HINTS[mode]) + (pad_prompts ? L"" : L" (F11: window / full screen)")},
            {OPT_RESOLUTION, L"RESOLUTION", res, RES_HINTS[mode], mode != Mode::BORDERLESS && !resolutions.empty()},
            {OPT_VSYNC, L"VSYNC", on_off(settings.vsync),
             settings.vsync ? L"Pictures in step with the monitor's refreshes: no tearing"
                            : L"Each picture goes out at once: less latency for the gun; it may tear without G-SYNC or FreeSync, and full screen hides the Sinden border"},
            {OPT_SYNC, L"SYNC TO MONITOR", gpu ? on_off(settings.sync_monitor) : L"N/A",
             !gpu                    ? std::wstring(L"Needs the 3D drawn by the graphics card")
             : !settings.sync_monitor ? std::wstring(L"For a monitor set to about 57.5 Hz: one frame of the game for each refresh, without the small stutter of MOTION ORIGINAL")
             : !settings.vsync        ? std::wstring(L"Waiting for VSYNC: turn it on.  Until then the game keeps its own clock")
             : refresh_fits           ? std::wstring(L"One frame of the game for each refresh of the monitor")
                                      : L"The monitor is at " + std::to_wstring(refresh_hz) + L" Hz: set it to 57 or 58 Hz (57.5).  Until then the game keeps its own clock",
             gpu},
            {OPT_SCALE, L"3D RESOLUTION", scale, scale_hint, gpu},
            {OPT_MOTION, L"MOTION", gpu ? (settings.smooth_motion() ? L"SMOOTH" : L"ORIGINAL") : L"N/A",
             !gpu ? L"Needs the 3D drawn by the graphics card"
             : settings.sync_monitor ? L"SYNC TO MONITOR shows the game's own frames, one for each refresh: nothing is drawn between them"
                  : L"Smooth: the 3D is also drawn between the game's 57.5 frames, at your monitor's refresh rate", gpu && !settings.sync_monitor},

            {OPT_EXPERIENCE, L"EXPERIENCE", settings.experience ? L"ARCADE ORIGINAL" : L"PC EDITION",
             std::wstring(settings.experience
                              ? L"The cabinet as it was: straight to its own screens, coins with 5 and START with 1, the 4:3 picture with nothing added; Esc pauses"
                              : L"The PC edition: this menu at launch, PLAY puts the credit in, and the enhanced picture: wide screen, smoothing, lighting") +
                 (settings.experience != settings.running ? (options_from_pause_ ? L".  Applies the next time the game starts" : L".  The game starts again when you leave the options") : L"")},
            {OPT_ASPECT, L"ASPECT", soon(has.widescreen || g.aspect == AspectId::R4_3, ASPECTS[std::clamp(g.aspect, 0, FrontendSettings::ASPECT_COUNT - 1)]),
             soon_hint(has.widescreen || g.aspect == AspectId::R4_3, aspect_hint), has.widescreen},
            {OPT_AA, L"ANTI-ALIASING", AA[aa],
             soon_hint(aa_have, AA_HINTS[aa]) + (has.dlss ? L"" : L".  DLAA and DLSS: not in this build yet"), has.msaa || has.fxaa || has.dlss},
            {OPT_MSAA, L"MSAA SAMPLES", has.msaa ? std::to_wstring(msaa_n) + L"X" : std::wstring(L"COMING SOON"),
             !has.msaa ? L"Not in this build yet.  Samples per pixel of the MSAA"
             : aa != Aa::MSAA ? L"Only with ANTI-ALIASING: MSAA"
                       : L"Samples per pixel: 2X the lightest, 8X the smoothest edges" +
                             (msaa_max < 8 || !msaa_choice ? L" (this card: " + msaa_list(has.msaa_counts) + L")" : std::wstring()),
             has.msaa && aa == Aa::MSAA && msaa_choice},
            {OPT_SAT, L"COLOR SATURATION", std::to_wstring(g.saturation) + L"%",
             soon_hint(has.color, L"How vivid the colours are (100% = original)"), has.color},
            {OPT_GAMMA, L"GAMMA", gamma_text, soon_hint(has.color, L"Brightness of the mid-tones (1.00 = original)"), has.color},
            {OPT_SHARPEN, L"SHARPEN", soon(has.sharpen, on_off(g.sharpen)),
             soon_hint(has.sharpen, L"Brings back texture detail after the edge smoothing, without halos"), has.sharpen},
            {OPT_SUN, L"SUN", soon(has.sun, on_off(g.sun)),
             soon_hint(has.sun, g.sun ? L"A sun fixed in the sky lights the streets: faces toward it bright, the others in shade"
                                      : L"The arcade's light, which turns with the camera"), has.sun},
            {OPT_SHADOWS, L"SUN SHADOWS", !has.shadows ? std::wstring(L"OFF") : !g.sun ? std::wstring(L"OFF") : on_off(g.shadows),
             !has.shadows ? L"Needs the 3D drawn by the graphics card"
             : !g.sun     ? L"Only with SUN on"
                          : L"Buildings, walls, cars and enemies cast shadows away from the sun, on the ground and on each other",
             has.shadows && g.sun},
            {OPT_HDR, L"HDR LIGHTING", soon(has.hdr, on_off(g.hdr)),
             soon_hint(has.hdr, L"Bright light keeps its detail instead of clipping to white; exposure adapts gently"), has.hdr},
            {OPT_AO, L"AMBIENT OCCLUSION", soon(has.ao, on_off(g.ao)),
             soon_hint(has.ao, L"Soft shadows in corners, under the cars and on the ground around things"), has.ao},
            {OPT_BLOOM, L"BLOOM", soon(has.bloom, LEVELS[std::clamp(g.bloom, 0, 3)]),
             soon_hint(has.bloom, L"Soft glow around gun flashes, explosions, lights and bright reflections"), has.bloom},
            {OPT_RT, L"RAY TRACING", soon(has.ray_tracing, RT_MODES[std::clamp(g.ray_tracing, 0, 2)]),
             soon_hint(has.ray_tracing, RT_HINTS[std::clamp(g.ray_tracing, 0, 2)]), has.ray_tracing},
            {OPT_REFLECT, L"RT REFLECTIONS", soon(has.ray_tracing, on_off(g.reflections)),
             soon_hint(has.ray_tracing, L"The scene mirrored on glass, cars and wet ground (with ray tracing on)"), has.ray_tracing},
            {OPT_HUD, L"HD HUD", has.hd_hud ? on_off(g.hd_hud) : std::wstring(gpu ? L"NO PACK" : L"COMING SOON"),
             !has.hd_hud ? (gpu ? L"Needs a HUD pack: sheets hud_NN.png with their hud_NN.txt in textures/hud next to the game"
                                : L"Not with this graphics card: the HUD stays the arcade's")
             : g.hd_hud  ? L"Redrawn HUD: sharp letters, bullets, life and the game's screens"
                         : L"The arcade's original pixel HUD and screens", has.hd_hud},
            {OPT_FLASH, L"SHOT FLASH", on_off(g.shot_flash),
             g.shot_flash ? L"The whole screen flashes white for a moment at each shot, as on the cabinet"
                          : L"No white flash when you shoot: the picture stays as it is"},
            {OPT_ALPHA, L"ALPHA BLENDING", !gpu ? std::wstring(L"OFF") : on_off(g.alpha_blending),
             !gpu ? L"Needs the 3D drawn by the graphics card"
             : g.alpha_blending ? L"Shadows, glass and car windows half see-through and smooth, as the arcade's screen showed them"
                                : L"Shadows, glass and car windows on every other pixel, as the arcade drew them: a dot pattern its screen blurred into half see-through", gpu},
            {OPT_CUTOUTS, L"CUTOUT EDGES", !gpu ? std::wstring(L"SHARP") : g.cutouts ? L"SMOOTH" : L"SHARP",
             !gpu ? L"Needs the 3D drawn by the graphics card"
             : g.cutouts ? L"Trees, palms, fences and signs with smooth outlines, blended into what is behind them"
                         : L"Trees, palms, fences and signs cut out on whole pixels, as the arcade drew them: their outlines in steps", gpu},
            {OPT_FILTER, L"FILTER", g.smooth ? L"SMOOTH" : L"SHARP",
             g.smooth ? L"The picture stretched smoothly to the window"
                             : L"The picture stretched as it is: square, sharp pixels in the scores and the letters"},
            {OPT_VOLUME, L"VOLUME", std::to_wstring(settings.volume), L"Volume of the game: music, effects and voices"},
            {OPT_MUSIC, L"MUSIC", std::to_wstring(settings.music), L"The music's part of the volume: 0 plays the game without it"},
            {OPT_EFFECTS, L"EFFECTS", std::to_wstring(settings.effects), L"The part of the volume of the shots, the explosions and the voices"},
            {OPT_CONNECTED, L"GAMEPAD", connected,
             gamepads.empty() ? L"No gamepad found. Plug one in: it shows here as soon as the game sees it.  "
                                L"The mouse is player 1; the keys are in GUNS > PLAYER 1 KEYS and PLAYER 2 KEYS"
                              : L"Found: " + gamepads + L".  The stick moves the sight, A or RT shoots, B or LT reloads, START joins in or pauses",
             false},
            {OPT_PAD_PLAYER, L"GAMEPAD PLAYER", settings.pad_player == 1 ? L"PLAYER 1" : settings.pad_player == 2 ? L"PLAYER 2" : L"AUTO",
             settings.pad_player == 1 ? L"The first gamepad is player 1's gun, together with the mouse; a second one is player 2's"
             : settings.pad_player == 2 ? L"The first gamepad is player 2's gun: player 1 keeps the mouse; a second one is player 1's"
             : L"Alone, mouse and gamepad both aim for player 1. START pauses; on a gamepad nobody played with yet it joins in as player 2"},
            {OPT_MICE, L"SECOND MOUSE", !mice_available ? std::wstring(L"N/A") : on_off(settings.mice),
             !mice_available ? L"Only on Windows"
                             : L"A second mouse or light gun that shoots during a game is player 2's gun, and player 2 joins",
             mice_available},
            {OPT_GUN_TEST, L"GUN TEST", !mice_available ? std::wstring(L"N/A") : !settings.mice ? std::wstring(L"OFF") : std::wstring(L"OPEN..."),
             !mice_available  ? L"Only on Windows"
             : !settings.mice ? L"Turn SECOND MOUSE on first: then every mouse and light gun shows here"
                              : L"Every mouse and light gun Windows sees and what each one does; fire player 1's gun and then player 2's to keep them as those players' guns",
             mice_available && settings.mice},
            {OPT_EDGE_RELOAD, L"EDGE RELOAD", on_off(settings.edge_reload),
             settings.edge_reload ? L"A shot at the very edge of the picture reloads, as a light gun pointed off the screen.  The right or middle button "
                                    L"reloads too, unless PLAYER 1 / 2 KEYS gave it to a control"
                                  : L"A shot at the edge of the picture is a shot.  Only the right or middle button (or a gun's reload button) reloads, "
                                    L"unless PLAYER 1 / 2 KEYS gave it to a control"},
            {OPT_CROSSHAIR, L"CROSSHAIRS", on_off(settings.crosshair),
             settings.crosshair ? L"A sight shows where each gun aims" : L"No sights on the picture, as with the cabinet's light guns"},
            // (as Lost World's): the players' own pictures, crosshair.png and crosshair_p2.png beside the game
            {OPT_CROSS_STYLE, L"CROSSHAIR STYLE", settings.crosshair_style ? L"CUSTOM" : L"DEFAULT",
             !settings.crosshair_style ? L"The drawn sights.  CUSTOM shows your own pictures instead (crosshair.png and crosshair_p2.png beside the game)"
             : crosshair_own[0] || crosshair_own[1] ? L"Your own pictures (crosshair.png and crosshair_p2.png beside the game) in place of the drawn sights"
                                                    : L"Your own pictures in place of the drawn sights: choose one below (crosshair.png beside the game)",
             settings.crosshair},
            {OPT_CROSS_P1, L"PLAYER 1 PICTURE", crosshair_own[0] ? L"CHANGE PNG..." : L"CHOOSE PNG...",
             !crosshair_note[0].empty() ? crosshair_note[0]
             : crosshair_own[0] ? L"crosshair.png, beside the game, shown here at its size at 1080p.  Pick another PNG to change it"
                                : L"Pick a PNG for player 1's crosshair.  It is copied beside the game as crosshair.png, at its own size in pixels at 1080p",
             settings.crosshair},
            {OPT_CROSS_P2, L"PLAYER 2 PICTURE", crosshair_own[1] ? L"CHANGE PNG..." : L"CHOOSE PNG...",
             !crosshair_note[1].empty() ? crosshair_note[1]
             : crosshair_own[1] ? L"crosshair_p2.png, beside the game, shown here at its size at 1080p.  Pick another PNG to change it"
             : crosshair_own[0] ? L"Player 2 uses player 1's picture (shown here).  Pick a PNG to give player 2 their own (crosshair_p2.png)"
                                : L"Pick a PNG for player 2's crosshair (crosshair_p2.png).  Without one, player 2 uses player 1's picture",
             settings.crosshair},
            {OPT_PAD_SPEED, L"GAMEPAD SPEED", std::to_wstring(settings.pad_speed),
             L"How fast the gamepad's stick and the aiming keys (PLAYER 1 / 2 KEYS) move their sight"},
            {OPT_GUN_OUTPUTS, L"GUN OUTPUTS", on_off(settings.gun_outputs),
             !outputs_note.empty() ? outputs_note
             : settings.gun_outputs ? L"Recoil, hits, bullets and lives for Hook Of The Reaper or QMamehook (MAME network outputs, port 8000)"
                                    : L"Turn on for light gun recoil and rumble (GUN4IR, OpenFIRE, Sinden...) through Hook Of The Reaper or QMamehook"},
            {OPT_GUN_BORDER, L"WHITE BORDER", settings.gun_border ? std::to_wstring(settings.gun_border) + L"%" : std::wstring(L"OFF"),
             L"A white frame around the screen, over the game and the menus, for Sinden light guns (they find the screen by it).  "
             L"Its width is that share of the screen's height"},
            {OPT_LANGUAGE, L"LANGUAGE", settings.language ? L"JAPANESE" : L"ENGLISH",
             settings.language ? L"The texts as the Japanese cabinet shows them: stage names, reload hint, how to play, ranks"
                               : L"The texts of the export cabinets: stage names, reload hint, how to play and ranks in English"},
        };
        // KEYS AND BUTTONS: PLAYER 1 / 2 KEYS open their page (frontend_keys.cpp)
        for (int p = 0; p < 2; p++)
            all.push_back({p ? OPT_KEYS_OPEN_P2 : OPT_KEYS_OPEN_P1, p ? L"PLAYER 2 KEYS" : L"PLAYER 1 KEYS", L"CHANGE...",
                           std::wstring(p ? L"Player 2's" : L"Player 1's") +
                               L" own keys to aim, shoot, reload, put a coin in and start: keys of the keyboard, a joystick's "
                               L"buttons (a light gun's in gamepad mode) or a light gun's right, middle, 4 or 5 button.  " +
                               (p ? L"6 and 2" : L"5 and 1") + L" always work too",
                           !key_rows.empty()});
        std::vector<Item> list = {{TABS, L"", L"", pad_prompts ? L"LB / RB change the section" : L"Q / E or Tab change the section, or click one"}};
        for (const OptionTab& o : OPTION_TABS)   // the section's options in their order
            for (const Item& it : all)
                if (it.id == o.id && o.tab == tab_) list.push_back(it);
        list.push_back({BACK, L"BACK", L"", options_from_pause_ ? L"Return to the pause menu" : L"Return to the main menu"});
        return list;
    }
    case Screen::Records: {
        int got = 0;
        for (int64_t t : records.unlocked) got += t != 0;
        std::wstring summary = std::to_wstring(got) + L" of " + std::to_wstring(achievement_table().size()) +
                               L" achievements unlocked";
        std::vector<Item> list = {{TABS, L"", L"", summary}};
        for (const RecordRow& r : record_rows()) list.push_back({REC_ROW, r.label, r.value, r.detail, r.lit, r.group});
        list.push_back({BACK, L"BACK", L"", L"Return to the main menu"});
        return list;
    }
    default:
        return {};
    }
}

namespace {
// The entries of a side menu: out one after the other, gently then faster; in
// fast, slowing down all the way to the place. The menu coming up a little slower
constexpr double SLIDE_OUT_GAP = 0.035, SLIDE_OUT = 0.25, SLIDE_IN_GAP = 0.06, SLIDE_IN = 0.4;
constexpr double INTRO_GAP = 0.085, INTRO_IN = 0.55, INTRO_AFTER = 0.2, PAUSE_AFTER = 0.05;
}  // namespace

void Frontend::open(Screen s) {
    const Screen was = screen_;
    screen_ = s;
    selected_ = 0;
    scroll_ = 0;
    hovered_ = -1;
    drop_open_ = false;
    hit_.clear();
    dirty_ = true;
    slide_from_ = -1;
    slide_out_ = slide_intro_ = false;
    // A side menu coming up (not back from the settings): its entries in from the right edge
    if ((s == Screen::Main || s == Screen::Pause) && was != Screen::Options && was != Screen::Records) {
        slide_from_ = now_seconds() + (s == Screen::Main ? INTRO_AFTER : PAUSE_AFTER);
        slide_intro_ = true;
    }
}

// ---- The logo at launch (after Sega Rally 2's) ----

namespace {
constexpr double SPLASH_GAP = 0.25;    // black before it
constexpr double SPLASH_IN = 0.7;      // fading in
constexpr double SPLASH_HOLD = 1.8;    // the picture on screen
constexpr double SPLASH_OUT = 0.7;     // fading out
constexpr double SPLASH_SKIP = 0.25;   // fading out when hurried
}  // namespace

void Frontend::open_splash() {
    for (const std::string& p : {std::string("third_party/menu/splash_snicolast.mp4"), res_dir_ + "/menu/splash_snicolast.mp4"})
        if (video_.open(p)) break;
    open(Screen::Splash);
    splash_from_ = now_seconds();
    skip_from_ = video_end_ = -1;
    video_level_ = 0;
    video_on_ = video_.is_open();
    if (video_on_) {
        video_.set_volume(float(settings.volume) / 10.0f);
        video_.play();
    } else if (splash_pic_.w <= 0) open(Screen::Main);   // no logo at all
}

void Frontend::skip_splash() {
    if (skip_from_ >= 0) return;
    if (video_on_) {   // picture and sound fade out together, unless it is going anyway
        if (video_end_ < 0) skip_level_ = video_level_, skip_from_ = now_seconds();
        return;
    }
    const double t = now_seconds() - splash_from_;
    if (t >= SPLASH_GAP + SPLASH_IN + SPLASH_HOLD) return;   // fading out anyway
    skip_level_ = float(std::clamp((t - SPLASH_GAP) / SPLASH_IN, 0.0, 1.0));
    skip_from_ = now_seconds();
}

namespace {
uint32_t towards_black(uint32_t c, uint32_t k) {   // k of 256, opaque
    if (k >= 256) return c | 0xFF000000u;
    return 0xFF000000u | ((((c & 0xFF00FFu) * k) >> 8) & 0xFF00FFu) | ((((c & 0x00FF00u) * k) >> 8) & 0x00FF00u);
}
}  // namespace

// The picture as big as fits the window, white around it (its own background),
// in from black, held, out to black
bool Frontend::draw_splash(std::vector<uint32_t>& out) {
    if (video_on_) return draw_splash_video(out);
    const double now = now_seconds(), t = now - splash_from_;
    float level;
    if (skip_from_ >= 0) {
        const double k = (now - skip_from_) / SPLASH_SKIP;
        if (k >= 1) return false;
        level = skip_level_ * float(1 - k);
    } else {
        const double out_at = SPLASH_GAP + SPLASH_IN + SPLASH_HOLD;
        if (t >= out_at + SPLASH_OUT) return false;
        level = float(std::clamp(std::min((t - SPLASH_GAP) / SPLASH_IN, 1 - (t - out_at) / SPLASH_OUT), 0.0, 1.0));
    }
    const Picture& p = splash_pic_;
    if (splash_px_w_ != w_ || splash_px_h_ != h_) {
        splash_px_.assign(size_t(w_) * h_, 0xFFFFFFFFu);
        const float sc = std::min(float(w_) / p.w, float(h_) / p.h);
        const int pw = std::max(1, int(p.w * sc + 0.5f)), ph = std::max(1, int(p.h * sc + 0.5f));
        const int x0 = (w_ - pw) / 2, y0 = (h_ - ph) / 2;
        px_ = splash_px_.data();
        sprite(p, x0, y0, pw, ph);
        splash_px_w_ = w_, splash_px_h_ = h_;
    }
    out.resize(splash_px_.size());
    const uint32_t k = uint32_t(level * 256 + 0.5f);
    for (size_t i = 0; i < out.size(); i++) out[i] = towards_black(splash_px_[i], k);
    px_ = out.data();
    return true;
}

// The video: in from black as it starts, played to the end (Windows plays its
// sound), its last picture faded out. Hurried: picture and sound fade out together
bool Frontend::draw_splash_video(std::vector<uint32_t>& out) {
    const double now = now_seconds(), t = now - splash_from_;
    if (video_.failed() || (t > 5 && video_.position() <= 0)) return false;   // it will not play: to the menu
    if (video_end_ < 0 && video_.ended()) video_end_ = now;
    float level = float(std::clamp(t / SPLASH_IN, 0.0, 1.0));
    if (skip_from_ >= 0) {
        const double k = std::min((now - skip_from_) / SPLASH_SKIP, 1.0);
        if (k >= 1) return false;
        level = skip_level_ * float(1 - k);
        video_.set_volume(float(settings.volume) / 10.0f * float(1 - k));
    } else if (video_end_ >= 0) {
        const double k = (now - video_end_) / SPLASH_OUT;
        if (k >= 1) return false;
        level = std::min(level, float(1 - k));
    }
    video_level_ = level;
    out.assign(size_t(w_) * h_, 0xFF000000u);
    px_ = out.data();
    int vw = 0, vh = 0;
    if (!video_.size(vw, vh)) return true;   // still loading: black
    const float sc = std::min(float(w_) / vw, float(h_) / vh);
    const int pw = std::max(1, int(vw * sc + 0.5f)), ph = std::max(1, int(vh * sc + 0.5f));
    const bool resized = pw != video_pw_ || ph != video_ph_;
    if (video_.frame(pw, ph, video_px_, resized)) video_pw_ = pw, video_ph_ = ph;
    if (video_px_.size() != size_t(video_pw_) * video_ph_ || video_pw_ <= 0 || video_pw_ > w_ || video_ph_ > h_) return true;
    const uint32_t k = uint32_t(level * 256 + 0.5f);
    const uint32_t around = towards_black(video_px_[size_t(video_pw_) / 2], k);   // the middle of its top edge: its background
    const int x0 = (w_ - video_pw_) / 2, y0 = (h_ - video_ph_) / 2;
    for (int y = 0; y < h_; y++) {
        uint32_t* row = &out[size_t(y) * w_];
        if (y < y0 || y >= y0 + video_ph_) { std::fill(row, row + w_, around); continue; }
        const uint32_t* src = &video_px_[size_t(y - y0) * video_pw_];
        std::fill(row, row + x0, around);
        for (int x = 0; x < video_pw_; x++) row[x0 + x] = towards_black(src[x], k);
        std::fill(row + x0 + video_pw_, row + w_, around);
    }
    return true;
}

void Frontend::select(int index) {
    if (index != selected_) dirty_ = true;
    selected_ = index;
}

// ANTI-ALIASING's values in their order (only the modes this build has, OFF always)
static const int AA_ORDER[FrontendSettings::Aa::COUNT] = {
    FrontendSettings::Aa::OFF, FrontendSettings::Aa::FXAA, FrontendSettings::Aa::MSAA, FrontendSettings::Aa::DLAA,
    FrontendSettings::Aa::DLSS_QUALITY, FrontendSettings::Aa::DLSS_BALANCED, FrontendSettings::Aa::DLSS_PERFORMANCE,
    FrontendSettings::Aa::DLSS_ULTRA};

void Frontend::activate(const Item& it, int dir) {
    dirty_ = true;
    FrontendSettings::Look& g = settings.cur();
    switch (it.id) {
    case PLAY: push(Action::Play); break;
    case DEBUG: open(Screen::Debug); debug_clamp(); selected_ = index_of(DEBUG_START); break;
    case DEBUG_STAGE: case DEBUG_AREA: case DEBUG_WAVE: case DEBUG_INVINCIBLE: debug_step(it.id, dir); break;
    case DEBUG_START: debug_clamp(); push(Action::StartDebug); break;
    case OPTIONS: options_from_pause_ = false; tab_ = 0; slide_to(Screen::Options, 1); break;
    case RECORDS: options_from_pause_ = false; tab_ = 0; slide_to(Screen::Records, 1); break;
    case REC_ROW: break;   // a record: nothing to change
    case QUIT: case PAUSE_QUIT: push(Action::Quit); break;
    case PAUSE_RESTORE: settings.look[1] = FrontendSettings::Look::arcade(); push(Action::SettingsChanged); break;
    case PC_EDITION: settings.experience = 0; push(Action::SettingsChanged); push(Action::Restart); break;
    case OPT_EXPERIENCE: settings.experience ^= 1; push(Action::SettingsChanged); break;
    case OPT_ASPECT:
        if (has.widescreen) g.aspect = (g.aspect + dir + FrontendSettings::ASPECT_COUNT) % FrontendSettings::ASPECT_COUNT;
        push(Action::SettingsChanged);
        break;
    case OPT_AA: {   // (AA_ORDER)
        using Aa = FrontendSettings::Aa;
        int at = 0;
        while (at < Aa::COUNT && AA_ORDER[at] != std::clamp(g.aa, 0, Aa::COUNT - 1)) at++;
        for (int k = 0; k < Aa::COUNT; k++) {
            at = (at % Aa::COUNT + dir + Aa::COUNT) % Aa::COUNT;
            g.aa = AA_ORDER[at];
            if (aa_available(g.aa)) break;
        }
        push(Action::SettingsChanged);
        break;
    }
    case OPT_SAT: g.saturation = std::clamp(g.saturation + dir * 10, 0, 200); push(Action::SettingsChanged); break;
    case OPT_GAMMA: g.gamma = std::clamp(g.gamma + dir * 5, 50, 150); push(Action::SettingsChanged); break;
    case OPT_MSAA: {   // 2X, 4X, 8X: the ones the card does
        int n = msaa_samples(g.msaa, unsigned(has.msaa_counts));
        for (int k = 0; k < 3; k++) {
            n = dir > 0 ? (n >= 8 ? 2 : n * 2) : (n <= 2 ? 8 : n / 2);
            if (has.msaa_counts & n) break;
        }
        g.msaa = n;
        push(Action::SettingsChanged);
        break;
    }
    case OPT_SHARPEN: g.sharpen = !g.sharpen; push(Action::SettingsChanged); break;
    case OPT_SUN: g.sun = !g.sun; push(Action::SettingsChanged); break;
    case OPT_SHADOWS: g.shadows = !g.shadows; push(Action::SettingsChanged); break;
    case OPT_HDR: g.hdr = !g.hdr; push(Action::SettingsChanged); break;
    case OPT_AO: g.ao = !g.ao; push(Action::SettingsChanged); break;
    case OPT_BLOOM: g.bloom = (g.bloom + dir + 4) % 4; push(Action::SettingsChanged); break;
    case OPT_RT: g.ray_tracing = (g.ray_tracing + dir + 3) % 3; push(Action::SettingsChanged); break;
    case OPT_REFLECT: g.reflections = !g.reflections; push(Action::SettingsChanged); break;
    case OPT_HUD: g.hd_hud = !g.hd_hud; push(Action::SettingsChanged); break;
    case OPT_FLASH: g.shot_flash = !g.shot_flash; push(Action::SettingsChanged); break;
    case OPT_ALPHA: g.alpha_blending = !g.alpha_blending; push(Action::SettingsChanged); break;
    case OPT_CUTOUTS: g.cutouts = !g.cutouts; push(Action::SettingsChanged); break;
    case OPT_MOTION: g.motion = !g.motion; push(Action::SettingsChanged); break;
    case QUIT_TO_MENU: push(Action::QuitToMenu); break;
    case BACK: back(); break;
    case RESUME: push(Action::Resume); break;
    case SETTINGS: options_from_pause_ = true; tab_ = 0; slide_to(Screen::Options, 1); break;
    case OPT_DISPLAY:   // applied at once (the window)
        settings.display_mode = (settings.display_mode + dir + FrontendSettings::Mode::COUNT) % FrontendSettings::Mode::COUNT;
        push(Action::DisplayChanged);
        break;
    case OPT_RESOLUTION: {
        if (settings.display_mode == FrontendSettings::Mode::BORDERLESS || resolutions.empty()) break;
        int n = int(resolutions.size()), i = (resolution_index() + dir + n) % n;   // the next mode of the monitor's list
        settings.res_w = resolutions[size_t(i)].first;   // applied at once
        settings.res_h = resolutions[size_t(i)].second;
        push(Action::DisplayChanged);
        break;
    }
    case OPT_VSYNC: settings.vsync = !settings.vsync; push(Action::SettingsChanged); break;
    case OPT_SYNC: settings.sync_monitor = !settings.sync_monitor; push(Action::SettingsChanged); break;
    case OPT_SCALE:   // AUTO, then 1 to 6 times the board's
        if (gpu) g.scale_3d = (std::clamp(g.scale_3d, 0, 6) + dir + 7) % 7;
        push(Action::SettingsChanged);
        break;
    case OPT_FILTER: g.smooth = !g.smooth; push(Action::SettingsChanged); break;
    case OPT_VOLUME: case OPT_MUSIC: case OPT_EFFECTS: {
        int& v = it.id == OPT_VOLUME ? settings.volume : it.id == OPT_MUSIC ? settings.music : settings.effects;
        v = dir > 0 && v == 10 && wrap_ ? 0 : std::clamp(v + dir, 0, 10);
        push(Action::SettingsChanged);
        break;
    }
    case OPT_CONNECTED: break;   // shows what is plugged in, nothing to change
    case OPT_PAD_PLAYER: settings.pad_player = (settings.pad_player + 1) % 3; push(Action::SettingsChanged); break;
    case OPT_MICE:
        if (mice_available) settings.mice = !settings.mice;
        push(Action::SettingsChanged);
        break;
    case OPT_GUN_TEST: if (settings.mice) { open(Screen::GunTest); gun_step_ = 0; } break;
    case OPT_EDGE_RELOAD: settings.edge_reload = !settings.edge_reload; push(Action::SettingsChanged); break;
    case OPT_LANGUAGE: settings.language ^= 1; push(Action::SettingsChanged); break;
    case OPT_GUN_OUTPUTS: settings.gun_outputs = !settings.gun_outputs; push(Action::SettingsChanged); break;
    case OPT_CROSSHAIR: settings.crosshair = !settings.crosshair; push(Action::SettingsChanged); break;
    case OPT_CROSS_STYLE: settings.crosshair_style ^= 1; push(Action::SettingsChanged); break;
    case OPT_CROSS_P1:
    case OPT_CROSS_P2:   // the system's file dialog (the window); a picture picked is also shown from then on
        crosshair_pick = it.id == OPT_CROSS_P2 ? 1 : 0;
        push(Action::PickCrosshair);
        break;
    case OPT_KEYS_OPEN_P1: case OPT_KEYS_OPEN_P2: open_keys(it.id == OPT_KEYS_OPEN_P2 ? 1 : 0); break;
    case OPT_GUN_BORDER:   // OFF, 1..5 %; a click past the top starts again from OFF
        settings.gun_border = dir > 0 && settings.gun_border >= 5 && wrap_ ? 0 : std::clamp(settings.gun_border + dir, 0, 5);
        push(Action::SettingsChanged);
        break;
    case OPT_PAD_SPEED:
        settings.pad_speed = dir > 0 && settings.pad_speed == 10 && wrap_ ? 1 : std::clamp(settings.pad_speed + dir, 1, 10);
        push(Action::SettingsChanged);
        break;
    default: break;
    }
}

void Frontend::debug_clamp() {
    FrontendSettings& s = settings;
    s.debug_stage = std::clamp(s.debug_stage, 0, 2);
    s.debug_area = std::clamp(s.debug_area, 0, 2);
    while (s.debug_area > 0 && debug_waves[s.debug_stage][s.debug_area] <= 0) s.debug_area--;
    s.debug_wave = std::clamp(s.debug_wave, 0, std::max(1, debug_waves[s.debug_stage][s.debug_area]) - 1);
}

// LEFT / RIGHT (ENTER: on) on a DEBUG row, round the ends
void Frontend::debug_step(Id id, int dir) {
    FrontendSettings& s = settings;
    debug_clamp();
    if (id == DEBUG_STAGE) s.debug_stage = (s.debug_stage + dir + 3) % 3, s.debug_area = 0, s.debug_wave = 0;
    else if (id == DEBUG_AREA) {
        int areas = 0;
        while (areas < 3 && debug_waves[s.debug_stage][areas] > 0) areas++;
        s.debug_area = (s.debug_area + dir + std::max(areas, 1)) % std::max(areas, 1);
        s.debug_wave = 0;
    } else if (id == DEBUG_WAVE) {
        const int n = std::max(1, debug_waves[s.debug_stage][s.debug_area]);
        s.debug_wave = (s.debug_wave + dir + n) % n;
    } else if (id == DEBUG_INVINCIBLE) s.debug_invincible = !s.debug_invincible;
    debug_clamp();
    dirty_ = true;
}

int Frontend::index_of(Id id) const {
    std::vector<Item> list = items();
    for (size_t i = 0; i < list.size(); i++)
        if (list[i].id == id) return int(i);
    return 0;
}

void Frontend::back() {
    switch (screen_) {
    case Screen::Options:
        if (!options_from_pause_ && settings.experience != settings.running) { push(Action::Restart); break; }   // the other EXPERIENCE: now
        open(options_from_pause_ ? Screen::Pause : Screen::Main);
        selected_ = index_of(options_from_pause_ ? SETTINGS : OPTIONS);   // where the options were opened from
        slide_from_ = now_seconds();   // the side menu's entries in from the right again
        slide_out_ = slide_intro_ = false;
        break;
    case Screen::Records:
        open(Screen::Main);
        selected_ = index_of(RECORDS);
        slide_from_ = now_seconds();   // the main menu's entries in from the right again
        slide_out_ = slide_intro_ = false;
        break;
    case Screen::Pause: push(Action::Resume); break;
    case Screen::Main: selected_ = index_of(QUIT); dirty_ = true; break;
    case Screen::Debug: open(Screen::Main); selected_ = index_of(DEBUG); slide_from_ = -1; slide_intro_ = false; break;
    case Screen::GunTest:   // onto its row in GUNS
    case Screen::Keys: {
        const Id row = screen_ == Screen::GunTest ? OPT_GUN_TEST : keys_player_ ? OPT_KEYS_OPEN_P2 : OPT_KEYS_OPEN_P1;
        if (screen_ == Screen::Keys && key_listen >= 0) push(Action::BindCancel);
        tab_ = GUNS_TAB;
        open(Screen::Options);
        selected_ = index_of(row);
        break;
    }
    default: break;
    }
}

bool Frontend::key(MenuKey k) {
    if (!active()) return false;
    if (splash()) { skip_splash(); return true; }
    if (slide_from_ >= 0) finish_slide();   // the entries moving: in place at once, and the key does its job
    if (drop_open_) return drop_key(k);
    if (screen_ == Screen::Keys) return keys_key(k);
    if (screen_ == Screen::GunTest) {
        switch (k) {
        case MenuKey::Enter:   // pick the guns again, player 1's first
            if (!gun_step_) gun_step_ = 1;
            break;
        case MenuKey::Reset:   // back to the first and second gun to fire
            if (gun_step_ || (settings.gun_p1.empty() && settings.gun_p2.empty())) break;
            settings.gun_p1.clear(), settings.gun_p2.clear();
            push(Action::SettingsChanged);
            break;
        case MenuKey::Back:
            if (gun_step_ == 2) push(Action::SettingsChanged);   // only player 1's gun
            if (gun_step_) gun_step_ = 0;
            else back();
            break;
        default: return true;
        }
        dirty_ = true;
        return true;
    }
    auto list = items();
    int n = int(list.size());
    if (n == 0) return true;
    selected_ = std::clamp(selected_, 0, n - 1);
    if (screen_ == Screen::Options && k == MenuKey::Enter && list[selected_].id > OPT_FIRST && list[selected_].enabled &&
        open_drop(list[selected_].id))   // its list
        return true;
    bool option_row = list[selected_].id > OPT_FIRST || debug_choice(list[selected_].id);
    bool tabs_row = list[selected_].id == TABS;
    bool keys_row = list[selected_].id == OPT_KEYS_OPEN_P1 || list[selected_].id == OPT_KEYS_OPEN_P2;   // (only ENTER opens its page)
    if (screen_ == Screen::Records) switch (k) {   // sections and rows as on the settings page; nothing to change
        case MenuKey::TabPrev: case MenuKey::PageUp: case MenuKey::Left: set_tab(tab_ - 1); return true;
        case MenuKey::TabNext: case MenuKey::PageDown: case MenuKey::Right: set_tab(tab_ + 1); return true;
        case MenuKey::Up: if (n > 1) select(selected_ <= 1 ? n - 1 : selected_ - 1); return true;
        case MenuKey::Down: if (n > 1) select(selected_ >= n - 1 ? 1 : selected_ + 1); return true;
        case MenuKey::Enter: if (selected_ == n - 1) back(); return true;
        case MenuKey::Back: back(); return true;
        default: return true;
        }
    if (screen_ == Screen::Options) switch (k) {
        case MenuKey::TabPrev: case MenuKey::PageUp: set_tab(tab_ - 1); return true;
        case MenuKey::TabNext: case MenuKey::PageDown: set_tab(tab_ + 1); return true;
        // the rows: the column of sections is not one of them
        case MenuKey::Up: if (n > 1) select(selected_ <= 1 ? n - 1 : selected_ - 1); return true;
        case MenuKey::Down: if (n > 1) select(selected_ >= n - 1 ? 1 : selected_ + 1); return true;
        default: break;
        }
    switch (k) {
    case MenuKey::Up: select((selected_ + n - 1) % n); return true;
    case MenuKey::Down: select((selected_ + 1) % n); return true;
    case MenuKey::Left:
        if (tabs_row) set_tab(tab_ - 1);
        else if (option_row && list[selected_].enabled && !keys_row) activate(list[selected_], -1);
        return true;
    case MenuKey::Right:
        if (tabs_row) set_tab(tab_ + 1);
        else if (option_row && list[selected_].enabled && !keys_row) activate(list[selected_], +1);
        return true;
    case MenuKey::Enter:
        hovered_ = -1;
        if (list[selected_].enabled) activate(list[selected_], +1);
        return true;
    case MenuKey::Back: back(); return true;
    default: return true;
    }
}

void Frontend::mouse_move(int x, int y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (splash() || screen_ == Screen::GunTest) return;
    if (screen_ == Screen::Keys) { keys_hover(x, y); return; }
    if (slide_from_ >= 0) return;
    int hit = -1;
    for (size_t i = 0; i < hit_.size(); i++)
        if (hit_[i].has(x, y)) hit = int(i);
    if (hit >= 0) select(hit);
    if (hit != hovered_ && page()) dirty_ = true;
    hovered_ = hit;
}

void Frontend::click(int x, int y) {
    if (!active()) return;
    if (splash()) { skip_splash(); return; }
    if (slide_from_ >= 0) finish_slide();
    if (screen_ == Screen::GunTest) {   // the guns fire at it: only BACK, and not while picking them
        if (!gun_step_ && back_rect_.has(x, y)) back();
        return;
    }
    if (screen_ == Screen::Keys) { keys_click(x, y); return; }
    if (drop_open_) {   // a value, or away from the list: closed
        for (int k = 0; k < int(drop_rects_.size()); k++)
            if (drop_rects_[k].has(x, y)) { drop_pick(drop_top_ + k); return; }
        drop_open_ = false;
        drop_.clear();
        dirty_ = true;
        return;
    }
    if (more_up_.has(x, y) || more_down_.has(x, y)) {   // the scroll arrows of a long section
        int n = int(items().size());
        int k = std::clamp(selected_ - 1, 0, n - 3) + (more_up_.has(x, y) ? -1 : 1);
        select(1 + std::clamp(k, 0, n - 3));
        return;
    }
    mouse_move(x, y);
    auto list = items();
    if (hovered_ < 0 || hovered_ >= int(list.size()) || !list[hovered_].enabled) return;
    if (list[hovered_].id == TABS) {   // the section under the pointer
        for (int t = 0; t < int(tab_rects_.size()); t++)
            if (tab_rects_[t].has(x, y)) set_tab(t);
        return;
    }
    // Option rows: the arrows step down and up; anywhere else the list of values
    // opens (a row without one steps up and wraps around)
    int dir = 0;
    if (hovered_ < int(values_.size()) && values_[hovered_].left >= 0) {
        const ValueArea& v = values_[size_t(hovered_)];
        if (x >= v.left && x < v.value) dir = -1;
        else if (x >= v.right) dir = +1;
    }
    if (dir == 0 && screen_ == Screen::Options && list[hovered_].id > OPT_FIRST) {
        select(hovered_);
        if (open_drop(list[hovered_].id)) return;
    }
    wrap_ = dir == 0;
    activate(list[hovered_], dir == 0 ? +1 : dir);
    wrap_ = false;
}

void Frontend::wheel(int x, int y, int delta) {
    if (!active() || delta == 0 || screen_ == Screen::GunTest) return;
    if (screen_ == Screen::Keys) { if (key_listen < 0) keys_key(delta > 0 ? MenuKey::Up : MenuKey::Down); return; }
    if (drop_open_) {
        drop_key(delta > 0 ? MenuKey::Up : MenuKey::Down);
        return;
    }
    mouse_move(x, y);
    auto list = items();
    bool on_value = hovered_ >= 0 && hovered_ < int(values_.size()) && values_[hovered_].left >= 0 && x >= values_[hovered_].left;
    bool scrolls = page() && options_scroll_;
    if (hovered_ >= 0 && hovered_ < int(list.size()) && list[hovered_].id > OPT_FIRST && list[hovered_].enabled && (on_value || !scrolls)) {
        int keep = hovered_;   // over a value: change it
        hovered_ = -1;         // no wrap-around from the wheel
        activate(list[keep], delta > 0 ? +1 : -1);
        hovered_ = keep;
    } else if (scrolls) {   // a long section, away from the values: scroll the list
        int k = std::clamp(selected_ - 1, 0, int(list.size()) - 3) + (delta > 0 ? -1 : 1);
        select(1 + std::clamp(k, 0, int(list.size()) - 3));
    }
}

std::vector<Frontend::Action> Frontend::take_actions() {
    std::vector<Action> a;
    a.swap(actions_);
    return a;
}

// ---- RECORDS (as Sega Rally 2's) ----

namespace {

std::wstring grouped(int64_t v) {   // 12,345
    std::wstring d = std::to_wstring(v < 0 ? -v : v), r;
    for (size_t i = 0; i < d.size(); i++) {
        if (i && (d.size() - i) % 3 == 0) r += L',';
        r += d[i];
    }
    return v < 0 ? L"-" + r : r;
}

std::wstring hours(int64_t frames) {   // 3 H 05 MIN
    int64_t m = int64_t(double(frames) / STAT_FRAME_HZ / 60);
    wchar_t b[32];
    swprintf(b, 32, L"%lld H %02lld MIN", (long long)(m / 60), (long long)(m % 60));
    return b;
}

std::wstring stage_time(int64_t frames) {   // 4'05": a stage from its start to its last enemy
    if (frames <= 0) return L"-";
    int64_t s = int64_t(double(frames) / STAT_FRAME_HZ);
    wchar_t b[32];
    swprintf(b, 32, L"%lld'%02lld\"", (long long)(s / 60), (long long)(s % 60));
    return b;
}

std::wstring percent(int64_t part, int64_t whole) {   // as the results screen's ACCURACY: whole percents, rounded down
    return whole > 0 ? std::to_wstring(part * 100 / whole) + L"%" : L"-";
}

}  // namespace

std::vector<Frontend::RecordRow> Frontend::record_rows() const {
    std::vector<RecordRow> rows;
    const Stats& s = records.stats;
    if (tab_ == 0) {   // achievements: unlocked first (newest on top), then the rest in the table's order
        const auto& table = achievement_table();
        std::vector<int> order(table.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = int(i);
        auto when = [&](int i) { return size_t(i) < records.unlocked.size() ? records.unlocked[size_t(i)] : 0; };
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            return (when(a) != 0) != (when(b) != 0) ? when(a) != 0 : when(a) > when(b);
        });
        for (int i : order) {
            const AchievementInfo& a = table[size_t(i)];
            RecordRow r{a.name, a.text, L"", when(i) != 0, when(i) != 0 ? 0 : 1};
            if (r.lit) {
                time_t t = time_t(when(i));
                wchar_t b[32];
                wcsftime(b, 32, L"%d %b %Y", localtime(&t));
                r.value = b;
            } else if (a.goal > 1) {
                int64_t p = achievement_progress(s, i);
                r.value = std::string(a.key) == "veteran"
                              ? std::to_wstring(int(double(p) / STAT_FRAME_HZ / 3600)) + L" / 5 H"
                              : grouped(p) + L" / " + grouped(a.goal);
            } else {
                r.value = L"LOCKED";
            }
            rows.push_back(r);
        }
        return rows;
    }
    int group = 2;   // TOTALS, then BEST STAGES
    auto row = [&](const std::wstring& label, const std::wstring& value, const std::wstring& detail = L"") {
        rows.push_back({label, detail, value, true, group});
    };
    row(L"GAMES PLAYED", grouped(s.games), s.continues ? L"With " + grouped(s.continues) + L" continues" : L"");
    row(L"TIME PLAYED", hours(s.play_frames));
    row(L"GAMES FINISHED", grouped(s.games_finished),
        L"All three FILES and the final stage.  " + grouped(s.one_credit_finishes) + L" of them on one credit");
    row(L"BEST SCORE", grouped(s.best_score));
    row(L"CRIMINALS TAKEN DOWN", grouped(s.kills));
    row(L"ACCURACY", percent(s.hits, s.shots), grouped(s.hits) + L" hits of " + grouped(s.shots) + L" shots, as the results screens count them");
    row(L"JUSTICE SHOTS", grouped(s.justice), L"The weapon shot out of a criminal's hand");
    row(L"3 POINT SHOTS", grouped(s.three_point), L"The same criminal hit three times in a row");
    row(L"CIVILIANS SHOT", grouped(s.civilians));
    row(L"LIVES LOST", grouped(s.lives_lost));
    group = 3;
    for (int i = 0; i < STAT_STAGES; i++) {
        const Stats::Stage& st = s.stage[i];
        std::wstring detail = st.clears ? L"Cleared " + grouped(st.clears) + (st.clears == 1 ? L" time" : L" times") +
                                              L",  fastest " + stage_time(st.best_frames)
                                        : L"Not cleared yet";
        if (i < 3) row(STAT_STAGE_NAMES[i], st.best_accuracy >= 0 ? std::to_wstring(st.best_accuracy / 10) + L"%" : L"-",
                       L"Best accuracy.  " + detail);
        else row(STAT_STAGE_NAMES[i], stage_time(st.best_frames), detail);   // (no hits counted there)
    }
    return rows;
}

// ---- The achievement notice (as Sega Rally 2's AchievementToast, in this menu's look) ----

toast_motion::Box Frontend::draw_toast(const std::wstring& name, const std::wstring& what, int win_w, int win_h,
                                       std::vector<uint32_t>& out) {
    toast_motion::Box b;
    if (win_w <= 0 || win_h <= 0) return b;
    uint32_t* const keep_px = px_;   // (the menu's own picture and scale as they were)
    const int keep_w = w_, keep_h = h_;
    const float keep_u = u_;
    u_ = std::min(win_h / 1080.0f, win_w / 1440.0f);
    auto U = [&](float v) { return std::max(1, int(v * u_ + 0.5f)); };
    const int title_px = U(46), text_px = U(28), label_px = U(22);
    const int inner = std::max({measure(TITLE, title_px, name), measure(ITEM, text_px, what), U(300)});
    const int pw = inner + U(56), ph = U(170), m = U(14);   // the panel, and room around it for the shadows
    b.w = pw + 2 * m, b.h = ph + 2 * m;
    b.px0 = m, b.py0 = m, b.px1 = m + pw, b.py1 = m + ph;
    b.bar = U(8);
    b.rest_x = win_w - U(40) - pw - m, b.rest_y = win_h - U(48) - ph - m;
    b.slide = pw + U(60) + m;
    out.assign(size_t(b.w) * b.h, 0);
    px_ = out.data(), w_ = b.w, h_ = b.h;
    const int x0 = b.px0, y0 = b.py0, x1 = b.px1, y1 = b.py1, th = std::max(1, U(3));
    fill(x0 + U(4), y0 + U(6), x1 + U(4), y1 + U(6), 0x000000, 0.35f);   // a soft drop shadow
    fill(x0, y0, x1, y1, PANEL, 0.9f);
    fill(x0, y0, x1, y0 + th, ACCENT_BRIGHT, 0.85f);
    fill(x0, y1 - th, x1, y1, ACCENT_BRIGHT, 0.85f);
    fill(x1 - th, y0, x1, y1, ACCENT_BRIGHT, 0.35f);
    // the accent bar at the left: the patrol car's light, red over blue (it flashes white as it lands)
    fill(x0, y0, x0 + b.bar, (y0 + y1) / 2, SIREN_RED, 0.95f);
    fill(x0, (y0 + y1) / 2, x0 + b.bar, y1, SIREN_BLUE, 0.95f);
    const int x = x0 + U(32);
    text(ITEM, label_px, L"ACHIEVEMENT UNLOCKED", x, y0 + U(18), 0, {ACCENT_BRIGHT, ACCENT_BRIGHT});
    text(TITLE, title_px, name, x, y0 + U(50), 0, {GOLD_TOP, GOLD_BOTTOM, EDGE, std::max(1, U(2)), 1, U(3)});
    text(ITEM, text_px, what, x, y0 + U(114), 0, {PALE_TOP, PALE_BOTTOM, 0, 0, 1, U(2)});
    px_ = keep_px, w_ = keep_w, h_ = keep_h, u_ = keep_u;
    return b;
}

// ---- A setting's list of values ----

int Frontend::resolution_index() const {
    int n = int(resolutions.size());
    const bool windowed = settings.display_mode == FrontendSettings::Mode::WINDOW;
    int cw = settings.res_w > 0 ? settings.res_w : windowed ? client_w : desktop_w;
    int ch = settings.res_w > 0 ? settings.res_h : windowed ? client_h : desktop_h;
    int best = 0;
    for (int k = 1; k < n; k++)
        if (std::abs(resolutions[size_t(k)].first - cw) + std::abs(resolutions[size_t(k)].second - ch) <
            std::abs(resolutions[size_t(best)].first - cw) + std::abs(resolutions[size_t(best)].second - ch))
            best = k;
    return best;
}

bool Frontend::first_value(Id id) {
    FrontendSettings& s = settings;
    FrontendSettings::Look& g = s.cur();
    switch (id) {
    case OPT_EXPERIENCE: s.experience = 0; break;
    case OPT_DISPLAY: s.display_mode = FrontendSettings::Mode::WINDOW; break;
    case OPT_ASPECT: g.aspect = FrontendSettings::AspectId::AUTO; break;
    case OPT_VSYNC: s.vsync = true; break;
    case OPT_SYNC: s.sync_monitor = false; break;
    case OPT_SCALE: g.scale_3d = 0; break;
    case OPT_MOTION: g.motion = true; break;
    case OPT_FILTER: g.smooth = true; break;
    case OPT_AA: g.aa = AA_ORDER[0]; break;
    case OPT_MSAA: g.msaa = 2; break;
    case OPT_SAT: g.saturation = 0; break;
    case OPT_GAMMA: g.gamma = 50; break;
    case OPT_SHARPEN: g.sharpen = true; break;
    case OPT_SUN: g.sun = true; break;
    case OPT_SHADOWS: g.shadows = true; break;
    case OPT_HDR: g.hdr = true; break;
    case OPT_AO: g.ao = true; break;
    case OPT_BLOOM: g.bloom = 0; break;
    case OPT_RT: g.ray_tracing = 0; break;
    case OPT_REFLECT: g.reflections = true; break;
    case OPT_HUD: g.hd_hud = true; break;
    case OPT_FLASH: g.shot_flash = true; break;
    case OPT_ALPHA: g.alpha_blending = true; break;
    case OPT_CUTOUTS: g.cutouts = true; break;
    case OPT_VOLUME: s.volume = 0; break;
    case OPT_MUSIC: s.music = 0; break;
    case OPT_EFFECTS: s.effects = 0; break;
    case OPT_PAD_PLAYER: s.pad_player = 0; break;
    case OPT_MICE: s.mice = true; break;
    case OPT_EDGE_RELOAD: s.edge_reload = true; break;
    case OPT_LANGUAGE: s.language = 0; break;
    case OPT_CROSSHAIR: s.crosshair = true; break;
    case OPT_CROSS_STYLE: s.crosshair_style = 0; break;
    case OPT_PAD_SPEED: s.pad_speed = 1; break;
    case OPT_GUN_OUTPUTS: s.gun_outputs = true; break;
    case OPT_GUN_BORDER: s.gun_border = 0; break;
    default: return false;   // GAMEPAD shows what is plugged in, GUN TEST opens a page, PLAYER 1 / 2 PICTURE the file dialog
    }
    return true;
}

bool Frontend::open_drop(Id id) {
    auto value_of = [&] {   // the row's value as its row shows it
        for (const Item& it : items())
            if (it.id == id) return it.value;
        return std::wstring();
    };
    drop_.clear();
    drop_in_use_ = -1;
    if (id == OPT_RESOLUTION) {
        if (settings.display_mode == FrontendSettings::Mode::BORDERLESS || resolutions.empty()) return false;
        int n = int(resolutions.size());
        for (int k = 0; k < n; k++) {   // largest first
            const auto& r = resolutions[size_t(n - 1 - k)];
            DropEntry e{std::to_wstring(r.first) + L" x " + std::to_wstring(r.second), settings};
            e.s.res_w = r.first;
            e.s.res_h = r.second;
            drop_.push_back(e);
        }
        drop_in_use_ = n - 1 - resolution_index();
        drop_action_ = Action::DisplayChanged;
    } else {   // stepped up from its first value until a value comes again
        const FrontendSettings keep = settings;
        const std::wstring now = value_of();
        std::vector<Action> pushed;
        pushed.swap(actions_);
        const bool wrap = wrap_;
        wrap_ = false;   // (the ends of VOLUME and the like stop the list)
        if (first_value(id))
            for (int k = 0; k < 64; k++) {
                std::wstring v = value_of();
                if (v.empty() || std::any_of(drop_.begin(), drop_.end(), [&](const DropEntry& e) { return e.label == v; })) break;
                if (v == now) drop_in_use_ = int(drop_.size());
                drop_.push_back({v, settings});
                activate(Item{id}, +1);
            }
        wrap_ = wrap;
        drop_action_ = actions_.empty() ? Action::SettingsChanged : actions_.back();
        actions_.swap(pushed);
        settings = keep;
    }
    if (drop_.size() < 2) {
        drop_.clear();
        return false;
    }
    drop_id_ = id;
    drop_sel_ = std::max(drop_in_use_, 0);
    drop_top_ = 0;
    drop_open_ = dirty_ = true;
    return true;
}

void Frontend::drop_pick(int i) {   // applied at once
    drop_open_ = false;
    dirty_ = true;
    if (i >= 0 && i < int(drop_.size()) && i != drop_in_use_) {
        settings = drop_[size_t(i)].s;
        push(drop_action_);
    }
    drop_.clear();
}

bool Frontend::drop_key(MenuKey k) {
    int n = int(drop_.size());
    switch (k) {
    case MenuKey::Up: drop_sel_ = (drop_sel_ + n - 1) % n; break;
    case MenuKey::Down: drop_sel_ = (drop_sel_ + 1) % n; break;
    case MenuKey::PageUp: drop_sel_ = std::max(0, drop_sel_ - 8); break;
    case MenuKey::PageDown: drop_sel_ = std::min(n - 1, drop_sel_ + 8); break;
    case MenuKey::Enter: drop_pick(drop_sel_); return true;
    case MenuKey::Back: drop_open_ = false; drop_.clear(); break;
    default: return true;
    }
    dirty_ = true;
    return true;
}

namespace {
constexpr uint32_t PAGE_TEXT = 0xEEF3FA, PAGE_DIM = 0x8A98AC, PAGE_FAINT = 0x56627A, PAGE_LINE = 0x3A4458;
constexpr uint32_t GROUP = 0xFFA83A, VALUE = 0xE8D278;

std::wstring title_case(const wchar_t* s) {   // DISPLAY -> Display
    std::wstring t = s;
    for (size_t i = 1; i < t.size(); i++)
        if (t[i - 1] != L' ') t[i] = wchar_t(towlower(t[i]));
    return t;
}
}  // namespace

// Over the description panel: the row's name, its values, the one in use marked
void Frontend::draw_drop() {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    MenuRect pr = panel_rect_;
    if (pr.right <= pr.left) return;
    int n = int(drop_.size()), row = U(44), head = U(64);
    int x0 = pr.left, x1 = pr.right, y0 = pr.top;
    int shown = std::max(1, std::min(n, int((pr.bottom - y0 - head - U(16)) / row)));
    if (drop_sel_ < drop_top_) drop_top_ = drop_sel_;
    if (drop_sel_ >= drop_top_ + shown) drop_top_ = drop_sel_ - shown + 1;
    int y1 = y0 + head + shown * row + U(16);
    fill(x0, y0, x1, pr.bottom, PANEL, 1);   // (the whole panel: its description must not show through)
    frame(x0, y0, x1, y1, std::max(1, U(1)), PAGE_LINE, 1);
    light_bar((x0 + x1) / 2, y0, (x1 - x0) / 2, std::max(2, U(4)));
    std::wstring title;
    for (const Item& it : items())
        if (it.id == drop_id_) title = it.label;
    text(ROW_MEDIUM, U(22), title, x0 + U(28), y0 + U(22), 0, {GROUP, GROUP});
    drop_rects_.clear();
    for (int k = 0; k < shown && drop_top_ + k < n; k++) {
        int i = drop_top_ + k, y = y0 + head + k * row;
        bool sel = i == drop_sel_, in_use = i == drop_in_use_;
        if (sel) ribbon(x0 + U(24), y, x1 - U(12), y + row, row * 40 / 100, 0.45f, 0.75f, U(6), U(5), 1);
        text(ROW, U(30), drop_[size_t(i)].label, x0 + U(52), y + row / 2 - U(30) * 75 / 100, 0,
             sel ? Style{GOLD_TOP, GOLD_BOTTOM, 0, 0, 1, U(2)} : Style{PAGE_TEXT, PAGE_TEXT, 0, 0, 1, U(2)});
        if (in_use) text(ROW_MEDIUM, U(18), L"IN USE", x1 - U(28), y + row / 2 - U(10), 2, {GROUP, GROUP});
        drop_rects_.push_back({x0, y, x1, y + row});
    }
    if (drop_top_ > 0) triangle((x0 + x1) / 2, y0 + head - U(10), U(16), -2, GOLD_BOTTOM, 1);
    if (drop_top_ + shown < n) triangle((x0 + x1) / 2, y1 - U(8), U(16), 2, GOLD_BOTTOM, 1);
}

// ---- Drawing primitives (premultiplied BGRA canvas) ----

// Integer "over" on premultiplied BGRA (it runs for every pixel of panels and text)
static inline uint32_t over(uint32_t d, uint32_t rgb, int a) {   // a: 0..256
    int k = 256 - a;
    uint32_t rb = (((rgb & 0xFF00FFu) * a + (d & 0xFF00FFu) * k) >> 8) & 0xFF00FFu;
    uint32_t g = (((rgb & 0x00FF00u) * a + (d & 0x00FF00u) * k) >> 8) & 0x00FF00u;
    uint32_t da = ((255u * a + (d >> 24) * k) >> 8);
    return rb | g | (da << 24);
}

void Frontend::blend(int x, int y, uint32_t rgb, float a) {
    if (x < 0 || y < 0 || x >= w_ || y >= h_ || a <= 0) return;
    uint32_t& d = px_[size_t(y) * w_ + x];
    d = over(d, rgb, int(std::min(a, 1.0f) * 256.0f + 0.5f));
}

void Frontend::fill(int x0, int y0, int x1, int y1, uint32_t rgb, float alpha) {
    x0 = std::max(x0, 0), y0 = std::max(y0, 0), x1 = std::min(x1, w_), y1 = std::min(y1, h_);
    int a = int(std::clamp(alpha, 0.0f, 1.0f) * 256.0f + 0.5f);
    for (int y = y0; y < y1; y++) {
        uint32_t* row = px_ + size_t(y) * w_;
        for (int x = x0; x < x1; x++) row[x] = over(row[x], rgb, a);
    }
}

// Small solid triangle pointing left (dir -1), right (1), up (-2) or down (2), centred on (x, y)
void Frontend::triangle(int x, int y, int size, int dir, uint32_t rgb, float alpha) {
    int half = size / 2;
    for (int dy = -half; dy <= half; dy++) {
        float len = float(size) * (1 - std::abs(float(dy)) / float(half + 1)) * 0.9f;
        for (int i = 0; i < int(len + 1); i++) {
            float a = std::clamp(len - float(i), 0.0f, 1.0f) * alpha;
            if (dir == 2 || dir == -2) {   // pointing down / up
                int py = dir > 0 ? y - half + i : y + half - i;
                blend(x + dy, py, rgb, a);
                continue;
            }
            int px = dir > 0 ? x - half + i : x + half - i;
            blend(px, y + dy, rgb, a);
        }
    }
}

const Frontend::Mask& Frontend::mask(Family f, int px, const std::wstring& s, int edge_px) {
    std::wstring key = std::to_wstring(int(f)) + L"|" + std::to_wstring(px) + L"|" + std::to_wstring(edge_px) + L"|" + s;
    auto it = masks_.find(key);
    if (it != masks_.end()) return it->second;
    if (masks_.size() > 800) masks_.clear();   // window resized many times
    Mask& m = masks_[key];
    const MenuFont& ft = *fonts_[f];
    if (!ft.ok || px <= 0) return m;
    const float scale = float(px) / float(ft.units_per_em);
    const int ascent = int(std::lround(ft.win_ascent * scale)), descent = int(std::lround(ft.win_descent * scale));
    const int internal = std::max(0, ascent + descent - px);   // the room above the em square (accents)
    float width = 0;
    for (wchar_t c : s) {
        int advance, bearing;
        stbtt_GetCodepointHMetrics(&ft.info, int(c), &advance, &bearing);
        width += float(advance) * scale;
    }
    m.pad = edge_px + 2 + px / 6;   // room for the outline and overhanging letters
    m.text_w = int(std::ceil(width));
    m.text_h = ascent + descent;
    m.w = m.text_w + 2 * m.pad;
    m.h = m.text_h + 2 * m.pad;
    m.grad0 = m.pad + internal + (ascent - internal) / 8;
    m.grad1 = m.pad + ascent;
    m.a.assign(size_t(m.w) * m.h, 0);
    std::vector<unsigned char> glyph;
    float pen = float(m.pad);
    for (wchar_t c : s) {
        int advance, bearing, gx0, gy0, gx1, gy1;
        stbtt_GetCodepointHMetrics(&ft.info, int(c), &advance, &bearing);
        const int ix = int(std::floor(pen));
        const float shift = pen - float(ix);
        stbtt_GetCodepointBitmapBoxSubpixel(&ft.info, int(c), scale, scale, shift, 0, &gx0, &gy0, &gx1, &gy1);
        const int gw = gx1 - gx0, gh = gy1 - gy0;
        if (gw > 0 && gh > 0) {
            glyph.assign(size_t(gw) * gh, 0);
            stbtt_MakeCodepointBitmapSubpixel(&ft.info, glyph.data(), gw, gh, gw, scale, scale, shift, 0, int(c));
            for (int j = 0; j < gh; j++) {
                const int y = m.pad + ascent + gy0 + j;
                if (y < 0 || y >= m.h) continue;
                for (int i = 0; i < gw; i++) {
                    const int x = ix + gx0 + i;
                    if (x < 0 || x >= m.w) continue;
                    uint8_t& d = m.a[size_t(y) * m.w + x];
                    d = uint8_t(std::min(255, int(d) + int(glyph[size_t(j) * gw + i])));
                }
            }
        }
        pen += float(advance) * scale;
    }
    if (edge_px > 0) {   // outline: the letters grown by a round brush
        m.e.assign(m.a.size(), 0);
        float r = float(edge_px);
        for (int dy = -edge_px - 1; dy <= edge_px + 1; dy++)
            for (int dx = -edge_px - 1; dx <= edge_px + 1; dx++) {
                float wgt = std::clamp(r + 1 - std::sqrt(float(dx * dx + dy * dy)), 0.0f, 1.0f);
                if (wgt <= 0) continue;
                for (int y = std::max(0, -dy); y < std::min(m.h, m.h - dy); y++) {
                    const uint8_t* src = &m.a[size_t(y + dy) * m.w];
                    uint8_t* dst = &m.e[size_t(y) * m.w];
                    for (int x = std::max(0, -dx); x < std::min(m.w, m.w - dx); x++) {
                        uint8_t v = uint8_t(float(src[x + dx]) * wgt);
                        if (v > dst[x]) dst[x] = v;
                    }
                }
            }
    }
    return m;
}

int Frontend::measure(Family f, int px, const std::wstring& s) {
    return mask(f, px, s, 0).text_w;
}

// Draws text with its box's top at y; align 0 = left of x, 1 = centred, 2 = right
int Frontend::text(Family f, int px, const std::wstring& s, int x, int y, int align, const Style& st) {
    const Mask& m = mask(f, px, s, st.edge_px);
    if (m.a.empty()) return 0;
    int x0 = x - (align == 1 ? m.text_w / 2 : align == 2 ? m.text_w : 0) - m.pad;
    int y0 = y - m.pad;
    auto paint = [&](const std::vector<uint8_t>& cov, int ox, int oy, bool gradient, uint32_t rgb, float alpha) {
        for (int j = 0; j < m.h; j++) {
            uint32_t row = rgb;
            if (gradient) {
                float t = std::clamp(float(j - m.grad0) / float(std::max(1, m.grad1 - m.grad0)), 0.0f, 1.0f);
                row = mix(st.top, st.bottom, t);
            }
            for (int i = 0; i < m.w; i++) {
                uint8_t c = cov[size_t(j) * m.w + i];
                if (c) blend(x0 + ox + i, y0 + oy + j, row, float(c) / 255.0f * alpha);
            }
        }
    };
    const auto& outer = st.edge_px > 0 ? m.e : m.a;
    if (st.shadow) paint(outer, st.shadow / 2, st.shadow, false, 0x000000, 0.55f * st.alpha);
    if (st.edge_px > 0) paint(m.e, 0, 0, false, st.edge, st.alpha);
    paint(m.a, 0, 0, true, 0, st.alpha);
    return m.text_w;
}

// ---- Shapes and pictures ----

void Frontend::ribbon(int x0, int y0, int x1, int y1, int slant, float a0, float a1, int gap, int sw, float alpha) {
    int h = std::max(1, y1 - y0);
    for (int y = y0; y < y1; y++) {
        int s = (y1 - 1 - y) * slant / h;
        hgrad(x0 + s, y, x1 + s, y + 1, ACCENT, a0 * alpha, a1 * alpha);
        if (sw > 0) fill(x0 + s - gap - sw, y, x0 + s - gap, y + 1, ACCENT_BRIGHT, 0.9f * alpha);
    }
}

void Frontend::hgrad(int x0, int y0, int x1, int y1, uint32_t rgb, float a0, float a1) {
    if (x1 <= x0) return;
    for (int x = std::max(x0, 0); x < std::min(x1, w_); x++) {
        float t = float(x - x0) / float(x1 - x0);
        int a = int(std::clamp(a0 + (a1 - a0) * t, 0.0f, 1.0f) * 256.0f + 0.5f);
        for (int y = std::max(y0, 0); y < std::min(y1, h_); y++) {
            uint32_t& d = px_[size_t(y) * w_ + x];
            d = over(d, rgb, a);
        }
    }
}

void Frontend::vgrad(int x0, int y0, int x1, int y1, uint32_t rgb, float a0, float a1) {
    if (y1 <= y0) return;
    for (int y = std::max(y0, 0); y < std::min(y1, h_); y++)
        fill(x0, y, x1, y + 1, rgb, a0 + (a1 - a0) * float(y - y0) / float(y1 - y0));
}

void Frontend::frame(int x0, int y0, int x1, int y1, int t, uint32_t rgb, float alpha) {
    fill(x0, y0, x1, y0 + t, rgb, alpha);
    fill(x0, y1 - t, x1, y1, rgb, alpha);
    fill(x0, y0 + t, x0 + t, y1 - t, rgb, alpha);
    fill(x1 - t, y0 + t, x1, y1 - t, rgb, alpha);
}

// A box with half-round ends, smoothed
void Frontend::pill(int x0, int y0, int x1, int y1, uint32_t rgb, float alpha) {
    float r = (y1 - y0) * 0.5f, cy = (y0 + y1) * 0.5f;
    float lx = x0 + r, rx = x1 - r;
    if (rx < lx) lx = rx = (x0 + x1) * 0.5f;
    for (int y = std::max(y0, 0); y < std::min(y1, h_); y++)
        for (int x = std::max(x0, 0); x < std::min(x1, w_); x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float dx = px < lx ? lx - px : px > rx ? px - rx : 0.0f, dy = py - cy;
            float cov = std::clamp(r - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
            if (cov > 0) blend(x, y, rgb, cov * alpha);
        }
}

void Frontend::sight(int cx, int cy, int r, float alpha) {
    const float ring = std::max(1.5f, float(r) * 0.2f);          // the ring's width
    const float tick_w = std::max(1.0f, float(r) * 0.17f), tick0 = float(r) * 0.55f, tick1 = float(r) * 1.45f;
    const int reach = int(tick1) + 2;
    for (int dy = -reach; dy <= reach; dy++)
        for (int dx = -reach; dx <= reach; dx++) {
            const float d = std::sqrt(float(dx * dx + dy * dy));
            // the ticks: on the diagonals, as the game's sight when it locks on
            const float along = (std::abs(float(dx)) + std::abs(float(dy))) * 0.70710678f;
            const float across = std::abs(std::abs(float(dx)) - std::abs(float(dy))) * 0.70710678f;
            const float tick = std::clamp(tick_w * 0.5f - across + 0.5f, 0.0f, 1.0f) *
                               std::clamp(std::min(along - tick0, tick1 - along) + 0.5f, 0.0f, 1.0f);
            if (tick > 0) blend(cx + dx, cy + dy, SIGHT_TICK, tick * alpha);
            const float cov = std::clamp(ring * 0.5f - std::abs(d - float(r)) + 0.5f, 0.0f, 1.0f);
            if (cov > 0) blend(cx + dx, cy + dy, SIGHT_RING, cov * alpha);
        }
}

void Frontend::light_bar(int cx, int y, int half_w, int h) {
    for (int x = std::max(cx - half_w, 0); x < std::min(cx + half_w, w_); x++) {
        const bool red = x < cx;
        // each half brightest at its middle
        const float t = std::abs(float(x - (red ? cx - half_w / 2 : cx + half_w / 2))) / float(std::max(1, half_w / 2));
        const uint32_t c = mix(red ? 0xFFB0A0 : 0xB8D8FF, red ? SIREN_RED : SIREN_BLUE, std::min(1.0f, t * 1.6f));
        for (int yy = y; yy < y + h; yy++) blend(x, yy, c, 1);
    }
}

// Police tape across the top-left corner, rising to the right: PREVIEW VERSION •
// WORK IN PROGRESS over and over, black on yellow between two black lines, with
// a soft shadow under it. 1080p sizes: 78 high, its middle at (165, 165), 38°
void Frontend::police_tape() {
    const float sn = 0.61566147f, cs = 0.78801075f;   // sin, cos of 38°
    const float cx = 165 * u_, cy = 165 * u_, half = 39 * u_;
    const float shadow_t = (7 * sn + 10 * cs) * u_, soft = 9 * u_;   // shadow 7 right, 10 down
    const float line0 = half - 9 * u_, line1 = half - 6 * u_;          // the black lines, from the middle
    static const std::wstring SEG = L"PREVIEW VERSION   •   WORK IN PROGRESS   •   ";
    const int px = std::max(8, int(40 * u_ + 0.5f));
    const Mask& m = mask(LOGO, px, SEG, 0);
    if (m.a.empty() || m.text_w <= 0) return;
    int ink0 = m.h, ink1 = 0;   // the letters' rows, centred across the tape
    for (int j = 0; j < m.h; j++)
        for (int i = 0; i < m.w; i++)
            if (m.a[size_t(j) * m.w + i]) { ink0 = std::min(ink0, j); ink1 = std::max(ink1, j + 1); break; }
    const float seg_w = float(m.text_w), mid = float(ink0 + ink1) * 0.5f;
    // PREVIEW VERSION in the middle of the part on screen
    const float s0 = 40 * u_ - float(measure(LOGO, px, L"PREVIEW VERSION")) * 0.5f;
    auto letters = [&](float x, float y) {   // bilinear coverage of the mask at (x, y)
        x -= 0.5f, y -= 0.5f;
        const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        const float fx = x - float(x0), fy = y - float(y0);
        auto at = [&](int i, int j) {
            return i < 0 || j < 0 || i >= m.w || j >= m.h ? 0.0f : float(m.a[size_t(j) * m.w + i]);
        };
        return ((at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) +
                (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy) / 255.0f;
    };
    // each row: from the tape's upper edge to the shadow's lower one
    const float t0 = -half - 1, t1 = shadow_t + half + soft;
    const int y_end = std::min(h_, int((t1 + cx * sn + cy * cs) / cs) + 2);
    for (int y = 0; y < y_end; y++) {
        const float fy = float(y) + 0.5f - cy;
        const int xa = std::max(0, int(cx + (t0 - fy * cs) / sn) - 1);
        const int xb = std::min(w_, int(cx + (t1 - fy * cs) / sn) + 2);
        for (int x = xa; x < xb; x++) {
            const float fx = float(x) + 0.5f - cx;
            const float t = fx * sn + fy * cs;   // across, down the letters
            const float ts = std::abs(t - shadow_t);
            if (std::abs(t) > half + 1 && ts > half + soft) continue;
            const float shade = std::clamp((half - ts) / soft + 0.5f, 0.0f, 1.0f);
            if (shade > 0) blend(x, y, 0x000000, 0.5f * shade);
            const float cov = std::clamp(half - std::abs(t) + 0.5f, 0.0f, 1.0f);
            if (cov <= 0) continue;
            const float at = std::abs(t);
            float ink = std::clamp(std::min(at - line0, line1 - at) + 0.5f, 0.0f, 1.0f);
            const float s = fx * cs - fy * sn;   // along, to the right of the letters
            float u = std::fmod(s - s0, seg_w);
            if (u < 0) u += seg_w;
            const float ly = t + mid;
            ink = std::max(ink, std::min(1.0f, letters(u + float(m.pad), ly) + letters(u - seg_w + float(m.pad), ly)));
            // yellow, a little darker towards the edges as a band that bends
            const float k = at / half;
            const uint32_t yellow = (uint32_t(255 - 30 * k) << 16) | (uint32_t(210 - 30 * k) << 8) | uint32_t(30 - 10 * k);
            blend(x, y, mix(yellow, 0x0E0E0E, ink), cov);
        }
    }
}

// A picture with transparency, area-averaged down to w x h at x0, y0
void Frontend::crosshair_preview(Id id, int x, int py, int inner, int bottom) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    const bool both = id == OPT_CROSS_STYLE;
    const int first = id == OPT_CROSS_P2 ? 1 : 0, count = both ? 2 : 1;
    int pw = 0, ph = 0;   // the largest picture as shown (1080-line pixels, the menu's scale)
    for (int p = first; p < first + count; p++) {
        pw = std::max(pw, int(crosshair_pic_[p].w * u_ + 0.5f));
        ph = std::max(ph, int(crosshair_pic_[p].h * u_ + 0.5f));
    }
    if (pw <= 0) return;   // no pictures: nothing to show
    const int label = U(30), box_h = std::min(std::max(ph, U(60)) + U(40), bottom - py - label);
    const int box_w = both ? (inner - U(16)) / 2 : inner;
    if (box_h < U(60)) return;
    for (int k = 0; k < count; k++) {
        const int p = first + k, bx = x + k * (box_w + U(16));
        text(ROW_MEDIUM, U(20), p ? L"PLAYER 2" : L"PLAYER 1", bx, py, 0, {GROUP, GROUP});
        const int by = py + label;
        // a dark ground and a lighter one, as the picture shows over the game's
        fill(bx, by, bx + box_w / 2, by + box_h, 0x1A2533, 1);
        fill(bx + box_w / 2, by, bx + box_w, by + box_h, 0x8C939B, 1);
        frame(bx, by, bx + box_w, by + box_h, std::max(1, U(1)), PAGE_LINE, 1);
        const Picture& pic = crosshair_pic_[p];
        if (pic.w <= 0) continue;
        int w = std::max(1, int(pic.w * u_ + 0.5f)), h = std::max(1, int(pic.h * u_ + 0.5f));
        const float fit = std::min({1.0f, float(box_w - U(8)) / float(w), float(box_h - U(8)) / float(h)});   // a very large one: smaller, to fit
        w = std::max(1, int(w * fit)), h = std::max(1, int(h * fit));
        sprite(pic, bx + (box_w - w) / 2, by + (box_h - h) / 2, w, h);
    }
}

void Frontend::sprite(const Picture& p, int x0, int y0, int w, int h) {
    if (p.w <= 0 || w <= 0 || h <= 0) return;
    float sx = float(p.w) / w, sy = float(p.h) / h;
    for (int y = std::max(0, y0); y < std::min(h_, y0 + h); y++)
        for (int x = std::max(0, x0); x < std::min(w_, x0 + w); x++) {
            int u0 = int((x - x0) * sx), u1 = std::max(u0 + 1, std::min(p.w, int((x - x0 + 1) * sx)));
            int v0 = int((y - y0) * sy), v1 = std::max(v0 + 1, std::min(p.h, int((y - y0 + 1) * sy)));
            u0 = std::min(u0, p.w - 1), v0 = std::min(v0, p.h - 1);
            u1 = std::clamp(u1, u0 + 1, p.w), v1 = std::clamp(v1, v0 + 1, p.h);
            float rgb[3] = {0, 0, 0}, a = 0;   // colours weighted by their alpha
            for (int v = v0; v < v1; v++)
                for (int u = u0; u < u1; u++) {
                    uint32_t c = p.px[size_t(v) * p.w + u];
                    float ca = chan(c, 24);
                    for (int m = 0; m < 3; m++) rgb[m] += chan(c, 16 - 8 * m) * ca;
                    a += ca;
                }
            if (a <= 0) continue;
            uint32_t c = 0;
            for (int m = 0; m < 3; m++) c |= uint32_t(std::clamp(rgb[m] / a, 0.0f, 1.0f) * 255.0f + 0.5f) << (16 - 8 * m);
            blend(x, y, c, a / float((u1 - u0) * (v1 - v0)));
        }
}

const Frontend::Picture& Frontend::pad_icon(const std::wstring& button) {
    auto it = pad_icons_.find(button);
    if (it != pad_icons_.end()) return it->second;
    std::string name;
    for (wchar_t c : button) name += char(towlower(c));
    Picture& p = pad_icons_[button];
    load_image(res_dir_ + "/pad/" + name + ".png", p.px, p.w, p.h);
    return p;
}

namespace {
constexpr uint32_t PAD_A = 0x6FD17A, PAD_B = 0xE8655A, PAD_Y = 0xE8C85A, PAD_X = 0x5AA8E8, KEYCAP = 0xB8C6D8;
}  // namespace

void Frontend::prompt(int& x, int y, int h, const wchar_t* pad_button, const wchar_t* key, const wchar_t* what) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    if (pad_prompts && pad_button && pad_icon(pad_button).w > 0) {   // the button's picture
        const Picture& icon = pad_icon(pad_button);
        int iw = h * icon.w / icon.h;
        sprite(icon, x, y, iw, h);
        x += iw + U(10);
    } else if (pad_prompts && pad_button) {   // no picture: a coloured disc or a grey pill with its name
        std::wstring b = pad_button;
        uint32_t c = b == L"A" ? PAD_A : b == L"B" ? PAD_B : b == L"Y" ? PAD_Y : b == L"X" ? PAD_X : KEYCAP;
        int bw = std::max(h, measure(MONO, U(17), b) + U(20));
        pill(x, y, x + bw, y + h, c, 1);
        text(MONO, U(17), b, x + bw / 2, y + h / 2 - U(9), 1, {0x111111, 0x111111});
        x += bw + U(10);
    } else if (key) {   // the key in a keycap
        int kw = std::max(h, measure(MONO, U(17), key) + U(22));
        fill(x, y, x + kw, y + h, 0x000000, 0.45f);
        frame(x, y, x + kw, y + h, std::max(1, U(1.5f)), KEYCAP, 0.75f);
        text(MONO, U(17), key, x + kw / 2, y + h / 2 - U(9), 1, {0xE0E8F2, 0xE0E8F2});
        x += kw + U(10);
    }
    if (what && *what) x += text(ITEM, U(21), what, x, y + h / 2 - U(13), 0, {0xC8D2E0, 0xC8D2E0}) + U(40);
}

int Frontend::prompt_width(int h, const wchar_t* pad_button, const wchar_t* key, const wchar_t* what) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    int wd = 0;
    const Picture* icon = pad_prompts && pad_button ? &pad_icon(pad_button) : nullptr;
    if (icon && icon->w > 0) wd = h * icon->w / icon->h + U(10);
    else if (icon) wd = std::max(h, measure(MONO, U(17), pad_button) + U(20)) + U(10);
    else if (key) wd = std::max(h, measure(MONO, U(17), key) + U(22)) + U(10);
    if (what && *what) wd += measure(ITEM, U(21), what) + U(40);
    return wd;
}

// Lines of at most max_w pixels, broken between words
std::vector<std::wstring> Frontend::wrap(Family f, int px, const std::wstring& s, int max_w) {
    std::vector<std::wstring> lines;
    std::wstring line, word;
    auto put = [&] {
        if (word.empty()) return;
        std::wstring longer = line.empty() ? word : line + L" " + word;
        if (!line.empty() && measure(f, px, longer) > max_w) {
            lines.push_back(line);
            line = word;
        } else {
            line = longer;
        }
        word.clear();
    };
    for (wchar_t c : s) {
        if (c == L' ') put();
        else word += c;
    }
    put();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

// The game's logo from LOGO_TOP of the window down, LOGO_H of it high with the
// tagline under it, centred LOGO_FROM_RIGHT (1080p pixels) from the right edge:
// above the menu's column; the picture at most LOGO_W wide
constexpr float LOGO_TOP = 0.04f, LOGO_H = 0.36f, LOGO_FROM_RIGHT = 400, LOGO_W = 560;

// The side menus' shade over the game (the attract loop, or the frozen game):
// darker towards the right, where the column is, and at the bottom; and the
// game's name with the light bar and what this is under it
void Frontend::shade_backdrop() {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    fill(0, 0, w_, h_, 0x02040A, 0.25f);
    hgrad(int(w_ * 0.30f), 0, int(w_ * 0.58f), h_, 0x02040A, 0.0f, 0.6f);
    fill(int(w_ * 0.58f), 0, w_, h_, 0x02040A, 0.6f);
    hgrad(int(w_ * 0.58f), 0, w_, h_, 0x02040A, 0.0f, 0.45f);
    vgrad(0, int(h_ * 0.72f), w_, h_, 0x000000, 0.0f, 0.6f);

    static const wchar_t* const TAGLINE[] = {L"AN UNOFFICIAL, FAN-MADE RECOMPILATION", L"OF THE 1995 ARCADE GAME"};
    const int cx = int(w_ - LOGO_FROM_RIGHT * u_), top = int(LOGO_TOP * h_);
    int ty;
    if (logo_.w > 0) {
        // The logo picture, as high as fits in its band over the light bar and
        // what this is (as Sega Rally 2's and Lost World's), centred over the column
        const int below = U(22) + U(22) + int(std::size(TAGLINE)) * U(28);
        const int band1 = int((LOGO_TOP + LOGO_H) * h_);
        int lh = std::max(1, band1 - top - below), lw = lh * logo_.w / logo_.h;
        if (lw > U(LOGO_W)) lw = U(LOGO_W), lh = lw * logo_.h / logo_.w;
        sprite(logo_, cx - lw / 2, top, lw, lh);
        ty = top + lh + U(22);
    } else {
        // no logo picture: VIRTUA COP in leaning steel letters and a big red 2, as the cabinet's marquee
        const int name_px = U(128), two_px = U(190);
        const int name_w = measure(LOGO, name_px, L"VIRTUA COP"), two_w = measure(LOGO, two_px, L"2");
        const int total = name_w + U(14) + two_w, x0 = cx - total / 2;
        const int name_y = top + U(30);
        text(LOGO, name_px, L"VIRTUA COP", x0, name_y, 0, {0xFFFFFF, 0x7FA8E6, 0x061433, U(6), 1, U(8)});
        text(LOGO, two_px, L"2", x0 + name_w + U(14), name_y - U(52), 0, {0xFF7A4A, 0xC8120E, 0xFFFFFF, U(4), 1, U(8)});
        ty = name_y + U(162);
    }
    light_bar(cx, ty, U(300), std::max(2, U(5)));
    ty += U(22);
    for (const wchar_t* line : TAGLINE) {
        text(MONO, U(20), line, cx, ty, 1, {0xD8E6FA, 0xD8E6FA, 0, 0, 1, std::max(1, U(2))});
        ty += U(28);
    }
}

void Frontend::slide_to(Screen s, int sel) {
    if (slide_from_ >= 0) return;
    slide_from_ = now_seconds();
    slide_out_ = true;
    slide_intro_ = false;
    slide_to_ = s;
    slide_sel_ = sel;
    dirty_ = true;
}

void Frontend::glide(Glide& g, long key, int y, int h, int& gy, int& gh) {
    constexpr double GLIDE = 0.13;
    double now = now_seconds();
    auto at = [&](float& cy, float& ch) {
        float k = g.t0 < 0 ? 1.0f : float(std::clamp((now - g.t0) / GLIDE, 0.0, 1.0));
        float e = 1 - (1 - k) * (1 - k) * (1 - k);
        cy = g.from + (g.to - g.from) * e;
        ch = g.from_h + (g.to_h - g.from_h) * e;
        return k;
    };
    if (g.key != key) {
        g = Glide{float(y), float(y), float(h), float(h), -1, key};
    } else if (float(y) != g.to || float(h) != g.to_h) {   // a new target: from where it is now (a fast repeat retargets)
        float cy, ch;
        at(cy, ch);
        g.from = cy, g.from_h = ch, g.to = float(y), g.to_h = float(h), g.t0 = now;
    }
    float cy, ch;
    if (at(cy, ch) >= 1) g.t0 = -1;
    else gliding_ = true;
    gy = int(std::lround(cy)), gh = int(std::lround(ch));
}

void Frontend::finish_slide() {
    if (slide_from_ < 0) return;
    const bool out = slide_out_;
    const Screen to = slide_to_;
    const int sel = slide_sel_;
    slide_from_ = -1;
    slide_out_ = slide_intro_ = false;
    if (out) {
        open(to);
        selected_ = sel;
        slide_from_ = -1;   // (straight there)
        slide_intro_ = false;
    }
    dirty_ = true;
}

int Frontend::slide_offset(int i) const {
    if (slide_from_ < 0) return 0;
    double t = now_seconds() - slide_from_;
    float in;
    if (slide_out_) {
        float x = float(std::clamp((t - SLIDE_OUT_GAP * i) / SLIDE_OUT, 0.0, 1.0));
        in = 1 - x * x * x;
    } else {
        double gap = slide_intro_ ? INTRO_GAP : SLIDE_IN_GAP, len = slide_intro_ ? INTRO_IN : SLIDE_IN;
        float x = 1 - float(std::clamp((t - gap * i) / len, 0.0, 1.0));
        in = 1 - x * x * x * x * x;
    }
    return int((1 - in) * 820 * u_);   // the band and the longest entry off the right edge
}

// Main and Pause over the game: the entries in a column at the right under the
// game's name, the chosen one's description under it; the credits at the bottom
void Frontend::draw_side_menu(const std::vector<Item>& list) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    int w = w_, h = h_;
    int margin = U(110), col_w = U(720);
    int tx = w - margin, band0 = w - margin - col_w, band1 = w;
    int y0 = int((LOGO_TOP + LOGO_H) * h_) + U(36);
    if (screen_ == Screen::Pause || screen_ == Screen::Debug) {   // what this is, over the entries
        if (screen_ == Screen::Pause) text(TITLE, U(64), L"PAUSED", tx, y0 - U(6), 2, {GOLD_TOP, GOLD_BOTTOM, EDGE, U(3), 1, U(4)});
        else text(TITLE, U(64), L"DEBUG", tx, y0 - U(6), 2, {DEBUG_TOP, DEBUG_BOTTOM, EDGE, U(3), 1, U(4)});
        y0 += U(84);
    }
    if (screen_ == Screen::Main && !records.unlocked.empty()) {   // how far the player has got, at the top left (as Sega Rally 2's)
        int got = 0;
        for (int64_t t : records.unlocked) got += t != 0;
        const std::wstring label = L"ACHIEVEMENTS", value = std::to_wstring(got) + L"/" + std::to_wstring(achievement_table().size());
        const int cy0 = U(56), ch = U(56), x = U(70);
        const int lw = measure(ITEM, U(21), label), vw = measure(ITEM, U(26), value);
        const int cw = U(22) + lw + U(12) + vw + U(22);
        fill(x, cy0, x + cw, cy0 + ch, PANEL, 0.8f);
        frame(x, cy0, x + cw, cy0 + ch, std::max(1, U(1.5f)), ACCENT_BRIGHT, 0.45f);
        text(ITEM, U(21), label, x + U(22), cy0 + ch / 2 - U(13), 0, {PALE_TOP, PALE_BOTTOM});
        text(ITEM, U(26), value, x + cw - U(22), cy0 + ch / 2 - U(16), 2, {GOLD_TOP, GOLD_BOTTOM});
    }

    // The entries share what is left of the height, the description under the chosen one
    int n = int(list.size());
    auto hero_row = [&](int i) { return list[i].id == PLAY || list[i].id == RESUME || list[i].id == DEBUG_START; };
    auto row_base = [&](int i) { return hero_row(i) ? U(104) : U(62); };   // the first one big (DEBUG: START)
    // A short window: the entries and the chosen one's description closer
    // together, down to 70%, so the column ends above the footer
    float fit = 1;
    {
        int need = U(18);
        for (int i = 0; i < n; i++) need += row_base(i);
        if (selected_ >= 0 && selected_ < n)
            need += U(14) + U(32) * int(wrap(ITEM, U(24), list[selected_].hint, col_w - U(20)).size());
        int room = h - U(140) - y0;
        if (need > room && need > 0) fit = std::max(0.7f, float(room) / float(need));
    }
    auto row_sp = [&](int i) { return int(float(row_base(i)) * fit); };
    const int hint_line = int(float(U(32)) * fit);
    if (selected_ >= 0 && selected_ < n) {   // the chosen one's band, gliding there from the last one
        const Item& it = list[selected_];
        int ty = y0;
        for (int i = 0; i < selected_; i++) ty += row_sp(i);
        int gy, gsp;
        glide(glide_menu_, long(screen_) * 100003 + h_, ty, row_sp(selected_), gy, gsp);
        const int off = slide_offset(selected_), ix = tx + off;
        float a = it.enabled ? 0.85f : 0.3f;
        int slant = gsp * 45 / 100, x0 = ix - U(520);
        for (int yy = gy; yy < gy + gsp; yy++) {
            int xs = x0 + (gy + gsp - yy) * slant / std::max(1, gsp);
            fill(xs, yy, w, yy + 1, ACCENT, a * 0.55f);
            hgrad(xs, yy, w, yy + 1, ACCENT, 0.0f, a * 0.45f);
            fill(xs - U(30), yy, xs - U(18), yy + 1, ACCENT_BRIGHT, a * 0.9f);
        }
        int edge = std::max(3, U(7));
        fill(w - edge + off, gy, w + off, gy + gsp, ACCENT_BRIGHT, it.enabled ? 1.0f : 0.5f);
    }
    int y = y0;
    for (int i = 0; i < n; i++) {
        const Item& it = list[i];
        const int off = slide_offset(i), ix = tx + off;   // (sliding: further right)
        bool sel = i == selected_;
        const bool hero = hero_row(i);
        const int sp = row_sp(i);
        const int px = std::min(hero ? U(92) : U(46), sp * 80 / 100);
        const Style st = !it.enabled         ? Style{DIM, DIM, EDGE, U(2), 0.9f, U(3)}
                         : sel               ? Style{GOLD_TOP, GOLD_BOTTOM, EDGE, U(2), 1, U(3)}
                         : debug_row(it.id)  ? Style{DEBUG_TOP, DEBUG_BOTTOM, EDGE, U(2), 0.95f, U(3)}
                                             : Style{PALE_TOP, PALE_BOTTOM, EDGE, U(2), 0.95f, U(3)};
        int ty = y + sp / 2 - px * 75 / 100;   // the capitals centred in the row (TITLE: they start 0.42 down, 0.67 high)
        int tw = text(TITLE, px, it.label, ix, ty, 2, st);
        if (sel && it.enabled && !gliding_)   // the sight on the chosen one, once the band is there
            sight(ix - tw - U(hero ? 52.0f : 40.0f), y + sp / 2, U(hero ? 20.0f : 14.0f), 0.95f);
        hit_.push_back({band0, y, band1, y + sp});
        values_.push_back({-1, 0, 0});
        y += sp;
        if (sel) {   // its description right under it, the entries below move down
            y += U(4);
            for (const std::wstring& line : wrap(ITEM, U(24), it.hint, col_w - U(20))) {
                text(ITEM, U(24), line, ix, y, 2, {HINT, HINT, EDGE, 0, 1, std::max(1, U(2))});
                y += hint_line;
            }
            y += U(10);
            hit_.back().bottom = y;   // (the pointer that chose it is often over the description now)
        }
    }

    // The bottom: the original game's credit at the left, the port's in the
    // middle, the keys at the right
    vgrad(0, h - U(130), w, h, 0x000000, 0.0f, 0.85f);
    int fy = h - U(58);
    text(ITEM, U(19), L"ORIGINAL ARCADE GAME © 1995 SEGA", U(70), fy - U(14), 0, {0xA8B4C4, 0x8E9AAC});
    text(ITEM, U(19), L"VIRTUA COP 2 © SEGA", U(70), fy + U(14), 0, {0x8E9AAC, 0x7A889A});
    if (credit_.w > 0) {
        int lw = U(250), lh = lw * credit_.h / credit_.w, ly = h - U(34) - lh;
        sprite(credit_, (w - lw) / 2, ly, lw, lh);
        text(ITEM, U(17), L"PC REMASTER BY", w / 2, ly - U(26), 1, {FOOT, FOOT});
    }
    // The keys at the right, each in a keycap (or the gamepad's button), ending at the right edge
    struct Key { const wchar_t *pad, *key, *what; };
    std::vector<Key> keys = {{L"A", L"ENTER", L"SELECT"}};
    if (screen_ != Screen::Main) keys.push_back({L"B", L"ESC", L"BACK"});
    int kh = U(36), ky = fy + U(12) - kh / 2, x = w - U(70) + U(40);
    for (const Key& k : keys) x -= prompt_width(kh, k.pad, k.key, k.what);
    for (const Key& k : keys) prompt(x, ky, kh, k.pad, k.key, k.what);
}

void Frontend::draw_options_page(const std::vector<Item>& list, bool over_game) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    const int w = w_, h = h_, n = int(list.size());
    const int n_opts = n - 2;   // list: the sections, the options of the open one, BACK
    const bool rec = screen_ == Screen::Records;   // the records: their sections and rows, nothing to change
    const int tabs = rec ? RECORD_TAB_COUNT : TAB_COUNT;
    auto tab_label = [&](int t) { return rec ? RECORD_TAB_NAMES[t] : TAB_NAMES[t]; };
    auto tab_about = [&](int t) { return rec ? RECORD_TAB_ABOUT[t] : TAB_ABOUT[t]; };
    // The page darkens what is behind it: the attract loop, or the paused game
    fill(0, 0, w, h, PANEL, over_game ? 0.9f : 0.84f);

    // Columns: as wide as the window allows, up to 1728 units (1080p: a 96 pixel margin)
    const int mx = std::max(U(56), (w - U(1728)) / 2);
    const int wide_u = int(float(w - 2 * mx) / u_);   // the content's width in 1080p units
    const bool wide = wide_u >= 1600;
    const int rail_w = U(wide ? 300.0f : 250.0f), gap = U(wide ? 48.0f : 32.0f), panel_w = U(wide ? 600.0f : 430.0f);
    const int rail_x = mx, rows_x0 = mx + rail_w + gap, panel_x0 = w - mx - panel_w, rows_x1 = panel_x0 - gap;
    const int top = U(196), bottom = h - U(100);   // the columns, between the title and the key help

    // Title, the light bar under it, where this is, and the game's name at the top right
    text(TITLE, U(80), rec ? L"RECORDS" : over_game ? L"SETTINGS" : L"OPTIONS", mx, U(34), 0, {0xFFFFFF, 0xE2EAF4, 0, 0, 1, U(3)});
    light_bar(mx + U(38), U(134), U(36), std::max(2, U(5)));
    std::wstring crumb = std::wstring(over_game ? L"Pause" : L"Main menu") + L"  ›  " +
                         (rec ? L"Records" : over_game ? L"Settings" : L"Options") + L"  ›  " + title_case(tab_label(tab_)) +
                         L"";
    text(ROW_MEDIUM, U(24), crumb, mx + U(92), U(120), 0, {PAGE_DIM, PAGE_DIM});
    if (logo_.w > 0) {   // the game's logo (res/menu/logo.png), right-aligned over the panel
        const int lh = U(158), lw = lh * logo_.w / logo_.h;
        sprite(logo_, w - mx - lw, U(12), lw, lh);
    } else {
        const int name_px = U(58), two_px = U(84);
        const int two_w = measure(LOGO, two_px, L"2"), name_w = measure(LOGO, name_px, L"VIRTUA COP");
        const int x1 = w - mx, x0 = x1 - two_w - U(8) - name_w;
        text(LOGO, name_px, L"VIRTUA COP", x0, U(52), 0, {0xFFFFFF, 0x7FA8E6, 0x061433, U(3), 1, U(4)});
        text(LOGO, two_px, L"2", x1 - two_w, U(52) - U(22), 0, {0xFF7A4A, 0xC8120E, 0xFFFFFF, U(2), 1, U(4)});
    }

    hit_.assign(size_t(n), MenuRect{});
    values_.assign(size_t(n), ValueArea{-1, 0, 0});

    // The sections, one under the other; the open one on a blue band
    const int sec_h = U(92);
    tab_rects_.clear();
    {   // the open section's band, gliding there from the last one
        int ty = top + tab_ * sec_h;
        int gy, gh;
        glide(glide_tab_, (long(screen_) * 2 + long(options_from_pause_)) * 100003 + h_, ty - U(8), sec_h - U(8), gy, gh);
        MenuRect r{rail_x - U(20), gy, rail_x + rail_w, gy + gh};
        int sl = gh * 30 / 100;
        ribbon(r.left - sl / 2, r.top, r.right, r.bottom, sl, 0.85f, 0.0f, U(10), U(8), 1);
    }
    for (int t = 0; t < tabs; t++) {
        int y = top + t * sec_h;
        bool open_tab = t == tab_;
        MenuRect r{rail_x - U(20), y - U(8), rail_x + rail_w, y + sec_h - U(16)};
        if (!open_tab && selected_ == 0 && hovered_ == 0 && mouse_y_ >= r.top && mouse_y_ < r.bottom)
            hgrad(r.left, r.top, r.right, r.bottom, 0xFFFFFF, 0.08f, 0.0f);   // under the pointer
        text(TITLE, U(44), tab_label(t), rail_x + U(26), y - U(6), 0,
             {open_tab ? 0xFFFFFFu : PAGE_DIM, open_tab ? 0xE2EAF4u : PAGE_DIM, 0, 0, 1, U(2)});
        text(BODY, U(17), tab_about(t), rail_x + U(28), y + U(46), 0,
             {open_tab ? 0xD2DAE6u : PAGE_FAINT, open_tab ? 0xD2DAE6u : PAGE_FAINT});
        tab_rects_.push_back(r);
    }
    hit_[0] = {rail_x - U(20), top - U(8), rail_x + rail_w, top + tabs * sec_h - U(16)};
    {   // BACK, under the sections
        int y = top + tabs * sec_h + U(28);
        bool sel = selected_ == n - 1;
        MenuRect r{rail_x - U(20), y - U(6), rail_x + rail_w, y + U(58)};
        if (sel) {
            int hh = r.bottom - r.top, sl = hh * 30 / 100;
            ribbon(r.left - sl / 2, r.top, r.right, r.bottom, sl, 0.85f, 0.0f, U(10), U(8), 1);
        }
        triangle(rail_x + U(20), y + U(26), U(16), -1, sel ? GOLD_BOTTOM : PAGE_DIM, 1);
        text(TITLE, U(40), L"BACK", rail_x + U(40), y - U(2), 0,
             sel ? Style{GOLD_TOP, GOLD_BOTTOM, 0, 0, 1, U(2)} : Style{PAGE_DIM, PAGE_DIM, 0, 0, 1, U(2)});
        hit_[n - 1] = r;
    }

    // The options in their groups. Rows that do not fit scroll, keeping the chosen one in view
    const int row_h = U(46), head_h = U(38), head_gap = U(10), label_px = U(30);
    std::vector<const wchar_t*> group(size_t(std::max(0, n_opts)), nullptr);   // the heading over each row, if any
    std::vector<const wchar_t*> group_name(size_t(std::max(0, n_opts)), L"");  // the group each row is in
    const wchar_t* current = L"";
    for (int k = 0; k < n_opts; k++) {
        if (rec) {   // records: a heading where the group changes
            if (k == 0 || list[k].index != list[1 + k].index) current = group[k] = RECORD_GROUPS[std::clamp(list[1 + k].index, 0, 3)];
        } else if (const wchar_t* g = group_of(list[1 + k].id); g && (k == 0 || list[k].id != list[1 + k].id))   // (PLAYER 1 / 2 KEYS: on their first row)
            current = group[k] = g;
        group_name[k] = current;
    }
    auto height = [&](int k, bool first) {   // a row with its heading (the first one shown always has one)
        bool head = first ? *group_name[k] != 0 : group[k] != nullptr;
        return row_h + (head ? head_h + (first ? 0 : head_gap) : 0);
    };
    auto fits = [&](int from, int to) {
        int sum = 0;
        for (int k = from; k <= to; k++) sum += height(k, k == from);
        return sum <= bottom - top;
    };
    int k_sel = selected_ - 1;
    scroll_ = std::clamp(scroll_, 0, std::max(0, n_opts - 1));
    if (k_sel >= 0 && k_sel < n_opts) {
        if (k_sel < scroll_) scroll_ = k_sel;
        while (scroll_ < k_sel && !fits(scroll_, k_sel)) scroll_++;
    }
    while (scroll_ > 0 && fits(scroll_ - 1, n_opts - 1)) scroll_--;   // no room left empty at the bottom
    options_scroll_ = n_opts > 0 && (scroll_ > 0 || !fits(0, n_opts - 1));
    more_up_ = more_down_ = MenuRect{};

    const int text_h = mask(ROW, label_px, L"Ag", 0).text_h;
    const Style gold{GOLD_TOP, GOLD_BOTTOM, 0, 0, 1, U(2)};
    bool row_ribbon = false;
    if (k_sel >= scroll_ && k_sel < n_opts) {   // the chosen row's band, gliding there from the last one
        int ry = top, k = scroll_;
        for (; k <= k_sel; k++) {
            if (ry + height(k, k == scroll_) > bottom) break;
            ry += height(k, k == scroll_);
        }
        if (k > k_sel) {   // shown
            ry -= row_h;
            const Item& it = list[1 + k_sel];
            int gy, gh;
            glide(glide_row_, (long(screen_) * 8 + long(tab_)) * 100003 + h_ + long(options_from_pause_) * 7, ry, row_h, gy, gh);
            int sl = row_h * 40 / 100;
            ribbon(rows_x0 - U(30) - sl / 2, gy, rows_x1 + U(18) - sl, gy + gh, sl, 0.45f, 0.75f, U(6), U(5), it.enabled ? 1.0f : 0.4f);
            row_ribbon = true;
        }
    }
    if (!row_ribbon) glide_row_.key = -1;   // next time straight there
    int y = top, last_shown = scroll_ - 1;
    for (int k = scroll_; k < n_opts; k++) {
        if (y + height(k, k == scroll_) > bottom) break;
        const Item& it = list[1 + k];
        const wchar_t* head = k == scroll_ ? (*group_name[k] ? group_name[k] : nullptr) : group[k];
        if (head) {
            if (k != scroll_) y += head_gap;
            int gw = text(ROW_MEDIUM, U(20), head, rows_x0, y + U(6), 0, {GROUP, GROUP});
            fill(rows_x0 + gw + U(14), y + U(20), rows_x1, y + U(20) + std::max(1, U(1)), PAGE_LINE, 1);
            y += head_h;
        }
        bool sel = 1 + k == selected_;
        // (the chosen one's band drawn above)
        int ty = y + (row_h - text_h) / 2, cy = y + row_h / 2;
        uint32_t lc = it.enabled ? PAGE_TEXT : PAGE_FAINT;
        text(ROW, label_px, it.label, rows_x0, ty, 0, {lc, lc, 0, 0, 1, U(2)});
        int right = rows_x1 - U(20), vx0;
        if (it.id == OPT_VOLUME || it.id == OPT_MUSIC || it.id == OPT_EFFECTS || it.id == OPT_PAD_SPEED) {   // ten segments
            int seg_w = U(15), sgap = U(5), seg_h = U(20);
            vx0 = right - 10 * seg_w - 9 * sgap;
            for (int s = 0; s < 10; s++) {
                int x0 = vx0 + s * (seg_w + sgap);
                bool lit = s < (it.id == OPT_VOLUME ? settings.volume : it.id == OPT_MUSIC ? settings.music : it.id == OPT_EFFECTS ? settings.effects : settings.pad_speed);
                uint32_t c = lit ? mix(0xBFE8FF, ACCENT_BRIGHT, float(s) / 9) : 0x2A3240;
                fill(x0 - 1, cy - seg_h / 2 - 1, x0 + seg_w + 1, cy + seg_h / 2 + 1, 0x000000, 0.8f);
                fill(x0, cy - seg_h / 2, x0 + seg_w, cy + seg_h / 2, c, sel || !lit ? 1.0f : 0.8f);
            }
        } else {
            uint32_t vc = it.enabled ? VALUE : PAGE_FAINT;
            vx0 = right - text(ROW, label_px, it.value, right, ty, 2, sel && it.enabled ? gold : Style{vc, vc, 0, 0, 1, U(2)});
        }
        if (sel && it.enabled && !rec) {   // (PLAYER 1 / 2 KEYS open their page: one arrow)
            if (it.id != OPT_KEYS_OPEN_P1 && it.id != OPT_KEYS_OPEN_P2) triangle(vx0 - U(20), cy, U(14), -1, GOLD_BOTTOM, 1);
            triangle(right + U(13), cy, U(14), +1, GOLD_BOTTOM, 1);
        }
        hit_[1 + k] = {rows_x0 - U(18), y, rows_x1 + U(4), y + row_h};
        values_[1 + k] = {vx0 - U(40), vx0 - U(4), right + U(2)};
        y += row_h;
        last_shown = k;
    }
    if (scroll_ > 0) {   // more rows above / below: arrows past the right end of the rows
        triangle(rows_x1 + U(30), top + U(14), U(18), -2, GOLD_BOTTOM, 1);
        more_up_ = {rows_x1 + U(10), top - U(8), rows_x1 + U(52), top + U(36)};
    }
    if (last_shown < n_opts - 1) {
        triangle(rows_x1 + U(30), bottom - U(14), U(18), 2, GOLD_BOTTOM, 1);
        more_down_ = {rows_x1 + U(10), bottom - U(36), rows_x1 + U(52), bottom + U(8)};
    }

    // The panel at the right: what the chosen row is and does
    const int px1 = w - mx, pad = U(wide ? 36.0f : 26.0f);
    panel_rect_ = {panel_x0, top - U(8), px1, bottom};
    fill(panel_x0, top - U(8), px1, bottom, PANEL, 0.9f);
    frame(panel_x0, top - U(8), px1, bottom, std::max(1, U(1)), PAGE_LINE, 1);
    light_bar((panel_x0 + px1) / 2, top - U(8), (px1 - panel_x0) / 2, std::max(2, U(4)));
    if (selected_ >= 0 && selected_ < n) {
        const Item& it = list[selected_];
        bool section = it.id == TABS, back = it.id == BACK;
        int x = panel_x0 + pad, py = top + U(22), inner = px1 - pad - x;
        const wchar_t* kicker = section ? L"SECTION" : back || n_opts <= 0 ? L"" : group_name[std::clamp(selected_ - 1, 0, n_opts - 1)];
        if (kicker && *kicker) text(ROW_MEDIUM, U(20), kicker, x, py, 0, {GROUP, GROUP});
        py += U(30);
        std::wstring title = section ? std::wstring(tab_label(tab_)) : it.label;
        int title_px = U(60);
        while (title_px > U(36) && measure(TITLE, title_px, title) > inner) title_px -= U(4);
        text(TITLE, title_px, title, x, py, 0, {0xFFFFFF, 0xE2EAF4, 0, 0, 1, U(3)});
        py += title_px + U(22);
        if (it.id == OPT_VOLUME || it.id == OPT_MUSIC || it.id == OPT_EFFECTS || it.id == OPT_PAD_SPEED) {
            text(ROW, U(34), it.value + L" / 10", x, py, 0, gold);
            py += U(52);
        } else if (!section && !back && !it.value.empty()) {
            int value_px = U(34);
            while (value_px > U(22) && measure(ROW, value_px, it.value) > inner) value_px -= U(2);
            text(ROW, value_px, it.value, x, py, 0, it.enabled ? gold : Style{PAGE_FAINT, PAGE_FAINT});
            py += U(52);
        }
        fill(x, py, px1 - pad, py + std::max(1, U(1)), PAGE_LINE, 1);
        py += U(24);
        std::wstring about = section ? std::wstring(tab_about(tab_)) + L".  " + it.hint : it.hint;
        for (const std::wstring& line : wrap(BODY, U(24), about, inner)) {
            if (py + U(34) > bottom - U(16)) break;
            text(BODY, U(24), line, x, py, 0, {0xD6DEEA, 0xD6DEEA});
            py += U(34);
        }
        if (it.id == OPT_CROSS_STYLE || it.id == OPT_CROSS_P1 || it.id == OPT_CROSS_P2) crosshair_preview(it.id, x, py + U(20), inner, bottom - U(16));
    }

    // The key help along the bottom
    fill(0, h - U(76), w, h, 0x000000, 0.5f);
    fill(0, h - U(76), w, h - U(76) + std::max(1, U(1)), PAGE_LINE, 1);
    struct Key { const wchar_t *pad, *key, *what; };
    std::vector<Key> keys = pad_prompts
        ? std::vector<Key>{{L"LS", nullptr, L"SELECT / CHANGE"}, {L"LB", nullptr, L""}, {L"RB", nullptr, L"SECTION"}, {L"B", nullptr, L"BACK"}}
        : std::vector<Key>{{nullptr, L"UP / DOWN", L"SELECT"}, {nullptr, L"LEFT / RIGHT", L"CHANGE"},
                           {nullptr, L"Q / E", L"SECTION"}, {nullptr, L"ESC", L"BACK"}};
    if (rec) keys = pad_prompts   // nothing to change
        ? std::vector<Key>{{L"LS", nullptr, L"SELECT"}, {L"LB", nullptr, L""}, {L"RB", nullptr, L"SECTION"}, {L"B", nullptr, L"BACK"}}
        : std::vector<Key>{{nullptr, L"UP / DOWN", L"SELECT"}, {nullptr, L"Q / E", L"SECTION"}, {nullptr, L"ESC", L"BACK"}};
    // PLAYER 1 / 2 KEYS: ENTER opens their page (no values to step through: CHANGE gone)
    const bool open_sel = selected_ > 0 && selected_ < n && (list[selected_].id == OPT_KEYS_OPEN_P1 || list[selected_].id == OPT_KEYS_OPEN_P2);
    const wchar_t* enter = open_sel ? L"OPEN" : L"LIST";
    if (!rec) keys.insert(keys.begin() + (pad_prompts ? 1 : 2), pad_prompts ? Key{L"A", nullptr, enter} : Key{nullptr, L"ENTER", enter});
    if (open_sel && !pad_prompts) keys.erase(keys.begin() + 1);
    int kh = U(34), kx = mx;
    for (const Key& k : keys) prompt(kx, h - U(38) - kh / 2, kh, k.pad, k.key, k.what);
}

bool Frontend::draw_loading(int w, int h, std::vector<uint32_t>& out) {
    if (w <= 0 || h <= 0) return false;
    const double now = now_seconds();
    const int step = int(now * 30);   // the siren light sweeping under LOADING, 30 places a second
    if (w != w_ || h != h_) {
        w_ = w;
        h_ = h;
        u_ = std::min(h / 1080.0f, w / 1440.0f);
        loading_step_ = -1;
        loading_base_.clear();
    }
    const size_t n = size_t(w) * h;
    if (step == loading_step_ && out.size() == n) return false;
    const bool fresh = loading_step_ < 0 || out.size() != n;
    loading_step_ = step;
    const std::wstring hint = loading_hint.empty() ? L"The credit goes in and the game starts: pick your stage" : loading_hint;
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    const int right = w - U(110), left = right - U(600), half = U(60), bar_h = std::max(2, U(4));
    const int y = int((LOGO_TOP + LOGO_H) * h_) + U(36) + U(104) + U(4) + U(32) * int(wrap(ITEM, U(24), hint, U(700)).size()) + U(18);
    if (loading_base_.size() != n || hint != loading_base_hint_) {
        // the picture but the light: once (its logo and its shading take long at a large size)
        loading_base_.assign(n, 0);
        px_ = loading_base_.data();
        hit_.clear();
        values_.clear();
        shade_backdrop();
        const int keep = selected_;
        selected_ = 0;
        draw_side_menu({{PLAY, L"LOADING", L"", hint}});
        selected_ = keep;
        loading_base_hint_ = hint;
        out = loading_base_;
        loading_rows[0] = 0, loading_rows[1] = h;
    } else if (fresh) {
        out = loading_base_;
        loading_rows[0] = 0, loading_rows[1] = h;
    } else {
        // only the light's rows from the picture without it
        const int y0 = std::clamp(y, 0, h), y1 = std::clamp(y + bar_h, 0, h);
        std::copy(loading_base_.begin() + ptrdiff_t(y0) * w, loading_base_.begin() + ptrdiff_t(y1) * w, out.begin() + ptrdiff_t(y0) * w);
        loading_rows[0] = y0, loading_rows[1] = y1;
    }
    // a red and blue light going to and fro under the description (draw_side_menu's places)
    px_ = out.data();
    const double k = 0.5 - 0.5 * std::cos(now * 2.6);
    light_bar(left + half + int(k * double(right - left - 2 * half)), y, half, bar_h);
    dirty_ = true;   // (the menu, when it opens again, draws itself anew)
    return true;
}

bool Frontend::draw(int w, int h, std::vector<uint32_t>& out) {
    if (!active() || w <= 0 || h <= 0) return false;
    if (slide_from_ >= 0) {   // a side menu's entries out, then the other page; or coming in
        int n = int(items().size());
        double t = now_seconds() - slide_from_;
        if (slide_out_ && t >= SLIDE_OUT_GAP * std::max(0, n - 1) + SLIDE_OUT) finish_slide();
        else if (!slide_out_ && t >= (slide_intro_ ? INTRO_GAP : SLIDE_IN_GAP) * std::max(0, n - 1) + (slide_intro_ ? INTRO_IN : SLIDE_IN)) {
            slide_from_ = -1;
            slide_intro_ = false;
        }
        dirty_ = true;
    }
    if (w != w_ || h != h_) {
        w_ = w;
        h_ = h;
        u_ = std::min(h / 1080.0f, w / 1440.0f);
        dirty_ = true;
    }
    if (splash()) {   // opaque, a new picture every refresh; then the main menu
        if (draw_splash(out)) return true;
        video_.close();
        video_on_ = false;
        open(Screen::Main);
    }
    if (!dirty_ && out.size() == size_t(w) * h) return false;
    gliding_ = false;
    // Main, Pause, DEBUG: what is under the entries (the paused game's darkening, the shade, the
    // logo) is the same picture after picture, made once (it took most of each picture's time,
    // so the entries moved at a low rate while they slid and glided)
    const bool side = !page() && screen_ != Screen::GunTest && screen_ != Screen::Keys;
    const int base_kind = screen_ == Screen::Pause ? 1 : PREVIEW_RELEASE && screen_ == Screen::Main ? 2 : 0;
    const bool base_ok = side && side_base_w_ == w && side_base_h_ == h && side_base_kind_ == base_kind &&
                         side_base_.size() == size_t(w) * h;
    if (base_ok) out = side_base_;
    else out.assign(size_t(w) * h, 0);   // clear: the game shows through
    px_ = out.data();
    hit_.clear();
    values_.clear();
    auto list = items();
    selected_ = std::clamp(selected_, 0, std::max(0, int(list.size()) - 1));
    if (page()) {   // the settings page (and the records in its look)
        draw_options_page(list, over_game());
        dirty_ = gliding_;
        if (drop_open_) draw_drop();
        return true;
    }
    if (screen_ == Screen::GunTest) {   // drawn again whenever the window says a gun changed (invalidate)
        draw_gun_test(over_game());
        dirty_ = false;
        return true;
    }
    if (screen_ == Screen::Keys) {   // drawn again when the window's key_rows change (invalidate)
        draw_keys(over_game());
        dirty_ = false;
        return true;
    }
    if (!base_ok) {
        if (screen_ == Screen::Pause) fill(0, 0, w, h, 0x000000, 0.45f);   // the frozen game further back
        shade_backdrop();
        if (base_kind == 2) police_tape();   // (at the top left, away from the entries)
        side_base_ = out;
        side_base_w_ = w, side_base_h_ = h, side_base_kind_ = base_kind;
    }
    draw_side_menu(list);
    dirty_ = slide_from_ >= 0 || gliding_;   // moving: drawn again every refresh
    return true;
}

// ---- GUN TEST (as Lost World's: src/ui/frontend.cpp there) ----

namespace {
constexpr uint32_t P1_COLOUR = 0x40C0FF, P2_COLOUR = 0xFF4040, NO_PLAYER = 0x8A93A0;   // the sights' colours (GunInputs)
}  // namespace

int Frontend::gun_player(const GunView& g, bool& picked) const {
    picked = !g.path.empty() && (g.path == settings.gun_p1 || g.path == settings.gun_p2);
    if (picked) return g.path == settings.gun_p1 ? 0 : 1;
    return g.player;
}

void Frontend::gun_fired(const std::string& path) {
    if (screen_ != Screen::GunTest || path.empty()) return;
    if (gun_step_ == 1) {
        settings.gun_p1 = path;
        settings.gun_p2.clear();
        gun_step_ = 2;
    } else if (gun_step_ == 2 && path != settings.gun_p1) {
        settings.gun_p2 = path;
        gun_step_ = 0;
        push(Action::SettingsChanged);
    }
    dirty_ = true;
}

void Frontend::draw_gun_test(bool over_game) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    const int w = w_, h = h_;
    fill(0, 0, w, h, PANEL, over_game ? 0.9f : 0.84f);
    const int margin = std::max(U(56), (w - U(1728)) / 2);
    text(TITLE, U(80), L"GUN TEST", margin, U(34), 0, {0xFFFFFF, 0xE2EAF4, 0, 0, 1, U(3)});
    light_bar(margin + U(38), U(134), U(36), std::max(2, U(5)));

    // What to do now
    int y = U(170);
    if (gun_step_) {
        text(TITLE, U(48), gun_step_ == 1 ? L"FIRE PLAYER 1'S GUN" : L"FIRE PLAYER 2'S GUN", margin, y, 0,
             {gun_step_ == 1 ? P1_COLOUR : P2_COLOUR, gun_step_ == 1 ? 0x2080C0u : 0xC02020u, EDGE, U(3)});
        y += U(64);
        text(BODY, U(23), gun_step_ == 1 ? L"Pull its trigger, wherever it points.  ESC: leave the guns as they were"
                                         : L"Now the other gun.  ESC: only one gun, player 2 joins with the next mouse to fire",
             margin, y, 0, {0xD6DEEA, 0xD6DEEA});
    } else {
        text(BODY, U(23), L"Move and fire each gun: its mark follows it, and its row lights up.  Each gun should move only its own mark.",
             margin, y + U(10), 0, {0xD6DEEA, 0xD6DEEA});
    }

    // The devices
    const int list0 = margin, list1 = std::min(w - margin, list0 + U(1100));
    const int row_h = U(86), top = U(290), bottom = h - U(250);
    const int shown = std::max(1, (bottom - top) / row_h);
    for (int i = 0; i < int(guns.size()) && i < shown; i++) {
        const GunView& g = guns[i];
        bool picked = false;
        const int pl = gun_player(g, picked);
        const uint32_t col = pl == 0 ? P1_COLOUR : pl == 1 ? P2_COLOUR : NO_PLAYER;
        const int ry = top + i * row_h;
        if (g.active) hgrad(list0, ry, list1, ry + row_h - U(8), col, 0.22f, 0.04f);
        else fill(list0, ry, list1, ry + row_h - U(8), 0x000000, 0.4f);
        fill(list0, ry, list0 + std::max(3, U(5)), ry + row_h - U(8), col, g.active ? 1.0f : 0.5f);
        const int cy = ry + (row_h - U(8)) / 2;
        pill(list0 + U(22), cy - U(22), list0 + U(66), cy + U(22), col, 1);   // its number, as on its mark
        text(ITEM, U(26), std::to_wstring(i + 1), list0 + U(44), cy - U(15), 1, {0x111111, 0x111111});
        const std::wstring name = g.name.size() > 40 ? g.name.substr(0, 39) + L"..." : g.name;
        text(ITEM, U(28), name, list0 + U(86), ry + U(8), 0,
             g.active ? Style{PALE_TOP, PALE_BOTTOM, EDGE, U(2)} : Style{PALE_TOP, PALE_BOTTOM, EDGE, U(2), 0.6f});
        std::wstring kind = g.absolute ? L"POINTS AT THE SCREEN (LIGHT GUN)" : L"MOVES THE POINTER (MOUSE)";
        if (!g.active) kind += L"  ·  IDLE";
        text(BODY, U(19), kind, list0 + U(86), ry + U(46), 0, {HINT, HINT});
        // its buttons and its player, at the right
        int x = list1 - U(24);
        const std::wstring who = pl < 0 ? L"NO PLAYER" : std::wstring(pl ? L"PLAYER 2" : L"PLAYER 1") + (picked ? L"" : L" (AUTO)");
        const int ww = measure(ITEM, U(24), who);
        text(ITEM, U(24), who, x, cy - U(14), 2, pl < 0 ? Style{DIM, DIM} : Style{col, col, EDGE, U(2)});
        x -= ww + U(36);
        for (int b = 1; b >= 0; b--) {   // TRIGGER, then RELOAD at its right
            const wchar_t* label = b ? L"RELOAD" : L"TRIGGER";
            const bool on = b ? g.reload : g.trigger;
            const int bw = measure(ITEM, U(19), label) + U(28);
            if (on) pill(x - bw, cy - U(17), x, cy + U(17), b ? 0xE8655A : 0x6FD17A, 1);
            else frame(x - bw, cy - U(17), x, cy + U(17), std::max(1, U(1.5f)), 0x5A574E, 1);
            text(ITEM, U(19), label, x - bw / 2, cy - U(11), 1, on ? Style{0x111111, 0x111111} : Style{DIM, DIM});
            x -= bw + U(12);
        }
    }
    if (guns.size() > size_t(shown))
        text(BODY, U(20), L"+ " + std::to_wstring(guns.size() - shown) + L" more", list0 + U(22), top + shown * row_h, 0, {HINT, HINT});

    // What it means: a single mouse, and how player 2 joins otherwise
    std::vector<std::wstring> notes;
    const int count = int(guns.size());
    if (count == 0)
        notes.push_back(L"Nothing has moved yet: move a mouse or point a gun at the screen.");
    else if (count == 1)
        notes.push_back(L"Only one mouse has moved so far.  If two guns move this same mark, they reach the game as one: "
                        L"set each gun as a mouse of its own in its software.");
    else if (settings.gun_p1.empty() && settings.gun_p2.empty())
        notes.push_back(L"Nothing picked: in a game, the second mouse to fire becomes player 2's gun.  ENTER picks them here once and for all.");
    if (quiet_mice)
        notes.push_back(std::to_wstring(quiet_mice) +
                        (quiet_mice == 1 ? L" more device Windows lists as a mouse has sent nothing (often a keyboard or a receiver): it shows up here once it moves."
                                         : L" more devices Windows lists as mice have sent nothing (often a keyboard or a receiver): they show up here once they move."));
    int ny = std::max(top + std::min(count, shown) * row_h + U(20), bottom - U(10));
    for (const std::wstring& note : notes)
        for (const std::wstring& line : wrap(BODY, U(22), note, list1 - list0 - U(20))) {
            text(BODY, U(22), line, list0 + U(10), ny, 0, {0xE8C890, 0xE8C890});
            ny += U(32);
        }

    // Each device's mark where it points: a ring in its player's colour (filled while it fires) and its number
    for (int i = 0; i < int(guns.size()); i++) {
        const GunView& g = guns[i];
        if (!g.has_pos || g.x < 0 || g.y < 0 || g.x >= w || g.y >= h) continue;
        bool picked = false;
        const int pl = gun_player(g, picked);
        const uint32_t col = pl == 0 ? P1_COLOUR : pl == 1 ? P2_COLOUR : 0xFFFFFF;
        const float r = std::max(12.0f, float(h) / 45.0f), t = std::max(2.0f, r / 5);
        const int b = int(r + t) + 2;
        for (int py = g.y - b; py <= g.y + b; py++)
            for (int px = g.x - b; px <= g.x + b; px++) {
                if (px < 0 || py < 0 || px >= w || py >= h) continue;
                const float d = std::sqrt(float((px - g.x) * (px - g.x) + (py - g.y) * (py - g.y)));
                float cov = std::clamp(t * 0.5f - std::abs(d - r) + 0.5f, 0.0f, 1.0f);
                if (g.trigger) cov = std::max(cov, std::clamp(r - d, 0.0f, 1.0f) * 0.55f);
                if (cov > 0) blend(px, py, col, cov);
            }
        text(ITEM, U(24), std::to_wstring(i + 1), g.x + b + U(4), g.y - b - U(10), 0, {col, col, EDGE, U(2)});
    }

    // The key help along the bottom
    fill(0, h - U(76), w, h, 0x000000, 0.5f);
    fill(0, h - U(76), w, h - U(76) + std::max(1, U(1)), PAGE_LINE, 1);
    const int kh = U(34), ky = h - U(38) - kh / 2;
    int kx = margin;
    back_rect_ = {};
    if (!gun_step_) {
        prompt(kx, ky, kh, L"A", L"ENTER", L"PICK THE GUNS");
        if (!settings.gun_p1.empty() || !settings.gun_p2.empty()) prompt(kx, ky, kh, L"Y", L"R", L"AUTOMATIC");
        const int x0 = kx;
        prompt(kx, ky, kh, L"B", L"ESC", L"BACK");
        back_rect_ = {x0, ky, kx, ky + kh};
    } else {
        prompt(kx, ky, kh, L"B", L"ESC", gun_step_ == 1 ? L"CANCEL" : L"ONLY ONE GUN");
    }
}

// ---- PLAYER 1 KEYS and PLAYER 2 KEYS (GUNS), as The Lost World's and Star Wars Trilogy's KEYS ----
// Each of the player's actions a row: its name and its two inputs, each a key of the keyboard, a
// joystick's button (a light gun in gamepad mode: a GUN4IR's START and SELECT) or a mouse's or
// light gun's right, middle, 4 or 5 button (runtime/bindings.h, kept in controls.ini). ENTER (a click)
// and the next key or button pressed changes the cell chosen; Q / E the other player's

namespace {
constexpr uint32_t LISTEN = 0xFFB347, NOTE = 0xE8C890, CELL_LINE = 0x46526A;
}  // namespace

void Frontend::open_keys(int player) {
    keys_player_ = std::clamp(player, 0, 1);
    keys_row_ = keys_col_ = 0;
    open(Screen::Keys);
}

bool Frontend::keys_key(MenuKey k) {
    dirty_ = true;
    if (key_listen >= 0) {   // the window takes every input meanwhile; Esc and BACK cancel
        if (k == MenuKey::Back) push(Action::BindCancel);
        return true;
    }
    const int acts = int(key_rows.size()) / 2;
    if (acts <= 0) {
        if (k == MenuKey::Back) back();
        return true;
    }
    switch (k) {
    case MenuKey::Up: keys_row_ = (keys_row_ + acts - 1) % acts; break;
    case MenuKey::Down: keys_row_ = (keys_row_ + 1) % acts; break;
    case MenuKey::Left: case MenuKey::Right: keys_col_ ^= 1; break;
    case MenuKey::Enter:   // the next key or button pressed is it
        key_row = keys_player_ * acts + keys_row_, key_slot = keys_col_;
        push(Action::BindKey);
        break;
    case MenuKey::Clear:   // none
        key_row = keys_player_ * acts + keys_row_, key_slot = keys_col_;
        push(Action::BindClear);
        break;
    case MenuKey::Reset:   // the player's keys as they came
        key_row = keys_player_;
        push(Action::BindReset);
        break;
    case MenuKey::TabPrev: case MenuKey::TabNext: case MenuKey::PageUp: case MenuKey::PageDown:   // the other player's
        keys_player_ ^= 1;
        break;
    case MenuKey::Back: back(); break;
    default: break;
    }
    return true;
}

void Frontend::keys_hover(int x, int y) {
    if (key_listen >= 0) return;
    for (int i = 0; i < int(keys_cells_.size()); i++)
        if (keys_cells_[size_t(i)].has(x, y) && (i / 2 != keys_row_ || i % 2 != keys_col_)) {
            keys_row_ = i / 2, keys_col_ = i % 2;
            dirty_ = true;
        }
}

void Frontend::keys_click(int x, int y) {
    if (back_rect_.has(x, y)) {   // BACK, or CANCEL while it listens
        keys_key(MenuKey::Back);
        return;
    }
    if (key_listen >= 0) return;
    for (int i = 0; i < int(keys_cells_.size()); i++)
        if (keys_cells_[size_t(i)].has(x, y)) {
            keys_row_ = i / 2, keys_col_ = i % 2;
            keys_key(MenuKey::Enter);
            return;
        }
}

void Frontend::draw_keys(bool over_game) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    const int w = w_, h = h_;
    fill(0, 0, w, h, PANEL, over_game ? 0.9f : 0.84f);
    const int margin = std::max(U(56), (w - U(1728)) / 2);
    const int p = keys_player_;
    const uint32_t col = p ? P2_COLOUR : P1_COLOUR;
    text(TITLE, U(80), p ? L"PLAYER 2 KEYS" : L"PLAYER 1 KEYS", margin, U(34), 0, {0xFFFFFF, 0xE2EAF4, 0, 0, 1, U(3)});
    light_bar(margin + U(38), U(134), U(36), std::max(2, U(5)));
    text(ROW_MEDIUM, U(24), std::wstring(over_game ? L"Pause  ›  Settings" : L"Main menu  ›  Options") + L"  ›  Guns  ›  " +
                                (p ? L"Player 2 keys" : L"Player 1 keys"),
         margin + U(92), U(120), 0, {PAGE_DIM, PAGE_DIM});

    const int list0 = margin, list1 = std::min(w - margin, list0 + U(1100));
    int y = U(180);
    const std::wstring about = std::wstring(L"Two for each control, besides ") + (p ? L"6 and 2" : L"5 and 1") +
                               L" (coin and START), the mice, the light guns and the gamepads.  A key, a joystick's button "
                               L"(a light gun in gamepad mode) or a light gun's right, middle, 4 or 5 button.";
    for (const std::wstring& line : wrap(BODY, U(23), about, list1 - list0 - U(20))) {
        text(BODY, U(23), line, margin, y, 0, {0xD6DEEA, 0xD6DEEA});
        y += U(32);
    }

    // The controls
    const int acts = int(key_rows.size()) / 2;
    const int label_w = U(300), gap = U(16);
    const int cell_w = std::max(U(120), (list1 - list0 - label_w - gap * 2) / 2);
    const int top = std::max(y + U(24), U(270));
    const int row_h = acts ? std::clamp((h - U(220) - top) / acts, U(40), U(64)) : U(64);
    keys_row_ = std::clamp(keys_row_, 0, std::max(0, acts - 1));
    keys_cells_.clear();
    for (int a = 0; a < acts; a++) {
        const KeyRow& r = key_rows[size_t(p * acts + a)];
        const int ry = top + a * row_h, rb = ry + row_h - U(6);
        const bool row_on = a == keys_row_;
        fill(list0, ry, list1, rb, 0x000000, 0.4f);
        if (row_on) hgrad(list0, ry, list1, rb, col, 0.22f, 0.04f);
        fill(list0, ry, list0 + std::max(3, U(5)), rb, col, row_on ? 1.0f : 0.4f);
        const int px = std::min(U(28), (rb - ry) * 3 / 5);
        text(ITEM, px, r.label, list0 + U(26), ry + (rb - ry - px) / 2 - U(2), 0,
             row_on ? Style{0xFFFFFF, 0xE2EAF4, EDGE, U(2)} : Style{PALE_TOP, PALE_BOTTOM, EDGE, U(2), 0.9f});
        for (int c = 0; c < 2; c++) {
            const int x0 = list0 + label_w + c * (cell_w + gap), x1 = x0 + cell_w;
            const int y0 = ry + U(6), y1 = rb - U(6);
            const bool on = row_on && c == keys_col_;
            const bool listen = key_listen == p * acts + a && key_listen_slot == c;
            fill(x0, y0, x1, y1, 0x000000, 0.45f);
            frame(x0, y0, x1, y1, std::max(1, on || listen ? U(2.5f) : U(1.5f)), listen ? LISTEN : on ? col : CELL_LINE, on || listen ? 1.0f : 0.8f);
            std::wstring v = listen ? std::wstring(L"PRESS A KEY OR BUTTON") : r.slot[c].empty() ? std::wstring(L"NONE") : r.slot[c];
            const int vpx = std::min(U(22), (y1 - y0) * 3 / 5);
            if (measure(ITEM, vpx, v) > cell_w - U(24)) {   // a long device name: as much as fits
                while (v.size() > 1 && measure(ITEM, vpx, v + L"...") > cell_w - U(24)) v.pop_back();
                v += L"...";
            }
            text(ITEM, vpx, v, (x0 + x1) / 2, (y0 + y1 - vpx) / 2 - U(2), 1,
                 listen ? Style{LISTEN, LISTEN} : !r.slot[c].empty() ? Style{VALUE, VALUE, EDGE, U(2)} : Style{DIM, DIM});
            keys_cells_.push_back({x0, y0, x1, y1});
        }
    }

    // What just happened: a key that is always something else, a gun's trigger, an input moved
    int ny = top + acts * row_h + U(14);
    if (!key_listen_hint.empty())
        for (const std::wstring& line : wrap(BODY, U(22), key_listen_hint, list1 - list0 - U(20))) {
            text(BODY, U(22), line, list0 + U(10), ny, 0, {NOTE, NOTE});
            ny += U(32);
        }

    // The key help along the bottom
    fill(0, h - U(76), w, h, 0x000000, 0.5f);
    fill(0, h - U(76), w, h - U(76) + std::max(1, U(1)), PAGE_LINE, 1);
    const int kh = U(34), ky = h - U(38) - kh / 2;
    int kx = margin;
    if (key_listen >= 0) {
        const int x0 = kx;
        prompt(kx, ky, kh, L"B", L"ESC", L"CANCEL");
        back_rect_ = {x0, ky, kx, ky + kh};
    } else {
        prompt(kx, ky, kh, L"A", L"ENTER", L"CHANGE");
        if (!pad_prompts) prompt(kx, ky, kh, nullptr, L"DEL", L"NONE");
        prompt(kx, ky, kh, L"Y", L"R", L"AS THEY CAME");
        prompt(kx, ky, kh, L"LB", L"Q / E", p ? L"PLAYER 1" : L"PLAYER 2");
        const int x0 = kx;
        prompt(kx, ky, kh, L"B", L"ESC", L"BACK");
        back_rect_ = {x0, ky, kx, ky + kh};
    }
}
