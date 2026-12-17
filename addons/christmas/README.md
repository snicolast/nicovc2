# Christmas Rush for Nico VC2

## Christmas Rush

Choose **PLAY > CHRISTMAS RUSH** in the PC Edition main menu. The patrol car comes into view directly, skipping stage select and the File 1 card. The opening music continues through the instructions. The street stays fixed from the first playable frame. The camera turns past the lights and the snow on the parked car’s roof, hood and trunk. The lights follow the music from the first shot of the street through the instructions and gameplay. Shoot or press Enter to start the clock. Esc or the gamepad's Back button opens the usual pause menu. Resume or choose **QUIT TO MAIN MENU**. **PLAY > VIRTUA COP 2** launches the standard game. Rush requires Vulkan and the new 3D renderer.

Look for the decorated tree beside **CHRISTMAS RUSH**. Leaving via **EXIT**, **QUIT TO MAIN MENU**, **QUIT GAME** or standalone Escape shows a six-second holiday card with the existing menu logo and a yellow #25 GT following the sleigh. The card plays in full and ignores button presses, clicks and keys. Closing the window exits immediately.

On Windows, `addons\christmas\play-menu.cmd` opens the menu using the separate test build when present. For rapid testing, `addons\christmas\play-arcade.cmd` skips both the menu and the patrol car and starts at the ready screen. Escape exits that standalone session.

* Start with 60 seconds. Both players contribute to one score. Each has six confetti poppers. Shoot off screen or use the usual reload control to refill at any time. Empty clicks cannot score or collect gifts. A checkpoint refills both players.
* Enemies run in from either side, round the shop corner or emerge from behind the box or car. The routes use positions measured in the opening waves and new paths for the fixed view. A visible enemy can be shot before its ring appears. The escape countdown starts once it has entered.
* The first shot stops the threat and scores 100 points, or 200 for the head. Hits to the head, chest, arms and legs produce different reactions. Hit the same enemy again within 0.35 seconds for double points, then again within another 0.35 seconds for triple. Follow-ups multiply that enemy’s first award without advancing the streak. Live enemies take priority over falling ones. Keep hitting to build a multiplier up to five. Missing or letting a target escape breaks the streak. A red ring is your last warning. Each enemy that escapes costs two seconds. You can still shoot until the enemy disappears. Missing a shot or letting Santa pass costs no time. An incoming hit produces a short edge flash and a descending cue. The clock shows the loss for 1.2 seconds, adding together hits less than half a second apart.
* Hit Santa five times per gift. Partial hits carry across passes. The first round takes two gifts, then two or three, then three or four, then four from round five. Enemies leave faster and the sleigh speeds up.
* The last gift triggers CHECKPOINT, adds 20 seconds and 1,000 points, and freezes the clock and targets for the dance. A gold star appears above the dancers for eight beats. The same surviving targets return when play resumes.
* At zero, the five best scores are shown. If you qualify, type three initials or shoot the upper or lower halves of the letters to change them. Press Enter or shoot OK. Shoot **RETRY** to start another round or **EXIT** to see the holiday card and return to the main menu. In standalone mode **EXIT** closes the game after the card. You can also select with Left or Right and confirm with Enter. The local ranking lives in `xmas-rush.scores` beside the Christmas executable. The original game's records are separate.

The standalone arcade script sets `VC2_XMAS_ARCADE=1` locally. Its debug jump provides the opening view. Rush reads the File 1 skeleton, 21 hit volumes, reaction tables and animation clips from the loaded game data. Shots use nine body regions and the current stance. Follow-ups blend from the pose at impact. The third hit chooses a finisher based on the last region struck and avoids repeating either earlier reaction. The addon controls routes, timing and transitions at 60 ticks per second. Gunfire and rendering use the same posed joints. Each enemy hit shows the File 1 impact sprite at the shot position (blue for P1, red for P2), followed by a brief white flash on the target. The first hit releases the hat. Confetti only bursts when the enemy lands. Rush drives the existing VC2 effects board for gunfire and enemy reactions. Santa, reloading and the confetti burst keep their holiday cues. All of these follow the EFFECTS slider independently of the music. If the expected motion tables are unavailable, Rush uses procedural poses. No original game assets are packaged here. Standard File 1 remains available through the previous scripts.

## Original File 1 holiday route

This removable build adds snow, seasonal music, a repeatable three-gift dance, 3D confetti and hats to File 1 in PC Edition. Enemies in the jewellery shop, chase and warehouse get Santa hats, including the boss. The hat is worn from the first appearance, including distant and medium meshes. Wider heads get a larger brim to cover the hair. On a takedown it comes off, spins and falls out of view over about a second. Each actor is tracked separately. Other Files, Arcade Original and the old renderer keep their original appearance.

## From the opening shot

Snowflakes drift in world space and move past the camera during the chase. The jeweller's glass and a covered road section use approximate world boundaries. Scenery occludes the flakes. A synthesised arrangement of Jingle Bells and Deck the Halls replaces the music bus while File 1 is active. The MUSIC and EFFECTS sliders stay separate.

## Three gifts

On Windows, double-click `addons/christmas/play-santa.cmd` to practise. It starts File 1 with invincibility and 5 to 8 seconds between passes. To practise at the start of the chase, run `addons\christmas\play-santa.cmd --debug-jump 1 2 1` from the project root. For normal timing (10 to 20 seconds between passes) use `play-file1.cmd`. Santa enters from a random side and crosses the top of the playfield at different heights. Three short laughs and rising bells signal his entry side.

