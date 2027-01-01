// PC front end: the main menu (Play, Options, Records, Quit) shown at launch over the
// arcade attract loop, and the pause menu Esc opens during the game.
//
// From Sega Rally 2's (SegaRally2Native, src/ui/frontend.*): the same pages,
// layout and behaviour, with what Virtua Cop 2 has no use for left out and the
// game's own look: the yellow-to-orange letters of INSERT COIN(S), police blue
// for the bands, a red and blue light bar, and the lock-on sight as the mark
// of the chosen entry.
//
// Drawn on the CPU into a full-window BGRA picture (premultiplied alpha, clear
// where the game shows through) with the OFL fonts in third_party/fonts; the
// window puts it over the game's picture. Nothing here knows about the window
// or the system: keys, pointer and gamepad arrive already translated
// (runtime/sdl_front.h), so the pages can be drawn to files in tests.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "splash_video.h"
#include "../runtime/stats.h"
#include "toast_motion.h"

struct FrontendSettings {
    // MODE's choices (display_mode)
    struct Mode { enum : int { WINDOW, BORDERLESS, FULLSCREEN, COUNT }; };
    // ASPECT's choices (Look::aspect), in the order of ASPECTS
    struct AspectId { enum : int { AUTO, R32_9, R21_9, R16_9, R4_3 }; };
    // ANTI-ALIASING's choices (Look::aa), as settings.ini numbered them first
    struct Aa { enum : int { MSAA, DLAA, OFF, DLSS_QUALITY, DLSS_BALANCED, DLSS_PERFORMANCE, DLSS_ULTRA, FXAA, COUNT }; };

