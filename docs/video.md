# Picture

The 3D comes from MAME's geometrizer and is drawn by the GPU; the 2D planes are drawn by the CPU
and joined with it. Back to [the architecture](ARCHITECTURE.md).

## 3D video (`src/video/model2_video`)

Model 2A keeps its geometrizer program in a ROM inside the DSP that was never dumped, so the
display list in buffer RAM is interpreted directly, as MAME does: this is MAME's high-level
geometry engine, Z-sort and textured rasterizer (`model2_v.cpp`, `model2rd.ipp`, BSD-3) with its
own polygon scan converter in place of MAME's poly manager. The geometrizer runs at every vblank
because it keeps state between frames (matrices, polygon RAM, texture and log RAM).

The 2D planes (sky, text, HUD) come from the System 24 tilemap chip, which NicoEngine's Model 2
kit draws (`model2/scene/tile_planes.*` there, after MAME's `segaic24.cpp`); `src/video/video_host.*` composes a frame as MAME's `screen_update`
does: palette through the colour translation table, back planes, polygons, front planes.

STEADY LIGHT (PC EDITION, `Model2Video::m_steady_light`): every object is lit by one light, the
world's (0.5774, -0.5774, 0.5774), until something blows up; then the game gives the objects
around a light towards the blast, up to 15 times as strong, and snaps back to the world's when
it is over. The faces turned away from the blast lost the world's light meanwhile, and the road
and the scenery behind went dark for the length of the blast. Now such an object is lit as by the
world's light (and the sun's, with SUN), and its luminance in the blast's light is taken where it
is brighter: the blast only adds. ARCADE ORIGINAL and the tests keep the game's light.

`build/cmake/vcop2_headless --steps N --shots DIR FIRST EVERY` writes PPM frames (496x384). The
attract mode draws complete: warning screen, demo stages, ranking, how-to-play screens (up to
about 2,500 polygons a frame).

## 3D on the GPU (`src/video/vk_renderer.*`, `src/video/shaders/`)

In the window the 3D picture is drawn with Vulkan 1.3. SDL makes the window and its surface,
volk loads the functions, and glslang (built with the project) compiles the shaders to SPIR-V
arrays during the build, so no Vulkan SDK is needed.

`Model2Video::export_polygons()` gives the parsed list as triangles in the rasterizer's order,
already projected, with 1/z, u/z and v/z per vertex and the polygon's texture header, luma,
palette colour and viewport. The renderer draws them in that order with the depth buffer set
from the order, so the first polygon on a pixel keeps it, exactly what the rasterizer's fill
buffer does. The fragment shader is `draw_scanline_tex`/`draw_scanline_solid` with the same
integer arithmetic (texel fetch from the 4-bit sheets, bilinear filter, mipmaps, microtexture,
translucent texels, luma RAM, colour tables and gamma); texture RAM, luma RAM and the colour
table are uploaded as integer textures every frame.

The 3D picture is a multiple of the board's 496x384 (by default the one that covers the
window; F3 or `--3d-scale N` fix it). The board's per-pixel tests, viewport and checkerboard
transparency, stay on the board's pixel grid. The 2D planes are still drawn by the CPU at the
board's resolution and joined by a second shader: back planes, 3D, front planes.

The sky (`Look::sky`: on in PC EDITION, off in ARCADE ORIGINAL, not a menu row; `--sky
smooth|original` for comparisons) is the back planes while a game is in play: a photograph of
clouds cut in tiles of 16 colours each, 3 or 4 window pixels to a board pixel, and in a wide
picture also stretched sideways by repeating every third or so column. Smoothed,
`VideoHost::compose` draws them at the board's size alone (`back_smooth`; `back_squeeze` is the
board's width over the picture's) and `join.frag` (`sky()`) stretches them over the whole picture
itself with a cubic B-spline (the 4 x 4 board pixels around each window pixel, weighted), so the
square steps and the flat colour bands go and the clouds keep their shapes. The menus' back
planes, and ARCADE ORIGINAL's, are drawn as before.

TEXTURE FILTERING (`Look::textures`: on in PC EDITION, off in ARCADE ORIGINAL, not a menu row;
`--textures filtered|original` for comparisons; `VkRenderer::texture_filter`, off with
`--gpu-check`). The board takes one texture level per polygon, from its distance and its
texlod, for its own 496x384 pixels: a pavement or a wall seen at a slant gets the same level at
its near and far ends, too fine far away, where a pixel spans several texels and the one it lands
on changes as the camera moves (the shimmer of railings, window frames, kerbs and pavements).
`poly.frag` (`filtered`) takes each pixel's own level instead, from how many texels it spans at
the picture's size (blended between two levels as the board does), and where it spans many more
texels one way than the other, up to 4 lookups along the longer way at the shorter's level
(anisotropic). The board's texel lookups and their arithmetic are kept. Measured on snap_1650's
street (pixels going one way and back over three frames, `osc`): 0.57 % of them with the board's
levels, 0.34 % filtered. What still moves is the geometry thinner than a pixel (fire escapes,
cables), which MSAA smooths.

