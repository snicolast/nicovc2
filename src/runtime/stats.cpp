// Records and achievements (stats.h).
//
// The game's results screens show, after each area (SCENE) and each stage
// (STAGE), the criminals taken down (GANGSTERS), the CIVILIANS shot, the
// SCORE, the ACCURACY and its HITS and SHOTS. Their counters (game_state.h)
// come per scene, per stage and per game; the game's are read at every frame
// and what they went up by is added to the totals. A new game puts them back
// to 0 and a CONTINUE keeps them, so a fall is a new game, never counted as
// less. ACCURACY is the game's own: HITS * 100 / SHOTS, the reloads and the
// clicks of an empty gun not being shots.
//
// A stage is cleared when the state byte goes to STAGE_CLEAR (it does so only
// there, the final stage too); the final stage cleared is the game finished.
// Player 1 starting from nobody playing is a new game, and from the CONTINUE?
// count a continue. A game with DEBUG's jump or INVINCIBLE counts nothing.
#include "stats.h"

#include "achievements_csv.h"
#include "disk_writer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/stat.h>
#endif

const wchar_t* const STAT_STAGE_NAMES[STAT_STAGES] = {L"FILE 1", L"FILE 2", L"FILE 3", L"FINAL STAGE"};

namespace {

constexpr int STATE_STAGE_FIRST = 4;   // the FILE screen: a stage begins (game_state.h)
constexpr double SAVE_EVERY_SECONDS = 300;   // the running counters alone (time, shots)

int64_t frames_of(double seconds) { return int64_t(seconds * STAT_FRAME_HZ); }

// The program's stage index (0 FILE 1, 1 FILE 3, 2 FILE 2, 3 the final stage) as the stats' (stats.h)
int stat_stage(int program_stage) {
    static const int ORDER[4] = {0, 2, 1, 3};
    return program_stage >= 0 && program_stage < 4 ? ORDER[program_stage] : -1;
}

// What each achievement counts, read from the totals (one function per
// achievement, so checking them at every frame is a call, not a search)
int64_t kills(const Stats& s) { return s.kills; }
int64_t shots(const Stats& s) { return s.shots; }
int64_t justice(const Stats& s) { return s.justice; }
int64_t three_point(const Stats& s) { return s.three_point; }
int64_t play_frames(const Stats& s) { return s.play_frames; }
template <int N> int64_t stage_clears(const Stats& s) { return s.stage[N].clears; }
int64_t games_finished(const Stats& s) { return s.games_finished; }
int64_t one_credit(const Stats& s) { return s.one_credit_finishes; }
int64_t other_routes(const Stats& s) { return (s.other_route[0] > 0) + (s.other_route[1] > 0); }
int64_t untouched(const Stats& s) { return s.untouched_stages; }
int64_t clean_stages(const Stats& s) { return s.clean_stages; }
int64_t clean_finishes(const Stats& s) { return s.clean_finishes; }
template <int PER_MILLE> int64_t file_accuracy(const Stats& s) {   // 1 once FILE 1, 2 or 3 was cleared that well
    for (int i = 0; i < 3; i++)
        if (s.stage[i].best_accuracy >= PER_MILLE) return 1;
    return 0;
}
int64_t coop(const Stats& s) { return s.coop_stages; }
int64_t best_score(const Stats& s) { return s.best_score; }

const std::vector<AchievementInfo> TABLE = {
    {"first_takedown", L"FIRST TAKEDOWN", L"Take down your first criminal", 1, kills},
    {"beat_cop", L"BEAT COP", L"Take down 100 criminals", 100, kills},
    {"supercop", L"SUPERCOP", L"Take down 1,000 criminals", 1000, kills},
    {"trigger_happy", L"TRIGGER HAPPY", L"Fire 10,000 shots", 10000, shots},
    {"justice_shot", L"JUSTICE SHOT", L"Make a JUSTICE SHOT (shoot the weapon out of a criminal's hand)", 1, justice},
    {"peacekeeper", L"PEACEKEEPER", L"Make 100 JUSTICE SHOTS", 100, justice},
    {"triple_tap", L"TRIPLE TAP", L"Get a 3 POINT SHOT (hit the same criminal three times in a row)", 1, three_point},
    {"veteran", L"VETERAN", L"Play for 5 hours", frames_of(5 * 3600), play_frames},
    {"file1", L"FILE 1 CLOSED", L"Clear FILE 1", 1, stage_clears<0>},
    {"file2", L"FILE 2 CLOSED", L"Clear FILE 2", 1, stage_clears<1>},
    {"file3", L"FILE 3 CLOSED", L"Clear FILE 3", 1, stage_clears<2>},
    {"finish", L"CASE CLOSED", L"Finish the game", 1, games_finished},
    {"one_credit", L"ONE CREDIT WONDER", L"Finish the game without continuing", 1, one_credit},
    {"other_road", L"THE OTHER ROAD", L"Clear FILE 1 and FILE 2 on their second route", 2, other_routes},
    {"untouchable", L"UNTOUCHABLE", L"Clear a stage without losing a life", 1, untouched},
    {"protect_and_serve", L"PROTECT AND SERVE", L"Clear a stage without shooting a civilian", 1, clean_stages},
    {"clean_record", L"CLEAN RECORD", L"Finish the game without shooting a civilian", 1, clean_finishes},
    {"sharpshooter", L"SHARPSHOOTER", L"Clear FILE 1, 2 or 3 with an ACCURACY of 80% or more", 1, file_accuracy<800>},
    {"dead_eye", L"DEAD EYE", L"Clear FILE 1, 2 or 3 with an ACCURACY of 90% or more", 1, file_accuracy<900>},
    {"partners", L"PARTNERS", L"Clear a stage with two players", 1, coop},
    {"high_score", L"HIGH SCORE", L"Score 150,000 points in one game", 150000, best_score},
    {"top_cop", L"TOP COP", L"Score 300,000 points in one game", 300000, best_score},
};

// ---- Files: "key = value" lines ----

struct Ini {
    std::vector<std::pair<std::string, int64_t>> rows;
    void put(const std::string& k, int64_t v) { rows.push_back({k, v}); }
    std::string text() const {
        std::string t;
        for (auto& [k, v] : rows) t += k + " = " + std::to_string(v) + "\n";
        return t;
    }
    static Ini load(const std::string& path) {
        Ini ini;
        if (FILE* f = fopen(path.c_str(), "r")) {
            char line[256], key[128];
            long long v;
            while (fgets(line, sizeof(line), f))
                if (sscanf(line, " %127[^= ] = %lld", key, &v) == 2) ini.put(key, v);
            fclose(f);
        }
        return ini;
    }
};

// Every field of Stats under its name in save/stats.ini
template <class F>
void each_field(Stats& s, F&& f) {
    f("games", s.games), f("games_finished", s.games_finished), f("play_frames", s.play_frames);
    f("shots", s.shots), f("hits", s.hits), f("kills", s.kills), f("civilians", s.civilians);
    f("justice_shots", s.justice), f("three_point_shots", s.three_point);
    f("lives_lost", s.lives_lost), f("continues", s.continues);
    static const char* const KEYS[STAT_STAGES] = {"file1", "file2", "file3", "final"};
    for (int i = 0; i < STAT_STAGES; i++) {
        std::string p = std::string(KEYS[i]) + "_";
        Stats::Stage& st = s.stage[i];
        f(p + "clears", st.clears), f(p + "best_accuracy", st.best_accuracy), f(p + "best_frames", st.best_frames);
    }
    f("best_score", s.best_score);
    f("untouched_stages", s.untouched_stages), f("clean_stages", s.clean_stages), f("coop_stages", s.coop_stages);
    f("one_credit_finishes", s.one_credit_finishes), f("clean_finishes", s.clean_finishes);
    f("file1_other_route", s.other_route[0]), f("file2_other_route", s.other_route[1]);
}

void make_dir(const std::string& path) {
#ifdef _WIN32
    CreateDirectoryA(path.c_str(), nullptr);
#else
    mkdir(path.c_str(), 0755);
#endif
}

// ---- save/achievements.json: the table with the progress and unlock times ----
// Written for the launcher (NicoLauncher), which shows them on the game's page
// without knowing this game's table; the format is in its docs/manifest.md.
// Nothing reads it back: save/achievements.ini stays the game's own record.
// The same list goes to achievements/achievements.csv (achievements_csv.h).

void json_string(std::string& out, const wchar_t* w) {
    out += '"';
    for (; *w; w++) {
        uint32_t c = uint32_t(*w);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += char(c);
        } else if (c < 0x20) {
            char b[8];
            snprintf(b, sizeof b, "\\u%04x", unsigned(c));
            out += b;
        } else if (c < 0x80) {
            out += char(c);
        } else if (c < 0x800) {
            out += char(0xC0 | (c >> 6));
            out += char(0x80 | (c & 0x3F));
        } else {
            out += char(0xE0 | ((c >> 12) & 0x0F));
            out += char(0x80 | ((c >> 6) & 0x3F));
            out += char(0x80 | (c & 0x3F));
        }
    }
    out += '"';
}

