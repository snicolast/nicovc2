#!/usr/bin/env bash
# Builds everything on Linux: extracts nothing (data/ must exist, see tools/romtool.py),
# recompiles the ROM's programs and runs CMake.
#   bash tools/build.sh                  build/cmake: VirtuaCop2, vcop2_headless, i960_harness, tests
#   bash tools/build.sh vcop2_headless   only that target
#   TARGET=win64 bash tools/build.sh     cross-compiles VirtuaCop2.exe with MinGW-w64 into build/win64
#                                        (after a native build, whose generator programs it uses)
# On Windows use build.bat.
set -euo pipefail
cd "$(dirname "$0")/.."
# The recompilers are NicoEngine's (tools/nico_tools.py): from its archive, downloaded once, or from
# the checkout NICO_ENGINE_DIR names, which the build then uses too
if [ -n "${NICO_ENGINE_DIR:-}" ]; then
  export NICOENGINE_DIR="${NICOENGINE_DIR:-$NICO_ENGINE_DIR}"
else
  read -r _ file url sha < <(grep '^NicoEngine ' third_party/deps.txt)
  mkdir -p third_party/downloads
  if ! echo "$sha  third_party/downloads/$file" | sha256sum -c --status 2> /dev/null; then
    curl -fL --retry 3 -o "third_party/downloads/$file" "$url"
    echo "$sha  third_party/downloads/$file" | sha256sum -c --quiet
  fi
fi
ENGINE="-DNICO_ENGINE_DIR=${NICO_ENGINE_DIR:-}"
python3 tools/recomp_tgp.py data/program.bin build/gen_tgp
python3 tools/recomp.py data/program.bin build/gen | grep -v "branch to unknown" | head -1
if [ "${TARGET:-native}" = win64 ]; then
  [ -x build/cmake/m68k_ops ] || { echo "run tools/build.sh first: the cross build uses its generator programs"; exit 1; }
  cmake -S . -B build/win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=tools/mingw-w64.cmake -DHOST_TOOLS="$PWD/build/cmake" -DVC2_TESTS=OFF "$ENGINE" > /dev/null
  cmake --build build/win64 --target "${1:-VirtuaCop2}"
else
  cmake -S . -B build/cmake -G Ninja "$ENGINE" > /dev/null
  cmake --build build/cmake ${1:+--target "$1"}
fi
