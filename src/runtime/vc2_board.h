/* What Virtua Cop 2 tells the engine's Model 2 kit of itself (NicoEngine's docs/MODEL2_BOARD.md):
 * the board is its default, a 2A-CRX. */
#pragma once
#include "model2_board.h"
#include "sound_host.h"

namespace vc2 {

/* the gun board's values over the 4:3 screen, player 1's and player 2's (MAME INPUT_PORTS vcop2) */
inline constexpr GunRange GUNS[2] = {{137, 630, 36, 425}, {134, 627, 36, 425}};

inline void wire_board(Model2Board &b)   /* before bus_load() */
{
  b.wiring.kind = Model2Kind::CRX2A;
  for (int p = 0; p < 2; p++) b.wiring.gun_range[p] = GUNS[p];
}

/* MUSIC and EFFECTS apart (SoundHost::split): the game sends three-byte commands, a0 XX YY, where
 * XX 0x10 starts a tune and 0x11-0x14 play effects and voices. 1 the music's board, 2 the effects',
 * 3 both. 0x14 is an effect too: a0 14 08, sent again and again while the cars blow up (FILE 1's
 * motorway); given to both boards it played twice, harsh and too loud */
inline int sound_boards_of(uint8_t kind) { return kind == 0x10 ? 1 : kind >= 0x11 && kind <= 0x14 ? 2 : 3; }

/* The sound program takes some 2.7 s to start after its reset. A command that comes before, once
 * the power-on bytes (00 a0 00 01) are in, leaves the board silent until the next reset (issues #92
 * and #105). On a JPN cabinet the first bytes come at 11.5 s, after its warning screen; on an EXP
 * one, without it, at 1 s, and the attract's tune at 2 s. So nothing reaches the boards before this */
inline constexpr uint64_t SOUND_READY = 4 * Model2Sound::SAMPLE_RATE;

inline void wire_sound(SoundHost &s)     /* before start() */
{
  s.boards_of = sound_boards_of;
  s.ready = SOUND_READY;
}

}  // namespace vc2
