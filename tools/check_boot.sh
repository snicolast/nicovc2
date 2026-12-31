#!/usr/bin/env bash
# Runs the reference interpreter and the recompiled code from the reset for N instructions
# and compares global registers, AC and every RAM byte (ctest's "boot" does it for 30 million).
#   bash tools/check_boot.sh [instructions]
set -euo pipefail
cd "$(dirname "$0")/.."
STEPS=${1:-3000000}
bash tools/build.sh
mkdir -p out
# the harness is NicoEngine's: what src/runtime/vc2_board.h tells the game's own board
./build/cmake/i960_harness --steps "$STEPS" --board 2a --guns 137 630 36 425 --guns2 134 627 36 425 --dump out/harness_state.bin | grep stopped
./build/cmake/vcop2_headless --steps "$STEPS" --dump out/gen_state.bin
if cmp -s out/harness_state.bin out/gen_state.bin; then
  echo "SAME: recompiled code and interpreter agree after $STEPS instructions"
else
  echo "DIFFERENT: $(cmp -l out/harness_state.bin out/gen_state.bin | wc -l) bytes"; exit 1
fi