    int display_mode = Mode::WINDOW;   // MODE: window, borderless (the desktop's resolution), exclusive full screen
    int res_w = 0, res_h = 0;  // RESOLUTION: the window's inside, or the full-screen mode (0: default window / the desktop's)
    // EXPERIENCE: 0 PC EDITION (the menu at launch, the enhanced picture), 1 ARCADE
    // ORIGINAL (straight to the cabinet's screens, the picture as it was). The choice
    // for the next start; `running` is the one this run was started with
    int experience = 0, running = 0;
    // How the picture looks. Each experience keeps its own: PC EDITION's at the top
    // of settings.ini, ARCADE ORIGINAL's in its [arcade] section
    // ASPECT's choices, by Look::aspect: the name in settings.ini and on the command line
    // (--aspect), and the widest picture it allows (width / height; AUTO: as wide as 32:9)
    struct Aspect { const char* key; float widest; };
    static constexpr int ASPECT_COUNT = 5;
    static constexpr Aspect ASPECTS[ASPECT_COUNT] = {
        {"auto", 32.f / 9.f}, {"32:9", 32.f / 9.f}, {"21:9", 64.f / 27.f}, {"16:9", 16.f / 9.f}, {"4:3", 4.f / 3.f}};
    struct Look {
        int aspect = AspectId::R16_9;   // ASPECT: AUTO (fills the window), 32:9, 21:9, 16:9, 4:3 (the cabinet's)
        int scale_3d = 0;      // 3D RESOLUTION: 0 AUTO (the window's), else this many times the board's 496 x 384
        bool smooth = true;    // FILTER: the picture stretched smoothly to the window (false: sharp pixels)
        int aa = Aa::FXAA;     // ANTI-ALIASING (Aa); FXAA on a first start (no settings.ini yet)
        int msaa = 4;          // MSAA SAMPLES: 2, 4 or 8 per pixel (with ANTI-ALIASING MSAA; at most what the card does)
        int saturation = 100;  // colour saturation in % (100 = original)
        int gamma = 100;       // gamma x 100 (100 = original, higher = brighter)
        bool sharpen = true;   // contrast adaptive sharpening
        bool sun = true;       // SUN: the scene lit by a sun fixed in the world (the arcade's light turns with the camera)
        bool shadows = true;   // SUN SHADOWS: the sun's shadows, cast by the scenery and the enemies (with SUN)
        bool hdr = true;       // HDR lighting
        bool ao = true;        // ambient occlusion
        int bloom = 2;         // glow around bright things: 0 off, 1 low, 2 medium, 3 high
        int ray_tracing = 2;   // traced through the scene: 0 off, 1 shadows, 2 also ambient occlusion
        bool reflections = true;   // the scene mirrored on glass and metal (ray tracing)
        bool hd_hud = true;    // redrawn HUD and screens (false: the ROM's own graphics)
        bool shot_flash = false;   // the cabinet's white flash over the screen at each shot (off on a first start: no settings.ini yet; ARCADE ORIGINAL's on)
        bool alpha_blending = true;   // ALPHA BLENDING: shadows, glass and car windows blended half over what is behind (off: on every other pixel, as on the cabinet)
        bool cutouts = true;   // SMOOTH CUTOUTS: trees, palms, fences and signs (the see-through textures) with smooth outlines blended over what is behind (false: cut out on whole pixels, as the board drew them)
        bool sky = true;       // the sky stretched over the picture with a soft filter, no pixels or bands (false: the board's pixels); not a menu row: PC EDITION's always, off in ARCADE ORIGINAL
        bool textures = true;  // TEXTURE FILTERING: each pixel's own texture level and anisotropic lookups, no shimmer on fine textures (false: the board's one level per polygon); not a menu row: PC EDITION's always, off in ARCADE ORIGINAL
        bool motion = true;    // MOTION: SMOOTH, the 3D also drawn between the game's frames at the monitor's rate (false: ORIGINAL); the attract always ORIGINAL
        // ARCADE ORIGINAL's: the cabinet's 4:3 picture with nothing added
        static Look arcade();
    };
    Look look[2];              // [0] PC EDITION's, [1] ARCADE ORIGINAL's
    Look& cur() { return look[running]; }
    const Look& cur() const { return look[running]; }
    bool vsync = true;         // VSYNC: pictures in step with the monitor (off: at once; the sound paces the game)
    bool sync_monitor = false; // SYNC TO MONITOR: on a monitor at about 57.5 Hz, one frame of the game for each refresh and none drawn between them (MOTION then waits, as it was)
    bool smooth_motion() const { return cur().motion && !sync_monitor; }
    int volume = 5;            // 0..10 (output gain)
    int music = 10;            // MUSIC: 0..10, the music's part of VOLUME
    int effects = 10;          // EFFECTS: 0..10, the effects' and voices' part of VOLUME
    bool mice = true;          // SECOND MOUSE: a second mouse or light gun is player 2's gun (Windows)
    bool gun_outputs = false;  // GUN OUTPUTS: the recoil and the rest for the guns' force-feedback programs (TCP 8000, runtime/game_outputs.h)
    int language = 0;          // LANGUAGE: the game's texts, 0 ENGLISH (the export version's), 1 JAPANESE (the board's own, COUNTRY JPN); runtime/game_state.h
    bool edge_reload = true;   // EDGE RELOAD: a shot at the picture's very edge (or beside the window) reloads, as a light gun's off the screen (false: only reload buttons)
    bool crosshair = true;     // CROSSHAIRS: the sights drawn on the picture and the pointer over it
    int crosshair_style = 1;   // CROSSHAIR STYLE: 0 the drawn sights, 1 the players' own pictures when there are (runtime/crosshairs.h)
    int pad_speed = 5;         // 1..10: how fast the gamepad and the keyboard move their sight
    int pad_player = 0;        // GAMEPAD PLAYER: 0 AUTO (by who joins), 1 player 1 (with the mouse), 2 player 2
    int gun_border = 0;        // WHITE BORDER: 0 off, 1..5 % of the screen's height (Sinden light guns), as The Lost World's
    std::string gun_p1, gun_p2; // the guns picked in GUN TEST: device paths ("" = the first and second to fire)
    // DEBUG's last choice (from 0; the stage is the stage select's FILE): settings.ini's
    // "debug = FILE,AREA,WAVE,INVINCIBLE", numbered from 1, written once DEBUG was used
    int debug_stage = 0, debug_area = 0, debug_wave = 0;
    bool debug_invincible = false;
    // DEBUG in the main menu: off for players; "debug_menu = 1" in settings.ini (or --debug) shows it
    bool debug_menu = false;
    // OLD RENDERER: the 3D placed polygon by polygon as the board did, before the new renderer (drawn
    // by the graphics card from the game's models, the wide screen's sides from the world map) was
    // everyone's. No row: "old_renderer = 1" in settings.ini (only written when on), a way back if a
    // card draws the new one wrong. The "new_renderer" key of its trial is not read any more
    bool old_renderer = false;
    // WORLD MAP (tests, before it is the only way): "world_map = 1" in settings.ini (only written when on)
    bool world_map = false;

