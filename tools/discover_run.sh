#!/usr/bin/env bash
# Runs the recompiled game and, each time it reaches code the static analysis missed
# ("no generated code for X"), adds X to tools/seeds.txt, regenerates and runs again.
#   bash tools/discover_run.sh [instructions] [max rounds]
# RUN_ARGS adds options to the run, e.g. scripted inputs: RUN_ARGS="--press 1500 6 coin1"
set -euo pipefail
cd "$(dirname "$0")/.."
STEPS=${1:-3000000000}
ROUNDS=${2:-50}
bash tools/build.sh vcop2_headless
for ((n = 1; n <= ROUNDS; n++)); do
  out=$(./build/cmake/vcop2_headless --steps "$STEPS" ${RUN_ARGS:-} 2>&1 || true)
  miss=$(printf '%s\n' "$out" | sed -n 's/^no generated code for 0x\([0-9a-f]*\) (\(.*\))$/\1 \2/p' | head -1)
  if [ -z "$miss" ]; then printf '%s\n' "$out" | tail -3; echo "round $n: no missing code"; exit 0; fi
  addr=${miss%% *}
  if grep -qi "^$addr\b" tools/seeds.txt 2>/dev/null; then
    echo "round $n: $addr is already a seed and still missing: $miss"; exit 1
  fi
  echo "round $n: new entry $miss"
  echo "$addr  # ${miss#* }" >> tools/seeds.txt
  bash tools/build.sh vcop2_headless
done
