# Window, controls and menu

The playable program, its inputs, what the board keeps without power and the PC menu. Back to
[the architecture](ARCHITECTURE.md).

## Inputs (NicoEngine's `model2/board/model2_board`)

As in MAME's `vcop2` driver: the 315-5649 I/O chip gives coins, test, service and start on
port B (`in0`, active low) and the triggers on port C (`in1`); the gun board is read through the
serial port, four 10-bit values (P1 Y, P1 X, P2 Y, P2 X) plus the off-screen flags.
`Model2Board::aim(player, x, y)` takes a screen position from 0 to 1; outside means off screen,
which is how the game reloads.

`vcop2_headless --press FRAME COUNT NAME` and `--aim FRAME X Y` script the inputs for tests
without a window, and `tools/autoplay_args.sh STAGE` makes a whole automatic game (coins, stage
select, shots, continues) used to reach game code.

## Playable program (`src/runtime/sdl_front.h`, `tools/build.sh`)

`src/runtime/machine.*` is what both programs run: the recompiled program on the board, the
video and sound boards, the battery-backed memory and the scripted inputs of the tests, with the
options they share. `main_headless.cpp` makes it `vcop2_headless`, with files for output, which
the tests use; `main_game.cpp` makes it the game (`VirtuaCop2`), handing the machine a `Host`,
the window, that takes over at every vblank. Once per vblank the game reads keyboard and mouse,
composes the frame (3D picture and front planes on worker threads), shows it in an SDL3 window
and waits for the next frame.

`SdlFront` coordinates the window's parts, each in its own file: `GameWindow` (the window, the
Vulkan or CPU picture, ASPECT, MODE and RESOLUTION), `GunInputs` (mouse, gamepads, keys and a
second mouse into the board's guns), `PlayerSlots` (the credit and start PLAY asks for and whose
each gamepad is, without SDL), `FramePacer` (the frames at a steady clock) and `GpuCheck`
(`--gpu-check`). The menu, the sound's way out and MOTION SMOOTH's pictures stay in `SdlFront`.

`data/` is looked for in the current directory and next to the program. With sound, the wait at
the end of each frame keeps the audio queue about 60 ms ahead, so the game follows the sound
card's clock; `+`/`-` change the output gain (4 by default: the board's own level is low).

### Keys and mouse