void write_achievements_json(const std::string& base, const Stats& s, const std::vector<int64_t>& unlocked) {
    std::string out = "{\n  \"schema\": 1,\n  \"achievements\": [\n";
    std::vector<CsvAchievement> csv;
    for (size_t i = 0; i < TABLE.size(); i++) {
        const AchievementInfo& a = TABLE[i];
        int64_t p = std::clamp<int64_t>(a.progress(s), 0, a.goal);
        int64_t when = i < unlocked.size() ? unlocked[i] : 0;
        if (when) p = a.goal;
        csv.push_back({a.key, a.name, a.text, a.goal, p, when});
        out += "    {\"id\": \"" + std::string(a.key) + "\", \"name\": ";
        json_string(out, a.name);
        out += ", \"description\": ";
        json_string(out, a.text);
        out += ", \"goal\": " + std::to_string(a.goal) + ", \"progress\": " + std::to_string(p);
        if (std::string(a.key) == "veteran") {   // play time, counted in frames
            int minutes = int(double(p) / STAT_FRAME_HZ / 60);
            char b[48];
            snprintf(b, sizeof b, "%dh %02dm / %dh", minutes / 60, minutes % 60, int(double(a.goal) / STAT_FRAME_HZ / 3600 + 0.5));
            out += std::string(", \"progress_text\": \"") + b + "\"";
        }
        out += ", \"unlocked\": " + std::to_string(when) + "}";
        out += i + 1 < TABLE.size() ? ",\n" : "\n";
    }
    out += "  ]\n}\n";
    disk_replace(base + "save/achievements.json", std::move(out));
    write_achievements_csv(csv, base);
}

