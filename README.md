<h1 align="center">Nico VC2</h1>

<p align="center">
  <b>An unofficial, fan-made recompilation of the 1995 arcade game Virtua Cop 2.</b><br>
  Not an emulator: the original program, recompiled to C++ on your own PC from your own copy, with a modern Vulkan renderer.
</p>

> [!IMPORTANT]
> **Unofficial fan project.** Not affiliated with, endorsed or sponsored by SEGA. Nothing from the
> original game is in this repository: no ROM, no code, no music or voices. To play you
> need your own copy of the arcade game (`vcop2.zip`), and the game is built from it on your PC.

<p align="center">
  <a href="https://www.youtube.com/@snicolast"><img src="https://img.shields.io/badge/YouTube-@snicolast-red?logo=youtube&logoColor=white" alt="YouTube: snicolast"></a>
  <a href="https://buymeacoffee.com/snicolast8u"><img src="https://img.shields.io/badge/Buy_me_a_coffee-snicolast8u-FFDD00?logo=buymeacoffee&logoColor=black" alt="Buy me a coffee"></a>
</p>

<p align="center">
  <img src="docs/img/stage1_street_aim.jpg" alt="Aiming at a gangster in a street of the first stage: the game's own lock-on sight, in true widescreen with the HD HUD" width="100%">
</p>

> [!NOTE]
> More enhanced picture options (ambient occlusion, ray tracing) are on the way: the menu shows them as COMING SOON until they are done.

## What you get

- **True widescreen**, 16:9, 21:9 and 32:9, not stretched: more of each street at the sides, and the HUD at the corners.
- **Smooth motion**: the 3D is also drawn between the game's own frames, at 120 / 144 Hz and above (OPTIONS > DISPLAY > MOTION).
- **Sun light and shadows**, **HDR lighting** and **bloom** on the explosions, lights and glass.
- **HD HUD**, redrawn for this port, and smooth edges on trees, fences and signs (CUTOUT EDGES).
- **Sharp picture** at any resolution: MSAA or FXAA, texture filtering, sharpen, saturation and gamma.
- **Light guns**: Sinden and any other gun that works as a mouse, over the whole picture, wide sides included. A shot off the screen reloads, as on the cabinet.
- **Two players**: a second mouse or light gun, or gamepads, join in as player 2.
- **Arcade sound**, with the music and the effects on volumes of their own.
- **PC EDITION or ARCADE ORIGINAL**: the new menus and graphics, or the cabinet as it was, from the SEGA logo and the attract.

<table>
  <tr>
    <td><img src="docs/img/stage2_harbor.jpg" alt="The helicopter by the ship at the harbor of the second stage"></td>
    <td><img src="docs/img/stage1_car_chase.jpg" alt="The car chase through downtown, from the police car"></td>
  </tr>
</table>

## ⚠️ ROM not included

You need your own **`vcop2.zip`** (MAME's `vcop2` set, Sega Model 2A-CRX, files like
`epr-18524.12`). Nothing from it is in this repository, and other versions will not work. The
chips are found by their CRC, so the names inside the zip do not matter; the build says which
ones are missing.

## Install

<p align="center">
  <a href="https://github.com/snicolast/NicoLauncher-Hub"><img src="docs/img/nicolauncher.png" alt="NicoLauncher" width="480"></a>
</p>

You need Windows 10/11 (64-bit) and a GPU with a Vulkan 1.3 driver (most from 2016 on).

