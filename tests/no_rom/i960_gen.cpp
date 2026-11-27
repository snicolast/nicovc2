/* Stand-in for the i960 program recompiled from the ROM (build/gen, tools/recomp.py): no
 * function at any address. Only for checking that the game and the tests compile and link
 * without the ROM (tests/no_rom/files.cmake); a game built with it is never run. */
#include "i960_rt.h"

GenFn rt_lookup(uint32_t) { return nullptr; }
