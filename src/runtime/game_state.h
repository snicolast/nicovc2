/* What the port reads of Virtua Cop 2's own state, in its work RAM. The addresses were found by
 * watching the game run; this is the one place that knows them. */
#pragma once
#include <cstdint>

uint32_t mem_read(uint32_t a, int bytes);   /* the host's (i960_rt.h) */

namespace vc2 {

constexpr uint32_t STATE = 0x500038;                         /* low byte: the game's state, below */
constexpr uint32_t PLAYING[2] = {0x502088, 0x50208c};        /* player 1, player 2: 0 not playing, 1 playing, 2 CONTINUE? */
constexpr uint32_t P1_LIVES = 0x502090;                      /* a byte (tests: --hold 0x502090 4) */
constexpr uint32_t LIVES[2] = {0x502090, 0x502094};          /* bytes: lives left, player 1 and 2 */
/* bytes: the bullets in player 1's and 2's gun (DemulShooter's Game_Model2Vcop2.cs; GUN OUTPUTS) */
constexpr uint32_t AMMO[2] = {0x507260, 0x507264};
constexpr uint32_t CREDITS = 0x5d05c0;                       /* a byte: the credits (one taken at a start) */
/* the gun's raw x the game takes for player 1's / 2's sight, before it clamps it to the
 * calibrated range (i960_rt.h rt_gun_x) */
constexpr uint32_t GUN_X[2] = {0x507214, 0x50721c};

/* 0 booting, 1 the attract, 2 the stage select, 3 and the start of 4 the stage's FILE screen,
 * 4-8 a stage. A game also goes through 0 and 1 for a few frames on its way to a stage */
inline uint32_t state() { return mem_read(STATE, 4) & 0xff; }
inline bool in_attract() { return state() <= 1; }
inline bool in_stage() { const uint32_t s = state(); return s >= 4 && s <= 8; }
inline bool playing(int player) { return mem_read(PLAYING[player], 4) != 0; }
/* 0 not playing, 1 playing, 2 on its CONTINUE? count (where a credit and start is what it waits for) */
inline int status(int player) { const uint32_t v = mem_read(PLAYING[player], 4); return v > 2 ? 1 : int(v); }
inline int lives(int player) { return int(mem_read(LIVES[player], 1)); }
inline int ammo(int player) { return int(mem_read(AMMO[player], 1)); }
inline int credits() { return int(mem_read(CREDITS, 1)); }
inline bool anyone_playing() { return playing(0) || playing(1); }
/* A stage with its FILE screen before it (the green picture with the stage's name): in a game
 * that screen begins in state 3 and goes on into 4, so a wide picture that stretched it from 4
 * on showed it 4:3 with black bars for its first third of a second. (The attract goes through 3
 * too, with nobody playing, for a scene of its demonstration: that one is left as it was) */
inline bool stage_with_file() { return in_stage() || (state() == 3 && anyone_playing()); }
/* The FILE screen's end and the stage's first frames (states 5 and 6): the game flashes the
 * screen white there as for a shot (the gun loaded), then shows a frame or two of one colour or
 * of the sky alone before the scene's first 3D list (SdlFront::show, SHOT FLASH) */
inline bool stage_begins() { const uint32_t s = state(); return s == 5 || s == 6; }
/* A coin and start do something: while someone plays (to join or continue) and in the attract,
 * but not while the cabinet boots (0), nor on the GAME OVER screen (10) and the blank after it
 * (0 again, some five seconds), where both go unnoticed and are lost */
inline bool takes_credits()
{
  if (anyone_playing()) return true;
  const uint32_t s = state();
  return s != 0 && s != 10;
}

}  // namespace vc2
