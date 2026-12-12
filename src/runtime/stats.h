// Records and achievements: what the player has done over all games, saved in
// save/stats.ini, and local achievements (save/achievements.ini) announced
// with a toast and listed in the RECORDS screen of the main menu. The same
// system as Lost World's, Star Wars Trilogy's and Sega Rally 2's.
//
// Everything is read from the game's own counters, those of its results
// screens (game_state.h: GANGSTERS, CIVILIANS, HITS, SHOTS, the JUSTICE and
// 3 POINT SHOTS, the score), its state byte and the players' lives, at every
// game frame. Only player 1 counts, as in the other games; player 2 only
// for PARTNERS (a stage cleared with two players).
//
// The game, the menu and the RECORDS screen all run on the game's thread;
// the files are written by the disk writer's (disk_writer.h).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// FILE 1, FILE 2, FILE 3 (the stage select's names) and the final stage
constexpr int STAT_STAGES = 4;

struct Stats {
    // Totals
    int64_t games = 0, games_finished = 0, play_frames = 0;
    int64_t shots = 0, hits = 0, kills = 0, civilians = 0, justice = 0, three_point = 0;
    int64_t lives_lost = 0, continues = 0;
    // Per stage (0 = FILE 1, 3 = the final stage)
    struct Stage {
        int clears = 0;
        int best_accuracy = -1;   // per mille, -1 none yet (the final stage counts no hits: always -1)
        int best_frames = 0;      // 0 none yet
        bool operator==(const Stage&) const = default;
    } stage[STAT_STAGES];
    int best_score = 0;
    // For the achievements
    int untouched_stages = 0;      // stages cleared without losing a life
    int clean_stages = 0;          // stages cleared without shooting a civilian
    int coop_stages = 0;           // stages cleared with player 2 playing too
    int one_credit_finishes = 0;   // the game finished without continuing
    int clean_finishes = 0;        // the game finished without shooting a civilian
    int other_route[2] = {};       // FILE 1 and FILE 2 cleared on their second route
    bool operator==(const Stats&) const = default;
};

// Achievement table (stats.cpp): progress is read from Stats
struct AchievementInfo {
    const char* key;          // in save/achievements.ini
    const wchar_t* name;
    const wchar_t* text;      // what it asks
    int64_t goal;             // progress needed (1 for yes / no ones)
    int64_t (*progress)(const Stats&);   // what it counts
};
const std::vector<AchievementInfo>& achievement_table();
int64_t achievement_progress(const Stats& s, int index);   // capped at the goal
extern const wchar_t* const STAT_STAGE_NAMES[STAT_STAGES];
constexpr double STAT_FRAME_HZ = 57.52;   // the board's frames a second (Model2Board::FRAME_HZ)

// A normal launch (the window with its menu): tracking on, the files in
// `base` + save/ loaded (tests and runs without the menu leave it off)
void stats_init(const std::string& base);
bool stats_on();
struct StatsView {
    Stats stats;
    std::vector<int64_t> unlocked;  // per achievement: unix time, 0 locked
};
StatsView stats_view();
std::vector<int> stats_take_new_achievements();   // unlocked since the last call, for the toast
void stats_save();                  // at exit (it also saves by itself after every change)

// Every game frame (machine.cpp reads the game into a StatsInput; the tests make them up)
struct StatsInput {
    int state = 0, stage = 0;                // vc2::state(), vc2::STAGE
    int status[2] = {0, 0};                  // vc2::status: 0 out, 1 playing, 2 CONTINUE?
    int lives = 0;                           // player 1's
    int game_kills = 0, game_shots = 0, game_hits = 0, game_civilians = 0, justice = 0, three_point = 0, score = 0;
    int stage_shots = 0, stage_hits = 0, stage_civilians = 0;
    int route = 0;
    bool debug = false;                      // DEBUG's jump or INVINCIBLE
};
void stats_tick(const StatsInput& in);
void stats_test_begin();                     // tracking on, nothing loaded nor saved (tests)
constexpr int STAT_STATE_CLEAR = 0x0b;       // vc2::STAGE_CLEAR (game_state.h): a stage cleared
