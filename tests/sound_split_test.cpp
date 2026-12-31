/* SoundHost::route (the engine's sound_host.h) with this game's commands (vc2_board.h), MUSIC and
 * EFFECTS apart: each three-byte command
 * a0 XX YY goes to the music board (XX 0x10, a tune), to the effects board (0x11 to 0x14,
 * effects and voices) or to both (anything else), byte by byte and as far apart as it came,
 * once its kind is known. A byte outside a command waits behind those still due.
 * SoundHost::when: what comes before the sound program has started waits for it (issue #105). */
#include <cstdio>
#include <memory>
#include "vc2_board.h"

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

/* the board a command of kind `kind` goes to: 1 music, 2 effects, 3 both */
static int board_of(uint8_t kind)
{
  auto host = std::make_unique<SoundHost>();   /* over 1 MB (two SCSPs' tables): not on the stack, 1 MB on Windows */
  SoundHost &h = *host;
  vc2::wire_sound(h);
  h.split = true;
  h.route(0xa0, 10); h.route(kind, 11); h.route(0x01, 12);
  if (h.pending.size() != 3) return -1;
  for (const SoundHost::Pending &p : h.pending) if (p.to != h.pending[0].to) return -1;
  return h.pending[0].to;
}

int main()
{
  check(board_of(0x10) == 1, "a0 10: a tune goes to the music board");
  check(board_of(0x11) == 2 && board_of(0x12) == 2 && board_of(0x13) == 2, "a0 11-13: effects and voices go to the effects board");
  check(board_of(0x14) == 2, "a0 14: the explosions' effect goes to the effects board alone (it played twice)");
  check(board_of(0x0f) == 3 && board_of(0x15) == 3 && board_of(0x00) == 3, "any other command goes to both");

  auto host = std::make_unique<SoundHost>();
  SoundHost &h = *host;
  vc2::wire_sound(h);
  h.split = true;
  h.route(0xa0, 100);
  h.route(0x10, 101);
  check(h.pending.empty() && h.packet_len == 2, "the first two bytes wait until the kind is known");
  h.route(0x05, 103);
  check(h.pending.size() == 3 && h.packet_len == 0, "the third byte lets the command go");
  check(h.pending.size() == 3 && h.pending[0].at == 103 && h.pending[1].at == 104 && h.pending[2].at == 106,
        "each byte keeps its distance, all as late as the command took to come");
  check(h.pending.size() == 3 && h.pending[0].byte == 0xa0 && h.pending[1].byte == 0x10 && h.pending[2].byte == 0x05,
        "the bytes go in order");
  h.route(0xff, 50);
  check(h.pending.size() == 4 && h.pending[3].at == 107 && h.pending[3].to == 3,
        "a byte outside a command goes to both, after the ones still due");
  h.route(0xa0, 200); h.route(0x12, 200); h.route(0x30, 200);
  check(h.pending.size() == 7 && h.pending[4].to == 2 && h.pending[4].at == 200, "the next command keeps its own time and board");

  auto early = std::make_unique<SoundHost>();
  SoundHost &e = *early;
  vc2::wire_sound(e);
  const uint64_t READY = vc2::SOUND_READY, BYTE = SoundHost::BYTE_TIME;
  check(e.when(46771) == READY && e.when(46785) == READY + BYTE && e.when(88944) == READY + 2 * BYTE,
        "bytes from before the sound program's start wait for it, in order and a byte's time apart");
  check(e.when(READY + 1) == READY + 3 * BYTE, "a byte that comes while those are going waits behind them");
  check(e.when(READY + 1000) == READY + 1000 && e.when(READY + 1013) == READY + 1013, "later bytes go as they come");
  e.split = true;
  e.route(0x00, READY);
  check(e.pending.size() == 1 && e.pending[0].at == READY && e.pending[0].to == 3, "a held byte outside a command is not given early");

  if (failures) return 1;
  printf("sound split: all checks passed\n");
  return 0;
}