    // settings.ini; missing keys keep their current value
    void load(const char* path);
    void save(const char* path) const;
    std::string text() const;   // what save() writes: one "key = value" line per setting, then [arcade]
};

// Keys of the menu, whatever sent them (keyboard or gamepad)
// Clear: Delete (KEYS: that cell's input gone); Reset: R or the pad's Y (GUN TEST's AUTOMATIC, KEYS' DEFAULTS)
enum class MenuKey { Up, Down, Left, Right, Enter, Back, TabPrev, TabNext, PageUp, PageDown, Clear, Reset };

struct MenuRect {
    int left = 0, top = 0, right = 0, bottom = 0;
    bool has(int x, int y) const { return x >= left && x < right && y >= top && y < bottom; }
};

struct MenuFont;   // a font file and its measures (frontend.cpp)

class Frontend {
public:
    enum class Screen { None, Splash, Main, Options, Pause, GunTest, Keys, Debug, Records };
    // DisplayChanged: MODE / RESOLUTION, for the window to apply at once
    // Restart: the machine from its reset (the other EXPERIENCE)
    // StartDebug: DEBUG's START, a game on to settings.debug_* (runtime/debug_jump.h)
    // PickCrosshair: PLAYER 1 / 2 PICTURE, the system's file dialog for crosshair_pick's picture
    // BindKey: a cell of PLAYER 1 / 2 KEYS chosen (key_row, key_slot): the window listens for its
    // key (runtime/bindings.h); BindClear: Delete on one; BindReset: R, the player's keys as they
    // came (key_row: the player); BindCancel: Esc while it listens
    enum class Action { None, Play, Resume, Quit, QuitToMenu, SettingsChanged, DisplayChanged, Restart, StartDebug, PickCrosshair,
                        BindKey, BindClear, BindReset, BindCancel };

    Frontend();
    ~Frontend();
    // font_dir: third_party/fonts; res_dir: res (pad/ button pictures, menu/ the credit)
    bool init(const std::string& font_dir, const std::string& res_dir);

    void open(Screen s);
    // the logo at launch, then the main menu (straight to it without a logo file)
    void open_splash();
    bool splash() const { return screen_ == Screen::Splash; }
    void skip_splash();
    void close() { open(Screen::None); }
    Screen screen() const { return screen_; }
    bool active() const { return screen_ != Screen::None; }
    // The menu is over the frozen game (pause and its settings)
    // the main menu's background (res/menu/background.jpg) in place of the game: -1 none (the
    // game shows), 0 the picture, 1 blurred behind the options
    int backdrop() const { return backdrop_.w <= 0 || !active() || splash() || over_game() ? -1 : page() || screen_ == Screen::Keys ? 1 : 0; }   // (PLAYER 1 / 2 KEYS: blurred, as the options they open from)
    const std::vector<uint32_t>& backdrop_pixels(int& w, int& h) const { w = backdrop_.w; h = backdrop_.h; return backdrop_.px; }
    bool over_game() const { return screen_ == Screen::Pause || ((screen_ == Screen::Options || screen_ == Screen::GunTest || screen_ == Screen::Keys) && options_from_pause_); }