ALPHA BLENDING (`Look::alpha_blending`, key `alpha_blending`; on in PC EDITION, off in ARCADE
ORIGINAL) replaces the checkerboard: the board draws a polygon with `texheader[0]` bit 15 on every
other pixel and leaves the others to what is behind, which a CRT blurred into half and half but
shows as dots at a higher 3D resolution. The game uses it for the cars' and people's shadows,
glass, shop windows, car windows and the red flash of a hit. On (`VkRenderer::smooth_checker`),
`draw_3d` puts those polygons at the end of the list and `record_3d` draws them after the rest in
two more draws: their depth alone (the nearest of them in front of the rest keeps a pixel, as on
the board, where one behind another never shows), then with the depth equal their colour, half
over half of what is behind (constant blend 0.5; over nothing of the 3D, half the colour with half
the alpha, which the join takes as premultiplied). The CPU's picture and `--gpu-check` keep the
dots.

CUTOUT EDGES (`Look::cutouts`, key `cutout_edges = smooth|sharp`, row CUTOUT EDGES in GRAPHICS >
ARCADE ART; SMOOTH in PC EDITION, SHARP in ARCADE ORIGINAL; `--cutouts smooth|sharp`;
`VkRenderer::soft_edges`, off with `--gpu-check`) smooths the outline of the see-through textures
(`texheader[0]` bit 13: trees, palms, fences, fire escapes, signs, the jewellery shop's frame,
fire). The board blends their alpha between 4 texels and draws a pixel where it is half or more,
so the outline steps from pixel to pixel at any 3D resolution, and MSAA does not help (one alpha
per pixel). `poly.frag` (`soft_alpha`) makes that alpha as steep as the outline is wide
(`edge_width`, 1 pixel; `VC2_EDGE_WIDTH` for tests) around the same half, from how many pixels a
texel of the level used spans, so the outline stays where the board has it and only its pixel
steps go. The picture takes only what is wholly drawn of them (`rd.z` 1, with its depth as any
polygon); `draw_3d` then copies the scene's ones (not the HUD's, not the checkered ones) once more,
farthest first, and `record_3d` draws their edges (`rd.z` 2) after the rest but before ALPHA BLENDING's
checkered polygons, blended by their alpha over what is behind (premultiplied for the join), with
their depth (farthest first, so the next edge is always nearer): whatever is in front still hides
them, and glass in front of a tree (a car window) goes over its edges, not through them; their glow (BLOOM) is added in proportion. The nearest depth of REAL
DEPTH keeps the board's half. Works the same with MSAA off.

