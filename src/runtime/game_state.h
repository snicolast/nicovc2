/* What the port reads of Virtua Cop 2's own state, in its work RAM. The addresses were found by
 * watching the game run; this is the one place that knows them. */
#pragma once
#include <cstdint>

uint32_t mem_read(uint32_t a, int bytes);   /* the host's (i960_rt.h) */
void mem_write(uint32_t a, uint32_t v, int bytes);   /* the host's (i960_rt.h) */

namespace vc2 {

constexpr uint32_t STATE = 0x500038;                         /* low byte: the game's state, below */
/* the stage: 0 FILE 1, 1 FILE 3, 2 FILE 2, 3 the final stage; 4 the title and 5 the attract's
 * demonstration, 6 the ending (the staff roll and the players' rank, after the final stage) */
constexpr uint32_t STAGE = 0x502010;
constexpr uint32_t ENDING = 6;
constexpr uint32_t PLAYING[2] = {0x502088, 0x50208c};        /* player 1, player 2: 0 not playing, 1 playing, 2 CONTINUE? */
constexpr uint32_t P1_LIVES = 0x502090;                      /* a byte (tests: --hold 0x502090 4) */
constexpr uint32_t LIVES[2] = {0x502090, 0x502094};          /* bytes: lives left, player 1 and 2 */
/* bytes: the bullets in player 1's and 2's gun (DemulShooter's Game_Model2Vcop2.cs; GUN OUTPUTS) */
constexpr uint32_t AMMO[2] = {0x507260, 0x507264};
constexpr uint32_t CREDITS = 0x5d05c0;                       /* a byte: the credits (one taken at a start) */
/* the gun's raw x the game takes for player 1's / 2's sight, before it clamps it to the
 * calibrated range (game_hooks.h rt_gun_x) */
constexpr uint32_t GUN_X[2] = {0x507214, 0x50721c};

/* The counters of the game's results screens (SCENE after each area, STAGE after each stage; their
 * tables at 0x38140-0x38760 of the program read them). Each is six words: the scene's player 1 and
 * player 2, the stage's player 1 and player 2, the game's player 1 and player 2. A new game sets
 * them to 0 (0x37964 player 1, 0x37a24 player 2), a CONTINUE keeps them; the stage's go back to 0
 * when the stage select comes up after its results. RECORDS (stats.h) reads them */
constexpr uint32_t GANGSTERS = 0x50a234;                     /* criminals taken down */
constexpr uint32_t CIVILIANS = 0x50a24c;                     /* civilians shot */
constexpr uint32_t HITS = 0x50a27c;                          /* hits on criminals (a JUSTICE SHOT too) */
constexpr uint32_t SHOTS = 0x50a294;                         /* shots fired (not the reloads, nor the clicks of an empty gun) */
enum : uint32_t { OF_SCENE = 0, OF_STAGE = 8, OF_GAME = 0x10 };
inline int count(uint32_t kind, uint32_t of, int player) { return int(mem_read(kind + of + 4 * uint32_t(player), 4)); }
/* The game's JUSTICE SHOTS (a criminal's weapon shot out of his hand: hit kind 8 at 0x37d5c) and
 * 3 POINT SHOTS (the third hit in a row on the same criminal, 0x2884c), each player's in this game */
constexpr uint32_t JUSTICE[2] = {0x50a274, 0x50a278};
constexpr uint32_t THREE_POINT[2] = {0x50a26c, 0x50a270};
constexpr uint32_t SCORE[2] = {0x50a734, 0x50a738};
/* The stage's route: 0 the first, 1 the other one (a sign shot where FILE 1 and FILE 2 fork) */
constexpr uint32_t ROUTE = 0x5060ec;
/* A stage cleared: its last enemy down, the state goes to STAGE_CLEAR for a second, then to the
 * stage's results (0x0c) and the stage select (after the final stage: 0x0e, 0x0f and the ending) */
constexpr uint32_t STAGE_CLEAR = 0x0b;

/* The cabinet's country (test menu GAME ASSIGNMENTS > COUNTRY: 0 USA, 1 JPN, 2 EXP), a byte of the
 * battery RAM; the ROM's default is JPN. The settings' load at power-on (0x2160) copies it to the
 * word COUNTRY, and every text the game shows in two languages reads that copy: Japanese when it is
 * 1, English otherwise. The power-on screens read it too (JPN: the "ONLY IN JAPAN" warning, USA: a
 * screen of its own) */
constexpr uint32_t COUNTRY_SETTING = 0x1d0001b;
constexpr uint32_t COUNTRY = 0x502100;
enum : uint32_t { USA = 0, JPN = 1, EXP = 2 };

/* 0 booting, 1 the attract, 2 the stage select, 3 and the start of 4 the stage's FILE screen,
 * 4-8 a stage. A game also goes through 0 and 1 for a few frames on its way to a stage */
inline uint32_t state() { return mem_read(STATE, 4) & 0xff; }
inline bool in_attract() { return state() <= 1; }
/* The ending after the final stage: the game clears the players (nobody plays) and goes through
 * states 0 and 1 and on, as the attract does, to show the staff roll and each player's rank */
inline bool in_ending() { return mem_read(STAGE, 4) == ENDING; }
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

/* LANGUAGE (settings.ini "language"): -1 as the cabinet is set, 0 English, 1 Japanese */
inline int text_language = -1;
inline bool text_language_forced = false;   /* --language: the settings do not change it */

/* Each frame: the texts' copy of the country as LANGUAGE asks. Not while the cabinet boots, so
 * the power-on screens and their timing stay the cabinet's own, nor in the battery RAM, so the
 * test menu and vcop2.nv keep the cabinet's setting. English on a Japanese cabinet = EXP, the
 * export version's texts (USA's would also show its own power-on screen) */
inline void apply_language()
{
  if (text_language < 0 || state() == 0) return;
  const uint32_t own = mem_read(COUNTRY_SETTING, 1);
  const uint32_t want = text_language == 1 ? JPN : own == JPN ? EXP : own;
  if (mem_read(COUNTRY, 4) != want) mem_write(COUNTRY, want, 4);
}

}  // namespace vc2