    // GUN TEST (Controls, as Lost World's): every mouse and light gun Windows lists, kept up to
    // date by the window while the page is open (runtime/raw_mice.h); ENTER picks the players'
    // guns by firing them, kept in settings gun_p1 / gun_p2
    struct GunView {
        std::string path;      // what settings.ini keeps
        std::wstring name;
        bool absolute = false; // reports positions over the screen: a light gun (or a tablet)
        bool active = false;   // reported in the last second
        bool has_pos = false;
        int x = 0, y = 0;      // pixels of the menu's picture
        bool trigger = false, reload = false;
        int player = -1;       // whose gun it is now (0, 1; -1 none)
        bool operator==(const GunView&) const = default;
    };
    std::vector<GunView> guns;   // those that have reported something since the start
    int quiet_mice = 0;          // and how many others Windows lists that never did
    bool gun_test_open() const { return screen_ == Screen::GunTest; }
    bool picking_guns() const { return screen_ == Screen::GunTest && gun_step_ > 0; }
    void gun_fired(const std::string& path);   // a left button press from that device

    // Input; true when the menu used it
    bool key(MenuKey k);
    void mouse_move(int x, int y);
    void click(int x, int y);
    void wheel(int x, int y, int delta);
    // Actions picked since the last call, oldest first
    std::vector<Action> take_actions();

    FrontendSettings settings;
    std::vector<std::pair<int, int>> resolutions;   // the monitor's, smallest first (the window fills it in)
    int client_w = 0, client_h = 0, desktop_w = 0, desktop_h = 0;   // the window's inside, the desktop
    int refresh_hz = 60;       // its monitor's (the window fills it in)
    bool refresh_fits = false; // about the game's: SYNC TO MONITOR can work
    std::wstring gamepads;      // the pads connected, for the CONTROLS section ("" = none)
    bool pad_prompts = false;   // a gamepad drives the menu: its buttons in the key help, not the keyboard's
    bool mice_available = true; // SECOND MOUSE can be turned on here (Windows)
    int crosshair_pick = 0;     // PickCrosshair's player (0, 1)
    bool crosshair_own[2] = {}; // crosshair.png / crosshair_p2.png are beside the game (set_crosshair)
    std::wstring outputs_note;  // what GUN OUTPUTS' server is doing (the window: waiting, its programs connected, the port taken)
    std::wstring crosshair_note[2];   // what came of the last PLAYER 1 / 2 PICTURE (the window: saved, or not a picture)
    // GUNS > PLAYER 1 KEYS and PLAYER 2 KEYS (as The Lost World's and Star Wars Trilogy's KEYS):
    // a page, the player's eight actions a row each with its two inputs, player 1's then player
    // 2's (runtime/bindings.h, the window fills them in). key_listen / key_listen_slot: the cell
    // waiting for its input (-1 none), key_listen_text what it says meanwhile and key_listen_hint
    // what just happened (a key the game keeps, an input taken from another action)
    struct KeyRow {
        std::wstring label, value, hint;
        std::wstring slot[2];   // the two inputs' names ("": none)
        std::wstring fixed;     // COIN and START's own key, always theirs ("": none)
        bool operator==(const KeyRow&) const = default;
    };
    std::vector<KeyRow> key_rows;
    bool keys_default[2] = {true, true};   // each player's keys as they came (R)
    int key_listen = -1, key_listen_slot = 0;
    std::wstring key_listen_text, key_listen_hint;
    int key_row = 0, key_slot = 0;   // BindKey / BindClear's action (key_rows' row) and its cell
    // A player's crosshair picture with CROSSHAIR STYLE CUSTOM (0xAARRGGBB straight alpha; empty:
    // none), shown under the description of the crosshair rows at its size on a 1080-line screen;
    // own: the player's own file (player 2 without one: player 1's picture)
    void set_crosshair(int player, bool own, const std::vector<uint32_t>& px, int w, int h);
    // RECORDS (runtime/stats.h): the achievements and the totals; the window keeps this copy up to
    // date while the main menu or the records are open
    StatsView records;
    bool records_open() const { return screen_ == Screen::Records; }
    // The notice of a new achievement (toast_motion.h), as the other recomps show it: its panel
    // drawn once into `out` (premultiplied) for a window win_w x win_h, and where it goes
    toast_motion::Box draw_toast(const std::wstring& name, const std::wstring& what, int win_w, int win_h,
                                 std::vector<uint32_t>& out);
    bool gpu = true;            // the GPU draws the 3D (else the CPU, at the board's resolution: no 3D RESOLUTION)
    bool can_quit_to_menu = true;
    // DEBUG (testing, red): in the main menu, a game started further on in a stage. Hidden unless
    // asked for (settings.debug_menu, --debug: the window sets it). The waves of each FILE's areas
    // (0: no such area) come from the program (the window fills them in)
    bool show_debug = false;
    int debug_waves[3][3] = {};
    // What this build's renderer can do: the options of the rest are shown, greyed,
    // as what is to come (the window fills it in)
    struct Has {
        bool widescreen = false, msaa = false, dlss = false, color = false, sharpen = false, fxaa = false;
        int msaa_counts = 2 | 4 | 8;   // MSAA SAMPLES the card can do (bit n: n samples)
        bool sun = false, shadows = false, hdr = false, ao = false, bloom = false, ray_tracing = false, hd_hud = false;
    } has;
    // an ANTI-ALIASING choice this build's renderer does (OFF always)
    bool aa_available(int aa) const {
        using Aa = FrontendSettings::Aa;
        return aa == Aa::OFF || (aa == Aa::MSAA ? has.msaa : aa == Aa::FXAA ? has.fxaa : has.dlss);
    }