REAL DEPTH (`VkRenderer::real_depth`; in both experiences, not a menu row, off only for
`--gpu-check`) fixes what the board's sort gets wrong. The board sorts each polygon by one depth
(`attr` bits 10-11: the previous polygon's, its nearest or its farthest corner) and the first drawn
on a pixel keeps it, so something behind a large face can show over it in one frame and not in the
next: the helicopter of stage 2 that flies behind a building is drawn over the building's front,
goes, and comes back as it comes out. Before the picture, `record_3d` draws the scene's polygons
(`GpuVertex::REAL`, set by `export_polygons`) with their own depth on each pixel into `near_depth`
(one sample a pixel; 1/z, nearest kept), pushed back by a depth bias (`REAL_SLOPE` board pixels of
the polygon's slope and `REAL_CONSTANT` steps). The picture is then drawn in the board's order as
before, but `poly.frag` leaves out a REAL polygon where it is behind the nearest depth of the pixel
and its four neighbours. Left out of REAL, and so kept in the board's order alone: the sprites
(textured, see-through texels, every corner at one depth: fire, smoke, sparks, which the game puts
in front of or behind what they are on by the order alone), the checkered polygons (the dotted
shadows under cars and people) and what lies flat, within 25 degrees of the world's up as the
camera's pitch in the RAM gives it (the ground: where one street meets the next the game lays two
pieces of road over each other, a pavement over the other's asphalt, and only its order keeps the
right one on top; in BEGINNER's intro the asphalt behind the car went and came back). The bias keeps what the game lays on a face (the letters on a car,
the lines on the road) on it. Compared with the order alone over 21 snapshots, the explosions are
the same; what changes is the helicopter (now behind the building until it comes out), a sign
behind a pillar in the mission's intro and railings behind a bridge.

SEEN INSIDE (PC EDITION, SCENE DRAWN; `Model2Video::m_seen_inside`, off for `--gpu-check`). Five
of the game's car models are a shell of one-sided faces with holes for windows and nothing
modelled inside (`hollow_car`, by their addresses). The board leaves out a face seen from behind,
so through a window the street showed and not the far doors and pillars, as if half of the car
were missing. Their faces are now drawn from behind too (`GpuInstance::insides`, in `scene.vert`),
behind all of the car's outside in the order (its farthest corner, `scene::insides_depth`) and
with their own depth on each pixel (REAL DEPTH); the light on them is the board's, which lights a
face from the side it is seen from. Not with the camera in the car's box or against it, as when a
ride passes through one: the backs of the nearest faces would cover the picture. The game's other
cars have dark glass or an inside of their own, and stay as they are.

HELICOPTER IN FRONT (`Model2Video::m_heli_front`; with REAL DEPTH, in both experiences, off for
`--gpu-check`). With each pixel's own depth the helicopter of FILE 1's car chase is seen flying
through the white office block at the bend (the camera's ride, 0x5060c8, from about 8000 to 8055):
the game flies it about 106 units from the camera and the building's corner comes up to 13 units
nearer. Over that stretch (`helicopter_pull`: stage 0, area 2 from 0, route 0) its objects are
drawn at 0.85 of their distance and as much smaller, the whole matrix scaled, easing in and out
over 20 of the ride: each corner stays where it was on the screen, the normals keep their length
and the texture's level its distance, so it looks and moves as the game has it, now in front of
the building (and its SUN shadow falls on the building's front). Over the rest of the chase it
goes behind lamp posts, the overpass's railing and the truck's door, which are really in front
of it, and is left alone there.

HDR LIGHTING and BLOOM (GRAPHICS > LIGHTING; `Look::hdr`, key `hdr`, and `Look::bloom`, key
`bloom` = off|low|medium|high; on and MEDIUM in PC EDITION, off in ARCADE ORIGINAL; `--hdr on|off`,
`--bloom off|low|medium|high`) act only while a stage is played (`VkRenderer::fx_scene`, state
4..8: not on the title, the menus or the attract's screens) and only on the scene: the window with
most polygons, less what rides with the camera nearer than `Model2Video::COCKPIT` (the dashboard of
the players' car, with the HUD's panels on it). The lock-on sights and the revolvers have windows
of their own. `GpuVertex::sun` carries `SCENE`, `UNLIT` and the polygon's light past 255 (<< 12).

- HDR LIGHTING. The geometry's light (diffuse, ambient, specular, an explosion's flash) is clamped
  to 255 before it reaches the board, and the colour tables stop at luma 63: specular highlights
  and flashes go up to about 1.8 times that and were cut flat. `polygon::light` keeps the light
  before the clamp; `poly.frag` carries the colour on past luma 63 in proportion, multiplies it by
  the exposure and rolls everything above 0.9 off towards white (`tone()`), so below the knee the
  picture is the board's. The exposure is measured from each new list's 3D picture
  (`measure.frag`: the log mean brightness of 48 x 36 points, the exposure it was drawn with taken
  out) into one of two 1x1 images while the other is read, aiming at a mean of 0.30 with a
  third of the correction (`pow(0.30 / mean, 0.35)`), within 0.9..1.15, about 4% of the way each
  game frame; outside a stage it goes back to 1. The sky gets the same exposure and tone in the
  join. `VC2_EXPOSURE=key,least,most,rate` to try others.
- BLOOM. The polygons write a second, float colour (`o_glow`): what is drawn unlit (diffuse 0:
  fire, explosions, lamps, muzzle flashes) from a little below white, anything else only for its
  light past white, and less; its alpha marks the HUD's polygons. `record_bloom` reduces it to half
  the board's size (box mean over the 3D picture's pixels, so the glow's size does not change with
  the 3D resolution) and blurs it with a 17-texel Gaussian across and down twice: tight (the halo)
  and three times as wide. The join adds both over the 3D picture and the sky, before the front
  planes, less where what it falls on is already bright and not on the HUD's polygons (LOW 0.5,
  MEDIUM 1, HIGH 1.6). MOTION SMOOTH's pictures between lists get their own bloom; the exposure
  is measured on the lists alone.

With both off the 3D target and the picture are exactly as before (checked byte for byte), and
`--gpu-check` turns both off.

One frame is one command buffer (texture uploads, 3D picture, join onto the swapchain image);
the game waits for the GPU to finish the previous one before it writes the next frame's data.
Frames are shown without waiting for the monitor (immediate or mailbox when the driver has
them), because the sound card paces the game.

Anti-aliasing: MSAA draws the 3D target with 2, 4 or 8 samples among the counts the card's colour
and depth attachments both allow (`VkRenderer::sample_counts`; a count the card lacks falls to
the nearest, `msaa_samples` in `src/common/msaa.h`, which the menu uses too); the target is made
again with the new count at the next frame. FXAA is done in `join.frag` on the finished 3D
picture (`fxaa()`: edges found from the four diagonal neighbours' brightness, the empty texels
counting too, and the picture blended along the edge), with its own bilinear taps so FILTER
SHARP does not weaken it; SHARPEN comes after.

Checks:

- `--gpu-check [DIR]` draws at scale 1 and compares every 3D picture with the CPU rasterizer:
  in 3,221 pictures of a game, 64 of 190,464 pixels differ on average by more than 8 levels
  (mipmap level rounding), 2 of them at polygon edges. The worst one is saved as `DIR/worst.ppm`.
- `--window-shot FILE FRAME` saves the window, `--window-shots PATTERN FIRST EVERY` many.
- `--cpu-3d` keeps the CPU rasterizer, which is also the fallback when Vulkan 1.3 is missing and
  what `--shots` uses.
- Tests without a display run on Mesa's software Vulkan (lavapipe) under Xvfb, and under Wine
  on top of it.

## MOTION SMOOTH

A picture setting, on by default in both experiences (the attract is always shown as the game
draws it), after Sega Rally 2 and Lost World: the 3D is drawn again between the game's 57.5
frames, at the monitor's refresh rate, one game frame behind.

- It lives in `src/video/frame_motion.*` (FrameMotion), apart from MAME's code: Model2Video
  only calls it at a few points of the parse and of `export_polygons`. What it knows of the
  objects alone (their keys and copies, the camera's turn, the car's steady place, each object's
  motion as a matrix) is `ObjectMotion`, of NicoEngine's Model 2 kit
  (`model2/motion/object_motion.*` there), with nothing of the game or of its polygons in it;
  FrameMotion adds the polygons followed one by one.
- Each polygon gets a key while the list is parsed (the object's addresses, which copy of it in
  this list, the polygon's place in it: `FrameMotion::begin_object`) and keeps its corners
  before the clipping and the clip planes it was clipped with (`keep`). `keep_previous` keeps
  the last list's corners by key, and `export_polygons(out, t)` asks `place` for every polygon:
  found in both lists, it goes `t` of the way between them (view space, before the perspective
  divide) and is clipped again.
- A polygon not drawn in the previous list (turned away, or outside the window) whose object
  was there is carried back with its object: its corners now in the object's own space, put
  where the object's axes and origin of then would put them (`FrameMotion::carry_back`). Drawn
  where it is now, a door frame's side coming into sight split from the rest of the frame.
- A polygon outside the window (clipped away whole) is kept too, with its corners
  (`FrameMotion::keep_outside`): one drawn in the previous list and leaving the window is still
  drawn part of the way out between the two, among the others by its depth. Left out, the car's
  roof went out at the top at once as the camera dipped, and the windscreen's pillar stood
  alone; one coming into the window has its real corners of the previous list.
- Objects that moved too far (a camera cut, a reused object) are drawn where they are, decided
  once for the whole object (`Turns::near`): by most of its corners seen near the window (80
  pixels, depth by half); when none is, by all of its corners in the camera's space, as a part
  of their distance. A road piece under the car goes from far to the left of the window to far
  to the right and has no corner near it, and a corner just in front of the camera lands far
  off: left where it was, it opened a seam against the next piece. Decided polygon by
  polygon, a fast turn left the cockpit's pillar partly blended, partly where it is now.
- Copies of one object (the same wheel four times on a van, a row of trees, a building's
  shutters) are paired with the previous list's copies once the list is complete
  (`FrameMotion::finish`), nearest pairs first, by direction from the camera and by depth as a
  part of it: a row of trees going away is one point on the screen, and nearest on the screen
  alone blended the front tree with one behind it (it shrank between frames, then popped). A
  copy with none left to follow (a shutter coming in at the edge) is new and drawn where it is,
  rather than taking the place of another.
- Each object's turn since the previous list is taken in the camera's space; the camera's own
  turn is the one most of the polygons share (the scenery). Only objects whose axes are square
  to each other count: a squashed one (two axes at cos 0.9) reads as turning with everything,
  was taken for the camera, and the truck's wheels turned back by it came out stretched. An object that turned on its own by
  more than 10 degrees (a wheel, the lock-on sight's spikes) is not blended corner by corner,
  which shrinks it and at 30 degrees or more folds it in two half way (a tyre seen double at
  its edge); it keeps this list's shape, turned back by the camera's turn only, and travels as
  far as its origin went (`ObjectPlace`, as Sega Rally 2's spinning models).

`SdlFront::frame` draws these pictures while it waits for the next game frame, `t` from the time
the newest list came; VSYNC on waits for the monitor in each present, off they go out at its
refresh rate. The game's frames keep a steady clock: with sound, it runs up to half a percent
slower or faster to keep QUEUE_MS queued (waiting for the queue itself made the frames come in
bursts of the sound card's blocks, and the pictures between them in jerks). The 2D planes and
the HUD stay the game's own.

Tests: `VC2_SHOT_T=0.5` with `--window-shots` takes every shot half way from the previous list;
`VC2_REFRESH=HZ` stands for another monitor.

## F9 snapshots (`src/video/snapshot.*`)

As in Sega Rally 2 and Lost World, F9 in the window saves what is on the screen, here as a short
film: the 30 frames up to the key and the 30 after it, in `out/snap/snap_FRAME.vc2s`, with the
window's picture of that frame in `snap_FRAME.ppm` (the title says when it is being taken and
when it is saved). Each frame holds what the video needs to draw it again: the board's video
registers, the geometrizer's own state (`Model2Video::save_state`: matrices, polygon RAM,
texture parameters, windows; not the list it makes) and the RAMs (buffer, texture, luma, tile,
character, palette, colour translation, and work RAM for the game's state), taken in
`VideoHost::vblank` just before the geometrizer runs. They are cut in 4 KB chunks and a chunk
that did not change since the frame before is the same one, so the ring of the last 30 frames
is always kept for about half a millisecond a frame, and a film is 9 MB or so.

`--replay FILE` plays it back in place of the program:

- `VirtuaCop2 --replay FILE` in the window, in a loop at the game's speed, with the settings of
  `settings.ini` and without the menu. Space pauses, Left and Right go a frame back or on,
  Up and Down (paused) show MOTION SMOOTH's picture a quarter of the way more or less from the
  frame before. `--aspect`, `--window-shots` and `VC2_SHOT_T` work as in a game.
- `vcop2_headless --replay FILE --shots DIR 0 1` writes the CPU's picture of every frame;
  `--poly-dump DIR` writes each frame's list as text (`Model2Video::dump_polygons`: the objects,
  then every polygon with its object, key, window, z, texture header, luma and corners on the
  screen).

The replayed pictures are the ones the game drew: the CPU pictures of a run and of its film are
the same bytes. Tests: `VC2_SNAP_AT=FRAME` presses F9 at that frame by itself, also without a
window, and `VC2_SNAP_FRAMES=N` films N frames before the key and N after it instead of 30;
`tests/snapshot_test.cpp` checks the chunks, the ring and the file.

## Wide screen

ASPECT adds scene at both sides of the cabinet's 4:3 picture; nothing is stretched. The
geometrizer (`Model2Video`) projects and clips, so the width is asked of it: `m_wide` is the
number of board pixels added at each side (`GameWindow::wide()`, from ASPECT and the window's
shape, at most `screen::WIDE_MARGIN`), and a viewport command that covers the whole screen is
widened by it, which moves the clipping planes out. `export_polygons` gives the wider picture,
`VkRenderer::resize(scale, sides)` makes the 3D target as wide, and `join.frag` keeps the 2D
planes at their size in the middle. Flat polygons that go exactly from one side of the 4:3
screen to the other (the bars of the demonstration, the shade behind its messages) are taken to
the picture's edges.

The back planes (the sky is one: a tile map scrolled as the camera turns) are drawn out into the
sides too (`TilePlanes::side` and `stretch_all` of the kit, `VideoHost::back`, as wide as the front
planes). The game streams the sky's map, writing new columns just outside the 4:3 screen, so the
map holds nothing more of it: while a stage plays (`vc2::in_stage()`) or when a layer scrolls
across, the back planes are stretched over the whole wider picture; otherwise (stage select,
title screens) they keep their size and the sides stay the backdrop colour.

The HUD follows the picture's sides, up to a 16:9 picture's (`GameWindow::hud_shift()`; wider,
it stays there). In the front planes `wide_hud::spread` moves what sits on either side of the
middle in two bands (scores on top; lives, credits and START below) towards its side, leaving
alone what reaches out of a band (whole-screen pictures) and the bottom band's middle (CREDIT);
the front planes are shown with sides of their own (`wide_hud::WIDTH`). The revolvers and
RELOAD are polygons in a window of their own: `export_polygons` finds it by the revolver's
texture (`m_hud_texture`) and moves its polygons the same way (`m_hud_shift`). The shot flash
is a frame whose front planes are one opaque colour (`VideoHost::flash`): it covers the whole
picture, and SHOT FLASH off (`VideoHost::no_flash`) shows the last front planes without it.
The game also flashes at every stage's start, where the FILE screen ends (the gun loaded), and
then shows a frame or two of one colour or of the sky alone before the scene's first list; with
SHOT FLASH off `SdlFront::holds_start` keeps the FILE screen on until the scene comes
(`vc2::stage_begins()`, states 5 and 6, until a second list with polygons, 8 frames at most).

The guns reach the sides too. `Model2Board::aim()` takes x from -`aim_side` to 1 + `aim_side`
(the gun board's 10 bits go on beyond the 4:3 screen's values). The off-screen flag is the
gun's own in 4:3 too, not MAME's 5 % border: a mouse aims where it points, and with the border a
shot near the top or near the HUD at the bottom reloaded (issue #34). EDGE RELOAD (CONTROLS, key
`edge_reload`, on by default) makes a shot at the picture's very edge or beside the window a
reload, as a light gun pointed off the screen (`GunInputs::edge_reload`); off, such a shot is a
shot at the edge and only the reload buttons reload. The game clamps a gun's x to its calibrated range before it
turns it into a screen x (0x19354: the sight at 0x1939c and 0x19458, a shot at 0x19590 and
0x19680); `tools/model2_game.py` puts `rt_gun_x` / `rt_gun_shot_x` (`game_hooks.h`) there, which
with `rt_gun_wide` let the raw x through (`vc2::GUN_X`), so the screen x goes beyond 0..496, the
impact lands in the side and the shot hits what is drawn there. The CPU rasterizer and
`--gpu-check` stay at 4:3.

The scenery the game sends is chosen for the 4:3 screen, by the stage data rather than by what
the camera sees (`src/runtime/wide_scenery.cpp`, called by `tools/model2_game.py` at 0x1d7a8, 0x1e5a8,
0x1eb3c and 0x27a40, and 0x30eb0 and 0x30f5c for the intros). The fixed scenery comes in lists, one for each stretch of the camera's ride; with a
wide picture the lists of the stretches before and after are sent too (two each way above
16:9), between two NOPs of the geometrizer (`screen::EXTRA_BEGIN` / `EXTRA_END`), and
`Model2Video::keep_if_aside` keeps an object of them only if none of its polygons reaches the
4:3 screen: those lists also hold the other state of things the game swaps (a door shut or
open) and scenery dressed again elsewhere (a building where the 4:3 screen does not see the
first one; drawn on the 4:3 screen too, it would stand in front of the game's own). An object
that already showed beside the 4:3 screen (in one of the last 8 lists) stays when the camera turns it into the 4:3 screen,
but only at the sides (its polygons' viewports cut there; a NOP with `screen::EXTRA_ID` before
each object says which one it is from one list to the next): a wall or a ceiling of the next
stretch would otherwise go from the side for the few frames until its stretch begins and the
game's own list has it, and come back, a blink at the side. So does one the game's own list
had the frame before (`screen::EXTRA_WAS_OWN`), left at a stretch's end as it goes out of sight
at the side, if it reaches no more than 48 board pixels into the 4:3 screen (further in, the
game took it away where it was seen). Any other one that reaches the 4:3 screen is judged once
the list is whole (`Model2Video::judge_aside`): if what of it is on the 4:3 screen lies behind
the game's own scenery there at every point of a grid (glass and other checkered polygons are
seen through), it stays at the sides and counts as shown; if it would be seen, it goes. Without
that, an object far behind a wall (FILE 2's hall, snap_3384: another stretch's walls behind the
upper floor's windows) was left out until a zoom took it wholly beside the 4:3 screen, then
kept, so the windows at the side went from the sky to those walls and back as the camera moved.
Whether it would be seen is judged at 6 x 6 points a polygon; whether the game draws nothing
there at all (the sky shows through a window) at a point every 2 board pixels (a window's pane is
a few wide), the game's polygons bucketed by 16-pixel squares of the screen. An object over the
game's sky at 6 or more of those points is refused, also when it already showed at the sides:
left out from then on, at the sides too, until the game's own list has it or it is not sent for
60 lists. Kept at the side, it met the game's sky along the 4:3 screen's edge, a wipe as the
camera zoomed (snap_3095).
A stage's intro (the camera turning around the players'
car) sends its scenery another way (0x30eb0, hooks at 0x30eb0 and 0x30f5c): a list of its own,
20-byte entries (model, x y z, a turn about x). Stage 1's has three, by the intro's frames
(0x50a2cc: up to 60, up to 150, then the last), each without what the 4:3 screen does not see
then, so at the sides buildings went and came at once as the camera turned (the glass building on
the right); the lists before and after the one it sends are sent too, as extra scenery the same
way. The props (shutters, cans,
things to shoot) show while the angle between them and where the camera looks is within a limit
of their own; that angle's tangent grows with the picture's width, and by 1.4 more. A prop shown
only so is drawn but cannot be shot (hook at 0x1eb3c): the shot test puts its spheres on the
screen (radius * f / z), and one beside the camera, z near 0, covered the whole screen, took
every shot and kept the enemies behind it from being hit (FILE 2, area 2). Characters and things made like them
(enemies, stacks of barrels or crates) are drawn while the point they stand at is inside a box
around the 4:3 screen (50 pixels more at each side); the box widens as the picture, and by 50
pixels more. What the game takes away or puts in at a time of its own (a prop when a stretch
begins, a character when it comes on) can still appear or go at the far side. With a 4:3
picture none of this runs and the game is as before; with a wide one a prop or a character
near the 4:3 screen's edge shows (a character can be shot) a little sooner.

## HD HUD (`src/video/hud_pack.*`)

The HUD is almost all tiles of the front planes (lives, PUSH START, CREDIT, RELOAD, SCORE, the
messages, the results screens); the revolvers are polygons (the HUD's window). HD HUD draws
them from a picture of any resolution, as Sega Rally 2's HD HUD and liveries do, in two steps:

- `--dump-hud [DIR]` (game and `vcop2_headless`; `out/hud` by default) keeps, at every frame
  that is not a shot flash, the tiles the front planes show (`TilePlanes::Tags::cells`) and the
  textured polygons of the HUD's window (`Model2Video::hud_textures`, with how each shows texel
  values 0-15). Tiles next to each other (also corner to corner) are one piece, as they were on
  the screen, so an upscaler sees whole words and pictures; each piece counts the frames that
  showed it, and its colours are kept from its brightest time (not half way through a fade). A
  piece of tiles all seen before is kept only once a second frame shows it. At the end the
  pieces shown the longest are taken first, each only if it has a tile none taken before has;
  when most of its tiles are already taken it is a mixture of two pictures (RELOAD blinking over
  the results, a counter going up over a message) and only the tiles of the same colour bank
  joined to the new ones are taken. They go, in the order the game first showed them, into
  sheets of 512x512 (wider for a wider piece), `hud_01.png` with `hud_01.txt` and on (pieces
  on shelves, 4 empty pixels around each): per tile its place, the hash of its 64 pens and the
  16 colours it was seen with (`tile`, or `copy` for the same tile again in another piece), per
  texture its place, size, `texheader` words, colours, and where texture RAM was in the data ROM
  with the hash of its texels (`@300000:...`). The pens and texels are read back from the
  player's `data.bin` (`hud_pack::Rom`: every tile pattern is there 32-byte aligned, texture RAM
  is a copy of it), so the sheets carry no ROM data but the colours, which are the palette after
  the colour tables and gamma; a tile or texture not in the ROM is written as its pixels, and
  sheets written that way still load. The sheets already in DIR are read
  first and left as they are; what is new goes in sheets numbered after them, so a pack can be
  painted a sheet at a time.
- With HD HUD on and any `textures/hud/hud_*.{png,txt}` next to the program, `Pack::load`
  takes each picture at any size with its sheet's proportions (one with no transparency takes
  the dump's), puts the sheets together (in rows, about as wide as tall) at the scale of the biggest, and
  decomposes each of its pixels into the game's own colours: the two pens of
  that tile (or texel values of that texture) whose blend is nearest, how far between them, the
  alpha and what is left over (RGBA8 each). Levels of half the size down to the dump's own are
  made the same way. A painted sheet is made to fit the dump first, since an upscaler, and
  above all an AI that draws the picture again, moves things and draws them at another size:
  the whole sheet is looked for first (up to 15% bigger or smaller and 16 pixels of the dump
  away, so the pieces far from its corner are not out of reach), then each piece up to 6 pixels
  of the dump around where that puts it and 20% bigger or smaller, then each shape of a piece
  (its pixels that touch in the dump, a letter of a logo) up to 3 pixels around where its piece
  went, since an AI also sets the letters a pixel or two apart (alpha and colours against the
  dump's, coarsely and then finer, on all the cores). It is put back with bilinear filtering,
  each pixel as its nearest shape (an empty one does not take another shape's edge, which would
  show it twice), and nothing is kept outside the pieces' places and 3 pixels of the dump
  around them (`align_pieces`, a second or two for a sheet). What the search found (each piece's
  and shape's size and move) is saved beside the sheet as `hud_NN.fit`, with a hash of all it
  looked at (the picture's pixels, the `.txt`'s tiles and colours, the pieces' places and a
  version of the search): the next load only puts the pieces back (all six sheets in under a
  second instead of about nine), and a sheet painted again, or a `.txt` changed, is looked for
  again and its `.fit` written anew. The `.fit` files of the sheets in the repository are in it,
  so the first start is quick too; one the game cannot write is simply looked for each time. Nothing is drawn more than 3
  pixels of the dump away from what the dump has there (an AI's additions in the empty space,
  which a texture's transparent texels would show). Of what is left there, only what touches the dump's pictures is kept: a mark painted apart
  in the empty space (a thin line beside the first heart) would show past a tile's edge. A copy of a tile whose painted outline or
  lightness, brought down to the dump's pixels, is far from the tile's own is not used, nor any
  of a piece where more than a fifth of the tiles have the wrong outline or colours (text set
  again in another font, a white letter of the next word painted where the dump has an orange
  digit). In a big picture (more than 64 tiles, a logo) a pixel painted within one of the
  dump's outline counts half, and a quarter of its tiles may be off, since an AI draws it a
  pixel bolder all around and its edge tiles hold little of it. The tiles of a piece left out keep the board's pixels unless another copy is good. Of the good
  copies of a tile the `tile` line is used when it was painted (the tiles of one picture from
  one place), else the one painted most (the most different from the dump).
  Sheets 08 and 09 hold the texts the export version shows instead of the Japanese ones
  (LANGUAGE ENGLISH: the how-to-play bubbles, the FILE screens' names, SHOOT OUTSIDE THE SCREEN,
  a rank), dumped with `--language english`, only the pieces with a tile the Japanese game never
  shows, whole, and drawn smooth from the dump's pixels until they are painted.
  `VkRenderer::set_hud` puts it all on the GPU once.

At run time a tile is found by its pixels (`Pack::tile_refs`: the char RAM of every tile the
front planes' maps use, hashed each frame) and a texture by its place, size and the hash of its
texels (`Pack::texture`, once a frame each). Where the maps show a whole piece of a sheet (found
from its first tile, three quarters of its tiles in their places, or a third with the rest of its
place blank, as two hearts of three) its cells take that piece's
own copies, so a message or a word shows as it was painted even if the painter moved its
letters; the other cells take each tile's chosen copy (`TilePlanes::Tags::tags` is per map cell). A
cell's copy alone keeps the board's pixels when it touches (corner to corner too, and through
other such cells) a tile no sheet has (`Pack::drop_beside_unknown`): the same letter or frame
painted in another text would otherwise show as squares in a text never dumped (a rank not
reached, the other language's). The front planes give, per pixel, the replaced
tile's entry, the pixel's place in it and its colour bank (`VideoHost::front_ref`, moved by
`wide_hud::spread` with the pixels; a transparent pixel of a replaced tile over a plane below is
marked `UNDER`); `join.frag` draws the pack there with the frame's pens (`palette_image`), each
of the four pixels it blends taken from the tile under it on the screen, so tiles meet as they
do on the screen wherever they sit in the atlas. A picture painted a little past its tiles' edge (a
thicker outline) is drawn up to three board pixels past it where the front planes draw nothing
(`SPILL`), for a tile of a whole piece (`WHOLE`; a tile's copy alone may sit next to another
picture in the atlas): such a pixel takes the nearest such tile's picture, carried on into the
space around it in the atlas (in the colours of the tile nearest it there), only what was painted
around that tile's column or row (the pens' top byte says whose a pixel is), never the next tile's
picture there. A row of a piece shown in part or more than once (one to four hearts, a sheet of
three) takes, cell by cell, the copy as far from the piece's end as the cell is from the row's
nearer end, where a whole copy changes, so the ends show the ends painted (two hearts: the
sheet's first and last). One heart shows the first one, so each copy should hold its own outline
inside its tiles. `poly.frag` does the same for a replaced
texture with the polygon's luma RAM, luma and colour, at the level of detail of the window, and
drops translucent texels under half alpha as the board does. With the colours of the moment the
atlas was dumped the picture shows as painted; when the game changes them (RELOAD's colours,
the blinking, the fades), the pack follows. The CPU picture (`--cpu-3d`, `--shots`) keeps the
board's HUD.