Install it with **[NicoLauncher](https://github.com/snicolast/NicoLauncher-Hub)**, a free app that
downloads, builds, updates and starts the game for you. No Visual Studio, nothing to set up by hand.

1. Download NicoLauncher, either one:
   - **[NicoLauncher-setup.exe](https://github.com/snicolast/NicoLauncher-Hub/releases/latest/download/NicoLauncher-setup.exe)**, the installer: run it.
   - **[NicoLauncher-portable.zip](https://github.com/snicolast/NicoLauncher-Hub/releases/latest/download/NicoLauncher-portable.zip)**, everything in one folder: unzip it anywhere and run `NicoLauncher.exe`
     ([portable mode](https://github.com/snicolast/NicoLauncher-Hub/blob/main/docs/portable.md)).
2. In the launcher, open **Nico VC2**, press **Install** and choose your `vcop2.zip` when it asks.
3. Press **Play**.

### Update

With NicoLauncher: it tells you when there is something new. Press **Update**.

Without it: run `update.bat`. It downloads the changed files from GitHub (no git needed; in a
`git clone` it runs `git pull`) and rebuilds. Your ROM, settings and high scores are
kept; files you edited are backed up to `out\update_backup\`.

## Controls

| | Player 1 | Player 2 |
|---|---|---|
| Aim | Mouse or light gun, or a gamepad's left stick | Second mouse or light gun, a gamepad, or the arrow keys |
| Shoot | Left button, or A / RT | Right Ctrl |
| Reload | Right or middle button, or B / LT, or shoot off the screen | Right Shift |
| Coin + start | 5, then 1 (a gamepad's START does both) | 6, then 2 |
| Pause | Esc, or the gamepad's START / BACK | |

**PLAY** puts a credit in and starts. While one plays, a shot from a second mouse or light gun, or
START on another gamepad, joins in as player 2. **OPTIONS > GUNS > GUN TEST** shows every mouse
and gun Windows sees: fire player 1's gun and then player 2's there to keep them as those
players' guns.

Every key above can be changed, for each player, in **OPTIONS > GUNS > PLAYER 1 KEYS** and
**PLAYER 2 KEYS** (aim, shoot, reload, coin, start), two for each: choose one and press the key. They are kept
in `controls.ini` next to the game, which can be edited by hand too (an arcade cabinet's J-PAC, for
example). 5 / 1 and 6 / 2 always put the coins in and start, as light guns send them; Esc, F2, 9,
F3, F9, F11, Tab and + / - stay the game's.
A row takes a joystick's button too: a light gun's in gamepad mode (a GUN4IR's START and SELECT,
for example, set per gun as in MAME) or a gamepad's, and a mouse's or light gun's right, middle, 4
or 5 button (each gun's own; a right or middle button given to a row no longer reloads on that gun,
shooting off the screen still does). Press it instead of a key: if the game cannot use what came, the line
under the controls says what it was and from which device.

Want your own crosshair? In **OPTIONS > CONTROLS**, **PLAYER 1 PICTURE** picks a PNG (with
transparency), copied next to the game as `crosshair.png`; **PLAYER 2 PICTURE** gives player 2 their
own (`crosshair_p2.png`, otherwise they use player 1's). It is centred on the gun, and its size is
in pixels of a 1080p screen (it scales with the window). **CROSSHAIR STYLE: DEFAULT** goes back to
the drawn sights.

F11 toggles fullscreen and F2 is the cabinet's test button (its settings menu: 9 moves, F2
confirms). Everything else is in **Options**, kept in `settings.ini` next to the game.

## Performance

Running slow? In OPTIONS, try these in order:

- **DISPLAY > MOTION: ORIGINAL** (the game's own 60 frames, none drawn between them).
- **GRAPHICS > SUN SHADOWS: OFF**, then **BLOOM: OFF**.
- **DISPLAY > ANTI-ALIASING: FXAA**, or fewer MSAA samples, or a lower 3D resolution.

## More

- **Your own HUD**: `--dump-hud` writes the HUD the game shows as sheets in `out\hud\`; a repainted
  sheet in `textures\hud\` with its `.txt` replaces it. The `.txt` holds only hashes: the game
  reads the pixels from your own ROM. See [the picture](docs/video.md).
- **Graphics problem?** F9 saves a snapshot of the second before and after in `out\snap\`: attach
  it to an issue.
- [How it works](docs/ARCHITECTURE.md): the hardware and the three recompilers (the i960 program,
  the geometry processor's and the sound board's 68000), with a page each for the
  [recompilers](docs/recompilers.md), the [picture](docs/video.md), the [sound](docs/sound.md) and
  the [window, controls and menu](docs/window.md).
- Other recompiled arcade games: [Sega Rally 2](https://github.com/snicolast/SegaRally2Native),
  [The Lost World](https://github.com/snicolast/LostWorldNative) and
  [Star Wars Trilogy](https://github.com/snicolast/StarWarsTrilogyNative).

## Support

If you enjoy the port and want to help with the time and tools behind it, you can buy me a coffee.
Entirely optional: it supports the work on this project, not the game, which belongs to Sega.

<a href="https://buymeacoffee.com/snicolast8u"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="50"></a>

## License

The code in this repository is under the [MIT License, with additional terms](LICENSE). The
libraries and fonts in `third_party/` keep their own licenses, and so do the parts taken from MAME
(BSD-3-Clause, named in each file). The board, its sound and the recompilers come from
[NicoEngine](https://github.com/snicolast/NicoEngine), under its own license, downloaded when the game is built. The port's own art (the HD HUD, the menus' pictures and music, the
gamepad button pictures) is in [Nico HD Packs](https://github.com/snicolast/nicohdpacks), downloaded when the game is built;
the button pictures are [Controller Input Icons](https://opengameart.org/content/controller-input-icons) by ElDuderino (CC0), and
the menu music was made with Suno for this port.
The game itself (ROM, code, data, music and voices) is not included and stays the property of its
owners: you need your own copy of `vcop2.zip`.

**No prebuilt downloads.** The license does not allow anyone to share a compiled build of this
port, a ROM, or anything made from one. I have never published any of them: everyone builds the
game themselves from their own `vcop2.zip`. Any ready-to-play download you find elsewhere is
not from me, breaks the license, and is at your own risk.

<sub>A fan project for personal use, not affiliated with or endorsed by SEGA. Virtua Cop is a
trademark of SEGA.</sub>