    // Redraws into `out` (w x h, BGRA premultiplied) when something changed or
    // the size did; true if it did
    bool draw(int w, int h, std::vector<uint32_t>& out);
    // After PLAY, until the game shows its own screens: the main menu's look with LOADING where
    // PLAY was (the menu itself closed: the game takes the credit). False while unchanged
    // Only the siren light changes from one call to the next: the rest is drawn once into
    // loading_base_, and `out` gets back from it only the rows of the light, loading_rows (all of
    // them the first time, loading_step_ -1, as `out` held another picture then)
    bool draw_loading(int w, int h, std::vector<uint32_t>& out);
    int loading_step_ = -1;
    int loading_rows[2] = {0, 0};   // the rows draw_loading changed in `out`: from, to (not included)
    std::wstring loading_hint;   // under LOADING in place of PLAY's description (DEBUG's START: where it goes)
    void invalidate() { dirty_ = true; }
    // A PNG (or JPEG) file as 0xAARRGGBB with straight alpha (also the crosshair pictures, runtime/crosshairs.h)
    static bool load_image(const std::string& path, std::vector<uint32_t>& px, int& w, int& h);

private:
    enum Id {
        PLAY, OPTIONS, QUIT, BACK, RESUME, SETTINGS, QUIT_TO_MENU, PAUSE_QUIT, PAUSE_RESTORE, PC_EDITION, TABS,
        RECORDS, REC_ROW,   // REC_ROW: a row of RECORDS (nothing to change)
        DEBUG, DEBUG_STAGE, DEBUG_AREA, DEBUG_WAVE, DEBUG_INVINCIBLE, DEBUG_START,
        OPT_FIRST,   // (no row: the ids after it are options)
        OPT_EXPERIENCE,
        OPT_DISPLAY, OPT_RESOLUTION, OPT_ASPECT, OPT_VSYNC, OPT_SYNC, OPT_SCALE, OPT_FILTER, OPT_AA, OPT_MSAA,
        OPT_SAT, OPT_GAMMA, OPT_SHARPEN,
        OPT_SUN, OPT_SHADOWS, OPT_HDR, OPT_AO, OPT_BLOOM, OPT_RT, OPT_REFLECT, OPT_HUD, OPT_FLASH, OPT_ALPHA, OPT_CUTOUTS, OPT_MOTION,
        OPT_VOLUME, OPT_MUSIC, OPT_EFFECTS,
        OPT_CONNECTED, OPT_PAD_PLAYER, OPT_MICE, OPT_GUN_TEST, OPT_EDGE_RELOAD, OPT_CROSSHAIR, OPT_CROSS_STYLE, OPT_CROSS_P1, OPT_CROSS_P2, OPT_PAD_SPEED, OPT_GUN_OUTPUTS,
        OPT_GUN_BORDER, OPT_KEYS_OPEN_P1, OPT_KEYS_OPEN_P2,
        OPT_LANGUAGE,
    };
    struct Item {
        Id id;
        std::wstring label, value, hint;
        bool enabled = true;
        int index = 0;
    };
    // PLAYER 1 / 2 KEYS' page (Screen::Keys, frontend_keys.cpp): whose, the row and cell chosen
    int keys_player_ = 0, keys_row_ = 0, keys_col_ = 0;
    std::vector<MenuRect> keys_cells_;   // where each cell was drawn (row * 2 + cell)
    void open_keys(int player);
    bool keys_key(MenuKey k);
    void keys_hover(int x, int y);
    void keys_click(int x, int y);
    void draw_keys(bool over_game);
    struct Mask {   // text coverage (0..255) with `pad` pixels around the text box
        int w = 0, h = 0, pad = 0, text_w = 0, text_h = 0;
        int grad0 = 0, grad1 = 0;   // rows of the colour gradient (top of the capitals to the baseline)
        std::vector<uint8_t> a, e;  // letters, letters grown by the outline width
    };
    struct Style {
        uint32_t top, bottom;   // gradient (0xRRGGBB)
        uint32_t edge = 0;      // outline colour
        int edge_px = 0;
        float alpha = 1;
        int shadow = 0;         // drop shadow offset (pixels), black
    };
    // TITLE: Saira ExtraCondensed Bold (headings), ITEM: Barlow Condensed Bold,
    // MONO: Share Tech Mono, and for the settings page ROW: Barlow Condensed
    // SemiBold (its rows), ROW_MEDIUM: Barlow Condensed Medium (group names, key
    // help), BODY: Barlow Regular (descriptions); LOGO: Barlow Condensed Bold
    // Italic (the game's name)
    enum Family { TITLE, ITEM, MONO, ROW, ROW_MEDIUM, BODY, LOGO, FAMILY_COUNT };