Land five hits for each of the three gifts. Each gift makes the next crossing faster and the dips steeper. The speed and hit goal stay fixed during a pass, including in practice. Aim for Santa, the sack or the sleigh. The sparkling trail is outside the target. Each separate click lights a window and plays a rising chime. Both players contribute. A successful press goes only to the sleigh, so it costs no ammo and cannot hit somebody behind it. Clicks elsewhere still play normally. Holding down a button counts once.

Once all windows light up, a parcel falls and flies into the top row automatically. A row of lights under the gifts shows your progress. Hits carry over if Santa escapes, even across several passes. A new parcel starts with empty lights. Collected gifts count for the current File 1 run, across both players. The third parcel starts an eight-beat dance (3.2 seconds). The game thread holds the current frame and the camera, actions and timers stay still. Only the music, star, notes and dancers continue. Enemies in view use their own articulated parts. Extra 3D dancers join in open spaces. Between three and five fill an empty screen, depending on the aspect ratio and the random draw. They leave at the end of the dance. Opening the pause menu ends the dance early. Play resumes with zero gifts and another chance at the full set. There is no save-file change.

On Windows, `addons\christmas\play-dance.cmd` starts with zero gifts, normal intervals and invincibility. Run `addons\christmas\play-dance.cmd --last-gift` to start the first round with two gifts and practise the last five hits. The preview uses practice intervals. After the dance you start a new collection from zero.

## Build

The seasonal branch enables Rush automatically with the standard build and executable name. To build the regular game without any seasonal integration, configure with `-DVC2_CHRISTMAS=OFF` and no project include.

For a standalone test build named `VirtuaCop2-Christmas`, start from a working VC2 source tree with your own local data and the generated programs already in place. From the project root, use your usual CMake toolchain in a **separate** build directory. For example, in PowerShell with Visual Studio installed:

```powershell
cmake -S . -B build/xmas "-DCMAKE_PROJECT_VirtuaCop2Native_INCLUDE:FILEPATH=$PWD/addons/christmas/christmas.cmake" -DGAME_IN_SOURCE_DIR=OFF -DVC2_TESTS=ON
cmake --build build/xmas --config Release --target VirtuaCop2 christmas_test
ctest --test-dir build/xmas -C Release -R christmas_hat --output-on-failure
```

For Ninja, pass the same generator and compiler options as the base build. The tests also compile with VC2's standard no-ROM stand-ins.

## Play and compare

Double-click `addons/christmas/play-file1.cmd` on Windows to jump to File 1, Area 1, Wave 1. This uses the built-in debug jump and skips the front end. For an easy test run `addons\christmas\play-file1.cmd --invincible` from the root. Let the first target approach without firing. Check the hat inside the green ring, then take down the first enemy and watch the hat leave the head as the camera pulls back. The next hood should arrive wearing its own hat. Continue to the two men with sunglasses and check the hats in Motion Smooth as both men fall.

Set `VC2_CHRISTMAS=0` in the environment before startup to hide the menu entry and disable seasonal features. The full File 1 experiment requires the explicit no-menu script. Delete the add-on directory and reconfigure without a project include to remove the seasonal build, or switch back to the regular branch.

## Integration

CMake generates private copies of the menu, video, SDL, game host, Vulkan renderer and join shader inside the seasonal build. Rush draws the rings and contact shadows at the final output resolution before the sights. Its pixel-art HUD, instructions and high scores use nearest-neighbour sampling independently of the 3D texture filter and HD HUD setting. Automatic 3D scale starts at 3x in Rush. Use `--3d-scale 2` for a lighter setting. Configuration fails if the motion, input, HUD or audio hooks become ambiguous. The SDL hooks use the existing sight coordinates, HUD buffer and stereo mix. The sleigh and presents are original pixel art. A voice synthesizer and bell tones run through the game's volume and effects controls. Setting `VC2_SANTA_TEST=1` shortens the wait for practice. The only change outside this directory is the optional CMake include and its on/off switch. No edits to the original renderer, shaders, menu sources or gameplay code are required. The edition check uses the current PC-only steady lighting flag. Revisit this check if the two editions ever share that flag.

For heads shared between characters, the add-on checks the role at actor offset `0xc90` and matches the neck in camera space. Local bounds exclude target rings and other effects at the same pivot. Dedicated hood and sunglasses models can also appear in scripted entrances before activation. Just before motion matching, a matching instance gets a cached visual variant with 47 new triangles in head space. The original face range stays available. The variant shares the head's transform, interpolation and occlusion, with a private matte material and extended shadow bounds. The original targeting graphic still draws over it.

A rise in either player's takedown count and the actor's fall state trigger the flight. The add-on matches the actor's head pivot to the draw list in camera space, then simulates the loose hat in world space at the board's 57.52 Hz. Each fit uses a shared 33-face mesh. The launch frame still uses the head's interpolation and seeds the loose hat's first pose. A separate motion key, face count and local bounds let Motion Smooth use the hat's own previous transform for each subsequent frame. The hat has zero weight in the camera estimate. It does not participate in collision or scoring. All work RAM access is read-only. The actor layout and camera offsets are specific to this VC2 revision. Start a replay before the takedown to see the launch.

A visible takedown also releases 24 pieces of confetti. Up to three bursts can overlap. Each piece has its own Motion Smooth history and shares one of four coloured quads. The meshes, material slots and palette indices are specific to File 1. The bonus runs live on the game thread. F9 snapshots contain the original board state and do not save the random sleigh schedule or gift count.
