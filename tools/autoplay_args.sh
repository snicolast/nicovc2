#!/usr/bin/env bash
# Prints vcop2_headless options for an automatic game: coins, start, a stage (1-3) chosen at the
# stage select screen and then shots all over the screen, with a new coin and start now and
# then to continue. Used to reach game code:  RUN_ARGS="$(bash tools/autoplay_args.sh 2)"
STAGE=${1:-1}; FRAMES=${2:-30000}
X=$(awk "BEGIN{print 0.17 + ($STAGE - 1) * 0.33}")
printf -- "--press 1500 6 coin1 --press 1520 6 coin1 --press 1700 6 start1 --aim 0 %s 0.3 --press 1800 4 trigger1 --press 1840 4 trigger1 " "$X"
# The positions come from a random generator of its own, always the same: some awks (mawk)
# ignore the seed of srand(), and then each run would play a different game
awk -v n="$FRAMES" 'function rnd() { seed = (seed * 16807) % 2147483647; return seed / 2147483647 }   # exact in doubles
BEGIN{ seed = 7; for (f = 2000; f < n; f += 12) {
  if (f % 1200 == 8) printf "--press %d 6 coin1 --press %d 6 start1 ", f, f + 30;
  if (f % 300 == 200) printf "--aim %d -1 -1 ", f; else { x = 0.1 + 0.8 * rnd(); y = 0.15 + 0.7 * rnd(); printf "--aim %d %.2f %.2f ", f, x, y }
  printf "--press %d 3 trigger1 ", f + 2 } }'