    std::vector<Item> items() const;
    void activate(const Item& it, int dir);
    void back();
    int index_of(Id id) const;   // the entry with that id in the current screen (0 if none)
    static bool debug_row(Id id) { return id >= DEBUG && id <= DEBUG_START; }   // red, not part of the game
    // DEBUG's rows that LEFT and RIGHT change
    static bool debug_choice(Id id) { return id >= DEBUG_STAGE && id <= DEBUG_INVINCIBLE; }
    void debug_step(Id id, int dir);
    void debug_clamp();   // an area that exists, a wave of it
    void push(Action a) { actions_.push_back(a); }
    void select(int index);

    const Mask& mask(Family f, int px, const std::wstring& text, int edge_px);
    int text(Family f, int px, const std::wstring& s, int x, int y, int align, const Style& st);
    int measure(Family f, int px, const std::wstring& s);
    void fill(int x0, int y0, int x1, int y1, uint32_t rgb, float alpha);
    void triangle(int x, int y, int size, int dir, uint32_t rgb, float alpha);
    void blend(int x, int y, uint32_t rgb, float a);
    void hgrad(int x0, int y0, int x1, int y1, uint32_t rgb, float a0, float a1);
    // A slanted blue band: left edge leaning right by `slant` at the top (the
    // right edge too), alpha a0 to a1 across, and a thin one (width sw) a gap before it
    void ribbon(int x0, int y0, int x1, int y1, int slant, float a0, float a1, int gap, int sw, float alpha);
    void vgrad(int x0, int y0, int x1, int y1, uint32_t rgb, float a0, float a1);
    void frame(int x0, int y0, int x1, int y1, int t, uint32_t rgb, float alpha);
    void pill(int x0, int y0, int x1, int y1, uint32_t rgb, float alpha);
    // The game's lock-on sight, the mark of the chosen entry: a yellow ring with four red ticks
    void sight(int cx, int cy, int r, float alpha);
    // The light bar of a patrol car: a red half and a blue half, lit in the middle of each
    void light_bar(int cx, int y, int half_w, int h);
    // The early preview release: police tape across the main menu's top-left corner
    void police_tape();
    std::vector<std::wstring> wrap(Family f, int px, const std::wstring& s, int max_w);

