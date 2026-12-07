// RECORDS (src/runtime/stats.cpp) from made-up game frames: what counts as a
// new game, a continue, a stage cleared and the game finished, and which
// achievements each unlocks. No ROM, no files.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "stats.h"


static int g_failed = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAILED line %d: %s\n", __LINE__, #cond);            \
            g_failed++;                                                 \
        }                                                               \
    } while (0)

static StatsInput g_in;
static void frames(int n) {
    for (int i = 0; i < n; i++) stats_tick(g_in);
}

static bool unlocked(const char* key) {
    StatsView v = stats_view();
    const auto& t = achievement_table();
    for (size_t i = 0; i < t.size(); i++)
        if (!strcmp(t[i].key, key)) return v.unlocked[i] != 0;
    printf("no achievement %s\n", key);
    g_failed++;
    return false;
}

// A stage from its FILE screen to its STAGE_CLEAR (state 0x0b), then its results and the stage select
static void play_stage(int program_stage, int shots, int hits, int civilians, int lives_lost, int route = 0) {
    g_in.stage = program_stage;
    g_in.state = 2, frames(5);                     // the stage select
    g_in.state = 4, frames(5);                     // the FILE screen
    g_in.state = 8;
    g_in.stage_shots = g_in.stage_hits = g_in.stage_civilians = 0;
    g_in.route = 0;
    for (int i = 0; i < shots; i++) {
        g_in.stage_shots++, g_in.game_shots++;
        if (i < hits) g_in.stage_hits++, g_in.game_hits++, g_in.game_kills++;
        if (i < civilians) g_in.stage_civilians++, g_in.game_civilians++;
        if (i == shots / 2) g_in.route = route;
        if (i < lives_lost) g_in.lives--;
        frames(1);
    }
    g_in.state = 0x0b, frames(60);
    g_in.state = 0x0c, frames(60);
    g_in.stage_shots = g_in.stage_hits = g_in.stage_civilians = 0;   // (back to 0 at the stage select)
}

static void new_game(bool debug = false, bool two_players = false) {
    g_in = StatsInput{};
    g_in.state = 1, frames(10);                    // the attract, nobody playing
    g_in.debug = debug;
    g_in.status[0] = 1, g_in.status[1] = two_players ? 1 : 0;
    g_in.lives = 4;
    frames(1);
}

static void game_over() {
    g_in.status[0] = g_in.status[1] = 0;
    g_in.state = 10, frames(30);
    g_in.debug = false;
}

int main() {
    stats_test_begin();
    frames(1);   // (the first frame only reads the game)

    // Game 1: FILE 1 by its second route, untouched and clean at 85 %; FILE 2 with a life lost and a
    // civilian; a continue; FILE 3 and the final stage
    new_game();
    CHECK(stats_view().stats.games == 1);
    play_stage(0, 20, 17, 0, 0, 1);
    Stats s = stats_view().stats;
    CHECK(s.stage[0].clears == 1 && s.stage[0].best_accuracy == 850);
    CHECK(s.untouched_stages == 1 && s.clean_stages == 1 && s.other_route[0] == 1 && s.coop_stages == 0);
    CHECK(unlocked("first_takedown") && unlocked("file1") && unlocked("untouchable") && unlocked("protect_and_serve"));
    CHECK(unlocked("sharpshooter") && !unlocked("dead_eye") && !unlocked("other_road"));
    CHECK(achievement_progress(s, 13) == 1);   // THE OTHER ROAD: 1 of 2
    CHECK(s.kills == 17 && s.shots == 20 && s.hits == 17);

    play_stage(2, 10, 5, 1, 1);   // FILE 2 (the program's stage 2)
    s = stats_view().stats;
    CHECK(s.stage[1].clears == 1 && s.stage[1].best_accuracy == 500 && s.lives_lost == 1);
    CHECK(s.untouched_stages == 1 && s.clean_stages == 1 && s.civilians == 1 && unlocked("file2"));

    g_in.status[0] = 2, g_in.state = 9, frames(20);   // CONTINUE?, then a credit
    g_in.status[0] = 1, g_in.lives = 4, frames(1);
    s = stats_view().stats;
    CHECK(s.continues == 1 && s.games == 1);

    play_stage(1, 10, 10, 0, 0);   // FILE 3 (the program's stage 1) at 100 %
    CHECK(unlocked("file3") && unlocked("dead_eye"));
    play_stage(3, 10, 0, 0, 0);    // the final stage: no hits counted there
    s = stats_view().stats;
    CHECK(s.games_finished == 1 && s.stage[3].clears == 1 && s.stage[3].best_accuracy == -1);
    CHECK(unlocked("finish") && !unlocked("one_credit") && !unlocked("clean_record"));
    game_over();

    // Game 2, with DEBUG: nothing counts
    new_game(true);
    play_stage(0, 30, 30, 0, 0, 1);
    play_stage(2, 10, 10, 0, 0, 1);
    game_over();
    s = stats_view().stats;
    CHECK(s.games == 1 && s.kills == 32 && s.stage[0].clears == 1 && s.other_route[1] == 0);

    // Game 3: two players, one credit, no civilian, FILE 2's second route, 300,000 points
    new_game(false, true);
    play_stage(0, 10, 10, 0, 0);
    play_stage(2, 10, 10, 0, 0, 1);
    play_stage(1, 10, 10, 0, 0);
    g_in.score = 300000;
    play_stage(3, 10, 0, 0, 0);
    game_over();
    s = stats_view().stats;
    CHECK(s.games == 2 && s.games_finished == 2 && s.one_credit_finishes == 1 && s.clean_finishes == 1);
    CHECK(s.coop_stages == 4 && s.best_score == 300000 && s.other_route[1] == 1);
    CHECK(unlocked("one_credit") && unlocked("clean_record") && unlocked("partners") && unlocked("other_road"));
    CHECK(unlocked("high_score") && unlocked("top_cop") && !unlocked("beat_cop") && !unlocked("justice_shot"));

    // Player 1 out before a stage is cleared: a game over, not a stage
    new_game();
    g_in.stage = 0, g_in.state = 4, frames(5);
    g_in.state = 8, frames(5);
    g_in.status[0] = 0, g_in.state = 0x0b, frames(5);   // (player 2's clear, say)
    CHECK(stats_view().stats.stage[0].clears == 2);
    game_over();

    // The toast's queue: every achievement unlocked so far, once
    std::vector<int> fresh = stats_take_new_achievements();
    CHECK(fresh.size() == 15);
    CHECK(stats_take_new_achievements().empty());

    if (g_failed) {
        printf("%d checks failed\n", g_failed);
        return 1;
    }
    printf("stats: all checks passed\n");
    return 0;
}
