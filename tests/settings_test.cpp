/* settings.ini (FrontendSettings in src/ui/frontend.h): what is written reads back the same,
 * PC EDITION's look and ARCADE ORIGINAL's ([arcade]) stay apart, values out of range are
 * brought into it, and the keys of older versions still load. */
#include <cstdio>
#include <string>
#include "frontend.h"

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

static const char *const FILE_NAME = "settings_test.ini";

/* `text` as the file, read into default settings */
static FrontendSettings read(const std::string &text)
{
  if (FILE *f = fopen(FILE_NAME, "w")) { fputs(text.c_str(), f); fclose(f); }
  FrontendSettings s;
  s.load(FILE_NAME);
  return s;
}

int main()
{
  {  /* no file: the defaults, ARCADE ORIGINAL with its own look */
    remove(FILE_NAME);
    FrontendSettings s;
    s.load(FILE_NAME);
    FrontendSettings d;
    d.look[1] = FrontendSettings::Look::arcade();
    check(s.text() == d.text(), "without a file the settings are the defaults");
  }
  {  /* EDGE RELOAD: on by default, off reads back (issue #34) */
    FrontendSettings a;
    check(a.edge_reload, "EDGE RELOAD is on by default");
    a.edge_reload = false;
    check(!read(a.text()).edge_reload, "EDGE RELOAD off reads back");
    check(read("crosshairs = 1\n").edge_reload, "an older file without the key: EDGE RELOAD on");
    check(!a.gun_outputs, "GUN OUTPUTS is off by default");
    a.gun_outputs = true;
    check(read(a.text()).gun_outputs, "GUN OUTPUTS on reads back");
    check(!read("crosshairs = 1\n").gun_outputs, "an older file without the key: GUN OUTPUTS off");
  }
  {  /* OLD RENDERER (no row): off by default and not written, on reads back; the trial's key is not read */
    FrontendSettings a;
    check(!a.old_renderer && a.text().find("renderer") == std::string::npos, "the new renderer by default, no key written");
    a.old_renderer = true;
    check(read(a.text()).old_renderer, "OLD RENDERER on reads back");
    check(!read("new_renderer = 0\n").old_renderer, "a file from the trial, new renderer off: the new renderer all the same");
    check(!read("new_renderer = 1\n").old_renderer, "a file from the trial, new renderer on: the new renderer");
  }
  {  /* LANGUAGE: English by default, Japanese reads back (issue #46) */
    FrontendSettings a;
    check(a.language == 0, "LANGUAGE is English by default");
    a.language = 1;
    check(read(a.text()).language == 1, "LANGUAGE JAPANESE reads back");
    check(read("crosshairs = 1\n").language == 0, "an older file without the key: LANGUAGE English");
  }
  {  /* the defaults, written and read back */
    FrontendSettings a;
    a.look[1] = FrontendSettings::Look::arcade();
    check(read(a.text()).text() == a.text(), "the defaults read back the same");
    check(!a.debug_menu && a.text().find("debug") == std::string::npos, "DEBUG hidden for players, and no debug key written");
  }
  {  /* every value away from its default, written and read back */
    FrontendSettings a;
    a.experience = 1, a.display_mode = FrontendSettings::Mode::BORDERLESS, a.res_w = 2560, a.res_h = 1440;
    a.vsync = true, a.sync_monitor = true, a.volume = 7, a.music = 3, a.effects = 8, a.mice = false, a.crosshair = false;
    a.pad_speed = 9, a.pad_player = 2, a.crosshair_style = 0, a.old_renderer = true;
    a.debug_menu = true, a.debug_stage = 2, a.debug_area = 1, a.debug_wave = 7, a.debug_invincible = true;
    a.gun_p1 = "\\\\?\\HID#VID_16C0&PID_0F38#7&1", a.gun_p2 = "\\\\?\\HID#VID_16C0&PID_0F39#7&2";
    FrontendSettings::Look &l = a.look[0];
    l.aspect = FrontendSettings::AspectId::R21_9, l.scale_3d = 3, l.smooth = false, l.aa = FrontendSettings::Aa::FXAA;
    l.msaa = 8, l.saturation = 120, l.gamma = 130, l.sharpen = false, l.shadows = false, l.hdr = false, l.ao = false;
    l.bloom = 3, l.ray_tracing = 1, l.reflections = false, l.hd_hud = false, l.shot_flash = true, l.motion = false;
    l.alpha_blending = false, l.cutouts = false;
    a.look[1] = FrontendSettings::Look::arcade();
    a.look[1].aspect = FrontendSettings::AspectId::R16_9, a.look[1].bloom = 1;
    const FrontendSettings b = read(a.text());
    check(b.text() == a.text(), "every setting reads back the same");
    check(b.gun_p1 == a.gun_p1 && b.gun_p2 == a.gun_p2, "GUN TEST's device paths read back whole");
    check(b.look[0].aspect == FrontendSettings::AspectId::R21_9 && b.look[1].aspect == FrontendSettings::AspectId::R16_9,
          "PC EDITION's look and [arcade]'s are kept apart");
    check(b.res_w == 2560 && b.res_h == 1440 && b.pad_player == 2 && !b.mice, "plain values read back");
    check(b.crosshair_style == 0 && FrontendSettings().crosshair_style == 1, "CROSSHAIR STYLE reads back (CUSTOM by default)");
    check(b.sync_monitor && !FrontendSettings().sync_monitor, "SYNC TO MONITOR reads back (off by default)");
    FrontendSettings m;
    m.sync_monitor = true;
    check(m.cur().motion && !m.smooth_motion(), "SYNC TO MONITOR: nothing between the game's frames, and MOTION stays as it was chosen");
    check(b.debug_menu && b.debug_stage == 2 && b.debug_area == 1 && b.debug_wave == 7 && b.debug_invincible,
          "DEBUG's menu switch and last choice read back");
  }
  {  /* values out of range, and words it does not know */
    const FrontendSettings s = read(
        "volume = 99\nmusic = -3\neffects = 11\ngamepad_speed = 0\nmsaa = 3\nsaturation = 999\ngamma = 9\n"
        "3d_resolution = 20\naspect = 5:4\naa = nonsense\ndisplay_mode = huge\nresolution = big\nnot_a_key = 1\n");
    check(s.volume == 10 && s.music == 0 && s.effects == 10, "volumes stay in 0..10");
    check(s.pad_speed == 1, "gamepad speed stays in 1..10");
    check(s.look[0].msaa == 2, "MSAA samples are 2, 4 or 8");
    check(s.look[0].saturation == 200 && s.look[0].gamma == 150 && s.look[0].scale_3d == 8, "the look's numbers are clamped");
    const FrontendSettings d;
    check(s.look[0].aspect == d.look[0].aspect && s.look[0].aa == d.look[0].aa, "an unknown aspect or AA keeps the default");
    check(s.display_mode == FrontendSettings::Mode::WINDOW && s.res_w == 0 && s.res_h == 0, "an unknown mode or resolution is the default");
  }
  {  /* older keys and words */
    check(read("gamepad_player = 2\n").pad_player == 2, "gamepad_player 2 (before AUTO) is GAMEPAD PLAYER 2");
    check(read("gamepad_player = 1\n").pad_player == 0, "gamepad_player 1 (before AUTO, the default) is AUTO now");
    check(read("aa = off\n").look[0].aa == FrontendSettings::Aa::OFF, "aa off");
    check(read("bloom = 1\n").look[0].bloom == 2 && read("bloom = 0\n").look[0].bloom == 0, "bloom as on/off");
    check(read("ray_tracing = 0\n").look[0].ray_tracing == 0, "ray_tracing 0 is off");
    check(!read("alpha_blending = off\n").look[0].alpha_blending && read("").look[0].alpha_blending, "ALPHA BLENDING: off, on by default");
    check(!FrontendSettings::Look::arcade().alpha_blending, "ARCADE ORIGINAL keeps the dots");
    check(!read("cutout_edges = sharp\n").look[0].cutouts && read("").look[0].cutouts, "CUTOUT EDGES: sharp, smooth by default");
    check(!FrontendSettings::Look::arcade().cutouts, "ARCADE ORIGINAL keeps the board's cutouts");
    check(!read("").look[0].shot_flash && read("shot_flash = 1\n").look[0].shot_flash, "SHOT FLASH: off on a first start, a saved one kept");
    check(FrontendSettings::Look::arcade().shot_flash, "ARCADE ORIGINAL keeps the cabinet's shot flash");
    check(!FrontendSettings::Look::arcade().sky && FrontendSettings().look[0].sky, "the smooth sky: PC EDITION's, not ARCADE ORIGINAL's");
    check(read("[arcade]\nvolume = 2\n").volume == FrontendSettings().volume, "[arcade] holds only the look");
  }
  remove(FILE_NAME);
  if (failures) return 1;
  printf("settings: all checks passed\n");
  return 0;
}