    struct Picture {
        std::vector<uint32_t> px;   // BGRA, straight alpha
        int w = 0, h = 0;
    };
    Picture credit_;
    Picture crosshair_pic_[2];     // set_crosshair: the players' crosshair pictures, for the preview
    // The preview of the crosshair rows: the pictures centred in a dark box from py down
    void crosshair_preview(Id id, int x, int py, int inner, int bottom);
    Picture logo_;                 // res/menu/logo.png, over the main menu's column
    Picture backdrop_;             // res/menu/background.jpg, the main menu's background
    // The logo at launch (PC EDITION): splash_snicolast.mp4 played by Windows, else
    // splash_snicolast.png faded in and out; any key, click or button hurries it
    Picture splash_pic_;
    SplashVideo video_;
    bool video_on_ = false;
    double splash_from_ = 0, skip_from_ = -1, video_end_ = -1;
    float skip_level_ = 0, video_level_ = 0;
    std::vector<uint32_t> splash_px_, video_px_;
    int splash_px_w_ = 0, splash_px_h_ = 0, video_pw_ = 0, video_ph_ = 0;
    bool draw_splash(std::vector<uint32_t>& out);         // false: it has ended
    bool draw_splash_video(std::vector<uint32_t>& out);
    void sprite(const Picture& p, int x0, int y0, int w, int h);      // with its transparency
    // The gamepad's buttons in the key help (res/pad/<button>.png, CC0); w = 0:
    // none, a drawn disc or pill instead
    std::map<std::wstring, Picture> pad_icons_;
    const Picture& pad_icon(const std::wstring& button);
    // One entry of the key help at (x, y), h high: the gamepad's button when
    // pad_prompts (else the key, in a keycap), then what it does. x moves past
    // it. prompt_width: how far it moves x
    void prompt(int& x, int y, int h, const wchar_t* pad_button, const wchar_t* key, const wchar_t* what);
    int prompt_width(int h, const wchar_t* pad_button, const wchar_t* key, const wchar_t* what);
    void shade_backdrop();            // darker at the right and the bottom, the game's name
    // Main and Pause: a column at the right under the game's name
    void draw_side_menu(const std::vector<Item>& list);
    // The entries come in from the right one after the other when a side menu
    // opens, and go out before the settings page. Drawn every refresh
    // meanwhile; keys and clicks finish it at once
    double slide_from_ = -1;          // the time the current half began (-1: still)
    bool slide_out_ = false;          // going out (else coming in)
    bool slide_intro_ = false;        // the menu coming up: only in, a little slower
    Screen slide_to_ = Screen::Main;  // the page coming in
    int slide_sel_ = 0;               // its entry chosen
    void slide_to(Screen s, int sel);
    void finish_slide();
    int slide_offset(int i) const;    // how far right entry i is, in pixels
    // The chosen entry's band gliding to the next one (0.13 s, easing out)
    // instead of jumping; `key` changes (another page or section, a new window
    // size): straight there. Drawn every refresh while it moves
    struct Glide {
        float from = 0, to = 0, from_h = 0, to_h = 0;
        double t0 = -1;
        long key = -1;
    };
    Glide glide_menu_, glide_tab_, glide_row_;
    bool gliding_ = false;            // one of them is moving (this picture)
    void glide(Glide& g, long key, int y, int h, int& gy, int& gh);
    // A setting's list of values, over the description panel: Enter (A) or a click on
    // the row away from its arrows opens it. Each entry holds the settings as they
    // would be with that value, made by stepping the row with activate() from its
    // first value; picking one applies them. RESOLUTION: the monitor's modes, largest first
    struct DropEntry {
        std::wstring label;
        FrontendSettings s;   // the settings with this value
    };
    bool drop_open_ = false;
    Id drop_id_ = OPT_DISPLAY;            // the row the list belongs to
    std::vector<DropEntry> drop_;
    Action drop_action_ = Action::SettingsChanged;   // what picking one pushes (as activate does)
    int drop_sel_ = 0, drop_top_ = 0, drop_in_use_ = -1;   // the highlighted one, the first shown, the value now
    std::vector<MenuRect> drop_rects_;
    MenuRect panel_rect_{};               // the settings page's description panel (draw_options_page)
    // The entry of `resolutions` RESOLUTION stands on: the chosen mode (never
    // the window's measured inside), else the nearest to what is in use
    int resolution_index() const;
    // The row's setting at the first of its values (the list's order); false: a row
    // without a list (GAMEPAD, GUN TEST)
    bool first_value(Id id);
    bool open_drop(Id id);     // false: not a row with a list (fewer than two values)
    void drop_pick(int i);
    bool drop_key(MenuKey k);
    void draw_drop();

