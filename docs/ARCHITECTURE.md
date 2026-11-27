# Native port architecture

Goal: a PC executable that runs the original logic of Virtua Cop 2 translated to C++, with its own
engine for graphics, sound and controls, built the same way as LostWorldNative. The game needs your
`vcop2.zip`; the repository never contains ROM data (`data/` is in `.gitignore`).

This page has the hardware, the layout and how the port is checked. Each part has a page of
its own:

- [Recompilers](recompilers.md): what is known of the i960 program, how its code is found and
  translated, and the geometry coprocessor's and the sound 68000's programs.
- [Picture](video.md): the 3D and 2D planes, the Vulkan renderer, MOTION SMOOTH and wide screen.
- [Sound](sound.md): the sound board, and music and effects apart.
- [Window, controls and menu](window.md): the playable program, inputs, saved memory and the PC menu.

## Layout and build

The repository follows the other recompiled ports (LostWorldNative, StarWarsTrilogyNative):

| | |
|---|---|
| `tools/` | `romtool.py` (ROM to `data/`), the recompilers (`recomp.py` i960, `recomp_tgp.py` geometry program, `recomp_m68k.py` sound program) and build helpers |
| `src/runtime/` | the machine both programs run (`machine.*`) and their two mains (`main_game.cpp`, `main_headless.cpp`), the window and its parts (`sdl_front.*` and what it lists), the i960 runtime, the memory map, the board's devices and what the port reads of the game's state (`game_state.h`) |
| `src/video/` | geometrizer and rasterizer, tilemaps, the Vulkan renderer and its shaders |
| `src/audio/` | sound board: SCSP, the 68000's memory and glue |
| `src/ui/` | the PC menu and its options (`frontend.*`) |
| `src/common/` | small helpers shared by all of them: files, the screen's size, MSAA samples |
| `res/` | pictures of the menu: the gamepad's buttons (CC0) and the port's credit |
| `tests/` | ctest: unit tests, and the recompiled programs against their interpreters (`tests/i960_ref` is MAME's i960 core); `no_rom/`: stand-ins for the code made from the ROM, to build without it (the GitHub workflow) |
| `third_party/` | Musashi; `deps.txt` lists what is downloaded at build time (SDL3); volk, the Vulkan headers and glslang (shader compiler); stb (fonts and PNG for the menu); minimp3 (CC0, the menu's music); `fonts/` (OFL) |

`build.bat` (Windows, Visual Studio) or `tools/build.sh` (Linux) run the steps: extract the ROM,
recompile the i960 and geometry programs into `build/gen` and `build/gen_tgp`, then CMake, which
also builds Musashi's generator and recompiles the sound program as part of the build.
`hub.toml` describes the same steps for NicoLauncher with its own toolchain (llvm-mingw).
The game is built and played on Windows with `build.bat`; GCC and clang on Linux and MinGW-w64
GCC for Windows are checked too. GCC and clang build our own code with `-Wall -Wextra -Wshadow`
(`VC2_OWN_SOURCES` in `CMakeLists.txt`); the ports of MAME keep upstream's code as it is.

## Original hardware (Model 2A-CRX)

Sources: MAME `src/mame/sega/model2.cpp` (`ROM_START( vcop2 )`, `model2_base_mem`,
`model2a_crx_mem`), `src/devices/cpu/i960/i960.cpp` (`device_reset`).

| Part | Original | In the port |
|---|---|---|
| CPU | Intel i960KB, 25 MHz | Code translated to C++ (static recompilation) |
| Geometry | Fujitsu MB86234 "TGP", program uploaded by the i960 | Its uploaded program translated to C++ too, MAME's interpreter for anything else |
| 3D | Sega/Lockheed Martin rasteriser, 4-bit intensity texels, no depth buffer | MAME's geometrizer, then an own Vulkan renderer (MAME's rasterizer on the CPU as reference and fallback) |
| 2D | System 24 tilemaps | Drawn by the CPU after MAME's tilemap chip |
| Sound | 68000 + SCSP | 68000 program translated to C over Musashi's state, SCSP from MAME |
| Guns | Analog position | Mice, light guns and game controllers |

## ROM regions (`tools/romtool.py`)

| File | Mapped at | What |
|---|---|---|
| `program.bin` (2 MB) | `0x00000000` | i960 program |
| `data.bin` (16 MB) | `0x02000000` | Game data (last 1 MB mirrored 3 times) |
| `polygons.bin` (4 MB) | geometry side | 3D models |
| `textures.bin` (4 MB) | video board | Textures |
| `sound_program.bin`, `sound_samples.bin` | sound board | 68000 program, SCSP samples |
| `tgp_tables.bin`, `math_tables.bin` | CPU board | TGP tables, 1/x and 1/sqrt(x) tables |
| `video_unk.bin` | video board | Linked to the 315-5645 chip |

## Validation

`tests/i960_ref` is MAME's i960 core running on its own (the reference, `i960_harness`);
`src/runtime/machine.cpp` runs the recompiled code on the same memory map (`src/runtime/memory.cpp`)
and the same board (`src/runtime/model2_board`: interrupt controller, timers, 315-5649 I/O chip,
UART, geometry coprocessor). Devices tick only at taken back branches, where the recompiled code
calls `POLL`, so interrupts arrive at the same instruction in both.

`bash tools/check_boot.sh [steps]` runs both from the reset and compares globals, AC and every
RAM byte, and ctest's `boot` does the same for 30 million instructions. To find the first
instruction where they part, build with `-DCMAKE_CXX_FLAGS=-DRT_TRACE` and use `--trace FROM TO`
(or `HTRACE_FROM`/`HTRACE_TO` for the harness). ctest's `interpreters` compares the game with
the recompiled geometry and sound programs against the same run with both interpreted.

Results (2026-11-11, with the geometry coprocessor): identical after 900,000,000 instructions
(4,141 frames, about 72 s of machine time), with vblank and timer interrupts and the TGP running
its uploaded program (124 M TGP instructions, 2.7 M words sent to the geometrizer). The recompiled
code runs 3,000,000,000 instructions (13,800 frames, about 4 minutes of attract mode) in about
7 s without reaching code it does not know. Timers read the hosts' exact instruction counter.