The mouse is the gun of player 1 (left button: trigger, right or middle button: shot off screen to
reload); 5/6 coins, 1/2 start, F2 test, 9 service, Tab fast forward, F11 full screen, F9 a
snapshot to play back ([picture](video.md#f9-snapshots-srcvideosnapshot)), Esc the pause menu. Player 2 also has the keyboard (arrows, right Ctrl, right Shift); its sight is drawn
on the front planes. The mouse's pointer is the same sight as the drawn ones, at the picture's
scale and in its player's colour (`sight_cursor()`, `fit_cursor()`). A player out of the game while the
other plays shows no sight, drawn or pointer, until one of its devices moves or shoots, and again
three seconds after (`GunInputs::used_at`, `pointer_idle`): alone with a controller as player 1,
the mouse (player 2's then) shows nothing.

### DEBUG

The main menu's DEBUG (red, `Frontend::show_debug`; hidden by default, shown with `--debug` or
`debug_menu = 1` in `settings.ini`) picks a FILE, an AREA, a WAVE and INVINCIBLE
(kept in `settings.ini` as `debug = FILE,AREA,WAVE,INVINCIBLE`); START puts PLAY's credit in and
hands the game to `src/runtime/debug_jump.*`, which shoots the stage at the stage select, then
takes each wave's enemies away as the game does until the wave asked for comes out, and keeps the
lives (all the game long with INVINCIBLE). Meanwhile the window runs at full speed with LOADING
over the menu's background (`SdlFront::loading`, `getting_ready`). `vcop2_headless --debug-jump
FILE AREA WAVE [--invincible]` does the same without a window (coin and start included).

### Game controllers

Left stick or pad moves the sight, A or right trigger shoots, B or left trigger reloads, Back
pauses, Start pauses when its player is in the game (and resumes from the pause menu) and
otherwise puts a credit in and presses start, to join or continue (`PlayerSlots::pad_start`, as
Lost World's START); two can be open (`GunInputs::pads`). Who they
belong to goes with GAMEPAD PLAYER (`PlayerSlots`):

- AUTO, the default: a controller nobody has joined with shares player 1 with the mouse;
  whichever moved last aims and the pointer is moved to the sight (`SDL_WarpMouseInWindow`).
  Start on it while player 1 plays makes it player 2's (`pad_start`, `pad_owner`), unless it
  has been aiming or shooting for player 1 (`GunInputs::pad_played`): then it pauses. A controller
  that chose PLAY is player 1's and the mouse then player 2's (`mouse_player`, a click joins).
  A game over (the menu, or ten seconds with nobody playing) shares them again.
- PLAYER 1 / PLAYER 2: the first controller is that player's, a second one the other's.

`--test-pads FRAME:PAD:WHAT:FRAMES,...` presses two virtual controllers (tests).

### Second mouse and light guns

With SECOND MOUSE (on by default; `--one-mouse` turns it off), on Windows,
`src/runtime/raw_mice.h` reads raw input as Lost World does: player 1 plays with the system
pointer until a click from another mouse or light gun during a game (`vc2::playing` says who
plays) makes that device player 2's gun and joins player 2. From then on each sight follows its
own device, devices that report absolute positions (light guns) are placed where they point, and
the pointer is kept inside the window (ClipCursor). Only the trigger (left button) joins, not a
reload. Not yet tried with two real devices.

CONTROLS > GUN TEST (`Frontend::Screen::GunTest`, as Lost World's) lists every device Windows
sees as a mouse (`RawMice::devices`: its path, its USB product name, whether it reports absolute
positions) with a mark where it points and its buttons lit; ENTER, then a trigger from player 1's
gun and one from player 2's, keeps them in settings.ini (`gun_p1`, `gun_p2`: device paths). A
picked gun is its player's from the moment Windows lists it, also after it is plugged in again,
without a click to join (`RawMice::set_saved`, `find`). It needs SECOND MOUSE on.

A shot from a mouse or light gun outside the picture or on its very edge reloads, as a light gun
parks a shot that misses the screen there (Lost World's `shot_outside_reloads`). With the window
in front, player 1's pointer and buttons are read wherever they are (`SDL_GetGlobalMouseState`),
so a shot beside a window reloads too.

## Saved memory (NicoEngine's `model2/board/nvram.*` and `eeprom93c46.h`)

The board keeps two things without power. The 16 KB of battery RAM at 0x1d00000 is where Virtua
Cop 2 has everything: two copies of the settings with a checksum, the bookkeeping and the high
scores. It starts as all ones (MAME's default) and the game initialises it. The 93C46 EEPROM
hangs from the I/O chip (port A bits 5, 7 and 6 are DI, CLK and CS; DO comes back in bit 5 of
port B while port A bit 0 is set); it is modelled after MAME's `eepromser.cpp`, although this
game never clocks it, not even in the test menu.

`vcop2_headless --nvram FILE` loads both at the start and writes the file when they changed (at
the end, and every 300 frames in the window). The window uses `vcop2.nv` next to the program by
default; runs without `--nvram` start blank, so the comparisons stay deterministic. The test
menu (F2 to enter and to confirm, 9 to move) changes the settings; checked by switching
"advertise sound" off, leaving the menu and finding it off after a restart.

## PC menu (`src/ui/frontend.*`)

The main menu (PLAY, OPTIONS, QUIT), the settings page and the pause menu, brought from Sega
Rally 2's port (SegaRally2Native, `src/ui/frontend.*`) with the options this game has no use
for left out and its own look. `Frontend` knows nothing of the window: it takes keys, pointer
and gamepad already translated (`MenuKey`), keeps `FrontendSettings` (`settings.ini`), reports
what was chosen as `Action`s and draws each page on the CPU into a window-sized picture, BGRA
premultiplied by its alpha and clear where the game shows. Text is rasterized by stb_truetype
from the OFL fonts in `third_party/fonts`; the gamepad's buttons and the credit are PNGs in
`res/`. `tests/menu_shots.cpp` draws every page to PPM files without a window.

`sdl_front.h` owns the rest. The picture goes over the window as one more layer
(`VkRenderer::set_overlay` and `shaders/overlay.frag`, or a blended SDL texture on the CPU
path).

### From launch to a game (PC EDITION)

- The logo first (`src/ui/splash_video.*`: `res/menu/splash_snicolast.mp4` played by Windows'
  media engine, else the PNG faded in and out; not again after QUIT TO MAIN MENU).
- Then the main menu over its own background (`res/menu/background.jpg`, moved by
  `shaders/backdrop.frag`: a breathing zoom, blue haze, the siren stripes flashing, a radar ping
  from the sight, a glint sweeping across; blurred behind OPTIONS) in place of the attract loop.
- The cabinet's power-on checks (state 0 until frame 685 or so, `BOOT_FRAMES` = 1400 at most) run at
  full speed behind it, and so do the credit and start after PLAY until the game begins (the
  console prints both times); after them the attract waits unseen and unheard while the main
  menu is up, and the menu is drawn at the monitor's refresh rate meanwhile (`SdlFront::hold`).
- PC EDITION never shows the attract: the background also covers it while the game boots and
  after PLAY until the game has taken the credit. A game over brings the main menu back: the
  attract's states with nobody playing for a third of a second, since a game goes through them
  for a few frames on its way to a stage too (`SdlFront::watch_attract`, `vc2::in_attract`).
  The game then still shows GAME OVER (state 10) and a blank (state 0, some five seconds) where
  it ignores coins and start: behind the menu it runs on at full speed until its attract, and
  only then waits (`SdlFront::getting_ready`, `vc2::takes_credits`). Before, it was held on that
  blank, and PLAY's coin and start went in there and were lost: LOADING for ten seconds and the
  menu again.
- `src/ui/menu_music.*` plays `res/menu/music.mp3` (or `third_party/menu/music.mp3`/`.wav`) in a
  loop instead of the attract's sound, faded in over a second and out in half a second when the
  game starts, at VOLUME times MUSIC like the game's own music (`MENU_MUSIC_MATCH` brings the
  file down to the stage tunes' level).
- After PLAY, until the game shows its own screens, the main menu's look stays with LOADING
  where PLAY was and a siren light going to and fro under it (`Frontend::draw_loading`,
  `SdlFront::loading`). PLAY and the gamepad's Start hold the coin input for 6 frames and start
  45 frames later, once the game takes a credit (`PlayerSlots::credits`; at most `MAX_WAIT`
  frames of waiting). At full speed (the power-on checks behind the main menu, LOADING) a picture
  still goes out at the monitor's rate, with the game's frames in between: with VSYNC a picture
  waits for the monitor, so the next one is due `TURBO_SHARE` (0.8) of a refresh after the last
  was shown, or as long as that one took if more (a slow GPU), instead of one every frame (which
  held the game to the monitor's rate). LOADING's picture is drawn once
  (`Frontend::draw_loading`); each step of its siren light then only puts back and redraws the
  light's rows, and only those are copied for the GPU (`VkRenderer::set_overlay`'s rows): drawing all
  of it took some 4 ms at 512x384, far more at 4K, thirty times a second.
- The pause menu keeps the game inside `pause()`, showing its last picture. QUIT TO MAIN MENU
  resets the machine in the same window (`Machine::reset`: RAM, board (`Model2Board::power_on`,
  which keeps the host's `wiring`), video and sound boards from power on, battery RAM and EEPROM
  kept; then `SdlFront::restarted`).

### Options

SYNC TO MONITOR (off by default) is for a monitor set to about 57.5 Hz: one frame of the game for
each refresh. MOTION counts as ORIGINAL while it is on, so each game frame is one picture, and that
picture's wait for the monitor is the game's clock (`RefreshPace`, `src/runtime/refresh_pace.h`, with
NicoEngine's `frame/monitor_sync.h`); `FramePacer` then only plays the sound as much slower or faster
as the refreshes are from 57.52 a second, and keeps its queue. On a monitor at another rate, without
VSYNC, under the menu, or when the pictures turn out not to wait for the monitor, the game keeps its
own clock.

MODE and RESOLUTION go through SDL's full-screen modes, VSYNC picks the swapchain's present
mode, FILTER the sampler that stretches the picture. EXPERIENCE picks PC EDITION (the menu at
launch) or ARCADE ORIGINAL (straight to the cabinet's screens, its own pause menu); each keeps
its own picture settings (`FrontendSettings::Look`: PC EDITION's at the top of `settings.ini`,
ARCADE ORIGINAL's under `[arcade]`) and changing it resets the machine the same way. ASPECT's
choices, their keys and how wide each lets the picture go are `FrontendSettings::ASPECTS`.

The 3D is drawn by the graphics card from the game's models, with the wide screen's sides from
the world map (`SdlFront::SCENE_WORLD`, docs/video.md), in both editions, whenever there is
Vulkan (the new renderer, EXPERIENCE's EXPERIMENTAL row while it was on trial). `old_renderer = 1`
in `settings.ini` (no row; only written when on) goes back to the polygons placed one by one as
the board did (`SCENE_USUAL`); the trial's `new_renderer` key is no longer read.
`SdlFront::apply_settings` sets `scene_test` when that key changes; with DEBUG shown F7 still
goes round the four ways until then, and the tests' `VC2_SCENE` wins over both (test runs read
no `settings.ini`: `VC2_SCENE=usual` for the old one).

The page also lists what the enhanced picture is to have, as in Sega Rally 2: `Frontend::has`
says what the renderer does today (wide screen, MSAA, FXAA, saturation, gamma and sharpening),
and the rest (DLAA/DLSS, shadows, HDR, ambient occlusion, bloom, ray tracing and its
reflections) is shown greyed as COMING SOON until it exists. HD HUD shows NO PACK until a HUD
pack is in `textures/hud` ([the picture](video.md#hd-hud-srcvideohud_packh)). ALPHA
BLENDING (ON or OFF, [the picture](video.md#3d-on-the-gpu-srcvideovk_rendererh-srcvideoshaders))
needs the GPU. ANTI-ALIASING cycles OFF,
FXAA, MSAA (then DLAA and DLSS when they exist); FXAA is the first start's, a saved `aa` keeps its own. MSAA SAMPLES (`Look::msaa`, key `msaa`, as Lost
World's) picks 2X, 4X or 8X among the counts the card allows (lavapipe has only 4X); how they
are drawn is in [the picture](video.md#3d-on-the-gpu-srcvideovk_rendererh-srcvideoshaders).

`--aa off|msaa|fxaa` and `--msaa N` set them for test runs. Runs that measure or compare
(`--steps`, `--unthrottled`, `--gpu-check`) and `--no-menu` go without the menu and without
`settings.ini`.

GAME > LANGUAGE (key `language`, `english` by default, or `japanese`; issue #46): the ROM's
default settings set the cabinet's COUNTRY (test menu GAME ASSIGNMENTS) to JPN, and every text
the game has in two languages (stage names, the reload hint, how to play, the ranks) reads the
copy of it the power-on makes at 0x502100. `vc2::apply_language` (`src/runtime/game_state.h`)
writes that copy every frame once the power-on is over: EXP for English on a Japanese cabinet,
JPN for Japanese. The battery RAM (the test menu, `vcop2.nv`) and the power-on screens keep the
cabinet's own. `--language english|japanese` sets it for test runs, the window's too (it wins over
`settings.ini`; headless runs without it keep the cabinet's setting).