    Screen screen_ = Screen::None;
    bool options_from_pause_ = false;
    int selected_ = 0, hovered_ = -1;
    bool dirty_ = true;
    std::vector<Action> actions_;
    std::vector<MenuRect> hit_;   // item rectangles of the last draw
    // option rows: from `left` the left arrow, from `value` the value, from `right` the right arrow (left < 0: none)
    struct ValueArea { int left, value, right; };
    std::vector<ValueArea> values_;
    bool wrap_ = false;
    // Settings sections (OPTION_TABS in frontend.cpp says where each option
    // goes), shown as a column at the left of the settings page
    enum { EXPERIENCE_TAB, DISPLAY_TAB, GRAPHICS_TAB, AUDIO_TAB, CONTROLS_TAB, GUNS_TAB, GAME_TAB };
    static constexpr int TAB_COUNT = 7;
    static const wchar_t* const TAB_NAMES[TAB_COUNT];
    static int tab_of(Id id);
    struct OptionTab {
        Id id;
        int tab;
        const wchar_t* group = nullptr;   // the first of a group of rows: its heading
    };
    static const wchar_t* group_of(Id id);   // the heading the option starts, if any
    static const OptionTab OPTION_TABS[];
    void set_tab(int t);
    int tab_ = 0;              // open section of the settings, or of the records
    // RECORDS (as Sega Rally 2's): its sections, and the rows of the open one in the settings page's look
    static constexpr int RECORD_TAB_COUNT = 2;
    static const wchar_t* const RECORD_TAB_NAMES[RECORD_TAB_COUNT];
    int tab_count() const { return screen_ == Screen::Records ? RECORD_TAB_COUNT : TAB_COUNT; }
    struct RecordRow {
        std::wstring label, detail, value;
        bool lit = true;   // an achievement: unlocked
        int group = 0;     // RECORD_GROUPS
    };
    std::vector<RecordRow> record_rows() const;
    bool page() const { return screen_ == Screen::Options || screen_ == Screen::Records; }   // drawn by draw_options_page
    int scroll_ = 0;           // first option shown (the page scrolls only when its rows do not fit)
    bool options_scroll_ = false;   // the rows did not fit in the last draw
    // The settings page (Options, also from the pause menu): the sections in a
    // column at the left, the open one's options in groups in the middle, what
    // the chosen one does in a panel at the right, the key help at the bottom
    void draw_options_page(const std::vector<Item>& list, bool over_game);
    // GUN TEST: each device a row (its number, name, kind, buttons and player) and a mark where it points
    void draw_gun_test(bool over_game);
    std::vector<uint32_t> loading_base_;   // LOADING without its siren light (draw_loading)
    std::vector<uint32_t> side_base_;      // a side menu without its entries (draw)
    int side_base_w_ = 0, side_base_h_ = 0, side_base_kind_ = -1;   // its size; 1: Pause's, 2: Main's with PREVIEW's tape, 0: the others
    std::wstring loading_base_hint_;
    int gun_step_ = 0;   // 0 watching, 1 waiting for player 1's gun to fire, 2 for player 2's
    int gun_player(const GunView& g, bool& picked) const;   // whose gun it is, and whether GUN TEST picked it
    MenuRect back_rect_{};   // GUN TEST's BACK in the key help (the only thing a click does there)
    MenuRect more_up_{}, more_down_{};   // clickable "more" arrows of a scrolled section
    std::vector<MenuRect> tab_rects_;
    int mouse_x_ = -1, mouse_y_ = -1;

    std::unique_ptr<MenuFont> fonts_[FAMILY_COUNT];
    std::map<std::wstring, Mask> masks_;
    std::string res_dir_;

    int w_ = 0, h_ = 0;
    float u_ = 1;   // pixels per unit of a 1920x1080 layout
    uint32_t* px_ = nullptr;
};
