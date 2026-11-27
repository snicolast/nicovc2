# Musashi

Motorola 680x0 emulator by Karl Stenerud, version 3.32, MIT licence (see the header of
`m68k.h`). From https://github.com/kstenerud/Musashi, unmodified: `m68k.h`, `m68kconf.h`,
`m68kcpu.c`, `m68kcpu.h`, `m68k_in.c`, `m68kmake.c`, `m68kdasm.c`, `readme.txt` and the
SoftFloat headers that `m68kcpu.h` includes.

`m68kfpu.c` and `m68kmmu.h` are **not** the upstream files: they are empty stand-ins written
for this project, because the sound CPU is a plain 68000 without FPU or MMU.

`CMakeLists.txt` builds `m68kmake` and runs it to generate the opcode handlers into the build folder.

The sound program itself is recompiled by `tools/recomp_m68k.py`, which reuses the bodies of
the generated handlers and the disassembler (only at build time, for instruction lengths).
The generated C therefore contains Musashi code and carries the same licence.