// The game's counters of this game (they only go up in a game)
struct Counters {
    int kills = 0, shots = 0, hits = 0, civilians = 0, justice = 0, three_point = 0;
    static Counters of(const StatsInput& in) {
        return {in.game_kills, in.game_shots, in.game_hits, in.game_civilians, in.justice, in.three_point};
    }
};

struct Tracker {
    bool on = false, files = false;   // files: loaded from and saved to `base`
    std::string base;
    std::mutex mutex;   // everything below
    Stats stats;
    std::vector<int64_t> unlocked;
    std::vector<int> fresh;   // unlocked, not yet announced

    uint64_t frame = 0;
    bool rebase = true;          // read the game again without counting the jump
    int status = 0, state = 0;   // player 1's status and the state byte seen last
    Counters last;
    int lives = 0;
    // The game and stage on
    bool in_game = false, tainted = false;   // tainted: DEBUG's jump or INVINCIBLE this game
    int game_continues = 0;
    int stage_lives_lost = 0;
    uint64_t stage_from = 0;
    uint64_t saved_at = 0;
    bool dirty = false;    // a record, a count or an achievement changed: saved at once
    bool played = false;   // only the running counters went up (time, shots, hits): saved every few minutes

    std::string path(const char* name) const { return base + "save/" + name; }

    void load() {
        Ini ini = Ini::load(path("stats.ini"));
        each_field(stats, [&](const std::string& k, auto& field) {
            for (auto& [key, v] : ini.rows)
                if (key == k) field = decltype(+field)(v);
        });
        unlocked.assign(TABLE.size(), 0);
        Ini a = Ini::load(path("achievements.ini"));
        for (size_t i = 0; i < TABLE.size(); i++)
            for (auto& [key, v] : a.rows)
                if (key == TABLE[i].key) unlocked[i] = v;
    }

    void save() {
        saved_at = frame;
        dirty = played = false;
        if (!files) return;
        Ini ini;
        each_field(stats, [&](const std::string& k, auto& field) { ini.put(k, int64_t(field)); });
        Ini a;
        for (size_t i = 0; i < TABLE.size(); i++)
            if (unlocked[i]) a.put(TABLE[i].key, unlocked[i]);
        disk_replace(path("stats.ini"), ini.text());
        disk_replace(path("achievements.ini"), a.text());
        write_achievements_json(base, stats, unlocked);
    }

    // With the mutex held
    void check_achievements() {
        for (size_t i = 0; i < TABLE.size(); i++)
            if (!unlocked[i] && TABLE[i].progress(stats) >= TABLE[i].goal) {
                unlocked[i] = int64_t(time(nullptr));
                fresh.push_back(int(i));
                dirty = true;
                printf("[achievements] unlocked: %ls\n", TABLE[i].name);
            }
    }

    bool counts() const { return in_game && !tainted; }

