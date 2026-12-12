/* DEBUG (the PC menu; vcop2_headless --debug-jump): a game that starts further on in a stage, to
 * reach a scene without playing up to it (to look at it, or to take an F9 snapshot of a bug).
 *
 * Each stage (0x502010) is cut in three areas (0x502014), and each area in waves of enemies
 * (0x502018), its list at 0xb9208[stage][route][area]: 8 bytes a wave, the time of the camera's
 * ride (0x5060c8) it starts at and its enemies; -1 ends the list. The enemies of the wave on are
 * in 30 slots of 28 bytes at 0x502800 (+4: 1 while it lives, +8: its object of the ten at
 * [0x500800], -1 none yet). The camera stops where the wave is fought, and once no slot lives
 * the game moves it on to the next wave's time (0x65c8), or to the next area's.
 *
 * The jump: the stage is picked at the stage select, then up to the wave asked for, each wave's
 * enemies are taken away as soon as they come out (as the game itself takes one away, 0x26f58:
 * the slot dead, its object gone), and the lives held, so the game rides on by itself, its own
 * code doing the rest (the stretches of scenery, the props, the area changes). At the wave asked
 * for it is left alone: the wave comes out as in a game played up to it.
 *
 * The stage select's FILE 1, 2 and 3 (BEGINNER, MEDIUM, EXPERT) are the stages 0, 2 and 1 of the
 * program's tables.
 *
 * INVINCIBLE (optional): the lives each player has when the stage begins are put back whenever
 * one is lost, until the game is over.
 *
 * The route (0x5060ec) is the game's own: no sign is shot where the stage forks, so it goes the
 * first way. The waves counted are those of route 0. */
#pragma once
#include <cstdint>

struct Model2Board;

namespace debug_jump {

constexpr int STAGES = 3, AREAS = 3;

struct Point
{
  int stage = 0, area = 0, wave = 0;   /* from 0; stage: FILE 1, 2, 3 of the stage select */
};

/* the waves of an area (route 0) as the program's tables have them; 0: no such area */
int waves(int stage, int area);

/* A game to that point. credits: put in a coin and press start too (vcop2_headless; the window's
 * PLAY does it there). invincible: INVINCIBLE, the players' lives kept until the game is over */
void start(const Point &p, bool credits, bool invincible);
/* on its way: from start() until the wave comes out, or until it gives up */
bool busy();
/* on its way or INVINCIBLE: this game is not the player's own (RECORDS does not count it) */
bool on();
/* tests (vcop2_headless --wave-time N): on the way, each wave is played: N frames after it began,
 * its enemies are hit as by shots until it ends: the camera turns to them as in a game */
extern int wave_time;
/* the machine reset (QUIT TO MAIN MENU): nothing more to do, INVINCIBLE over too */
void cancel();
/* every frame, after the inputs (Machine::script): the stage select's shot, the waves taken away */
void frame(Model2Board &b);

}  // namespace debug_jump
