# Reference i960 interpreter

MAME's i960 core (`i960_core.cpp`, `i960.h`; BSD-3-Clause, Farfetch'd and R. Belmont) running
outside MAME with a minimal stub (`mame_stub.h`) on the game's memory map and devices
(`src/runtime/memory.cpp`, `src/runtime/model2_board.cpp`). It is what the recompiled program
is compared with: `tools/check_boot.sh N` runs both for N instructions from the reset and
compares the global registers and every byte of RAM.

It is a test tool: the game does not contain it.