    void clear_stage(const StatsInput& in) {
        int s = stat_stage(in.stage);
        if (s < 0 || !counts()) return;
        Stats::Stage& st = stats.stage[s];
        st.clears++;
        int frames = int(frame - stage_from);
        if (st.best_frames == 0 || frames < st.best_frames) st.best_frames = frames;
        if (s < 3 && in.stage_shots > 0)   // (the final stage counts no hits)
            st.best_accuracy = std::max(st.best_accuracy, int(std::min<int64_t>(1000, int64_t(in.stage_hits) * 1000 / in.stage_shots)));
        if (stage_lives_lost == 0) stats.untouched_stages++;
        if (in.stage_civilians == 0) stats.clean_stages++;
        if (in.status[1] == 1) stats.coop_stages++;
        if (s < 2 && in.route == 1) stats.other_route[s]++;
        dirty = true;
        printf("[achievements] %ls cleared in %.1f s, hits %d/%d, civilians %d, lives lost %d%s\n", STAT_STAGE_NAMES[s],
               frames / STAT_FRAME_HZ, in.stage_hits, in.stage_shots, in.stage_civilians, stage_lives_lost,
               in.route == 1 ? ", second route" : "");
        if (s == 3) {   // the final stage: the game finished
            stats.games_finished++;
            if (game_continues == 0) stats.one_credit_finishes++;
            if (in.game_civilians == 0) stats.clean_finishes++;
            in_game = false;
        }
    }

    void tick(const StatsInput& in) {
        frame++;
        const int st = in.status[0];
        const Counters now = Counters::of(in);
        std::lock_guard<std::mutex> lock(mutex);
        if (rebase) {   // nothing counted across the jump
            rebase = false;
            status = st, state = in.state, last = now, lives = in.lives;
            return;
        }
        const int was_status = status, was_state = state;
        status = st, state = in.state;
        if (was_status != 1 && st == 1) {
            if (was_status == 2 && in_game) {   // back from the CONTINUE? count
                game_continues++;
                if (!tainted) stats.continues++, dirty = true;
            } else {   // a new game
                in_game = true;
                tainted = in.debug;
                game_continues = 0;
                stage_lives_lost = 0;
                stage_from = frame;
                if (!tainted) stats.games++, dirty = true;
            }
            lives = in.lives;
        }
        if (in_game && st == 0) in_game = false;   // the game is over (or the machine was reset)
        tainted = tainted || in.debug;
        if (counts()) {
            // The counters only go up during a game; a fall is a new game starting from zero
            auto add = [](int got, int before) { return int64_t(got >= before ? got - before : got); };
            stats.kills += add(now.kills, last.kills);
            stats.shots += add(now.shots, last.shots);
            stats.hits += add(now.hits, last.hits);
            stats.civilians += add(now.civilians, last.civilians);
            stats.justice += add(now.justice, last.justice);
            stats.three_point += add(now.three_point, last.three_point);
            if (in.score > stats.best_score) stats.best_score = in.score, played = true;
            if (st == 1) {
                stats.play_frames++;
                played = true;
                if (in.lives < lives && in.state >= STATE_STAGE_FIRST) {
                    stats.lives_lost += lives - in.lives;
                    stage_lives_lost += lives - in.lives;
                    dirty = true;
                }
            }
        }
        if (in_game && in.state == STATE_STAGE_FIRST && was_state < STATE_STAGE_FIRST) {   // a stage's FILE screen: it begins
            stage_from = frame;
            stage_lives_lost = 0;
        }
        if (in.state == STAT_STATE_CLEAR && was_state != STAT_STATE_CLEAR && st == 1) clear_stage(in);
        last = now, lives = in.lives;
        check_achievements();
        // The files go out from the disk writer's thread: the game's only builds their text
        if (dirty || (played && frame - saved_at > uint64_t(frames_of(SAVE_EVERY_SECONDS)))) save();
    }
};

Tracker g;

}  // namespace

const std::vector<AchievementInfo>& achievement_table() { return TABLE; }

int64_t achievement_progress(const Stats& s, int index) {
    const AchievementInfo& a = TABLE[size_t(index)];
    return std::clamp<int64_t>(a.progress(s), 0, a.goal);
}

void stats_init(const std::string& base) {
    std::lock_guard<std::mutex> lock(g.mutex);
    g.base = base;
    make_dir(base + "save");
    g.load();
    g.files = true;
    write_achievements_json(base, g.stats, g.unlocked);   // for the launcher, from the first launch of a new build
    g.on = true;
    g.rebase = true;
}

bool stats_on() { return g.on; }

void stats_test_begin() {
    std::lock_guard<std::mutex> lock(g.mutex);
    g.unlocked.assign(TABLE.size(), 0);
    g.on = true;
    g.rebase = true;
}

void stats_save() {
    if (g.on) {
        std::lock_guard<std::mutex> lock(g.mutex);
        g.save();
    }
    disk_flush();
}

StatsView stats_view() {
    std::lock_guard<std::mutex> lock(g.mutex);
    StatsView v{g.stats, g.unlocked};
    if (v.unlocked.size() != TABLE.size()) v.unlocked.assign(TABLE.size(), 0);
    return v;
}

std::vector<int> stats_take_new_achievements() {
    std::lock_guard<std::mutex> lock(g.mutex);
    std::vector<int> r;
    r.swap(g.fresh);
    return r;
}

void stats_tick(const StatsInput& in) {
    if (g.on) g.tick(in);
}
