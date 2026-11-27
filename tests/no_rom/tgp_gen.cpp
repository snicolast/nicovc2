/* Stand-in for the geometry coprocessor's program recompiled from the ROM (build/gen_tgp,
 * tools/recomp_tgp.py): an empty program, which no upload matches, so the interpreter would
 * run. Only for building without the ROM (tests/no_rom/files.cmake). */
#include "tgp_native.h"

static bool tgp_run(Mb86233 &) { return false; }
const TgpNative tgp_native = {nullptr, 0, tgp_run};
