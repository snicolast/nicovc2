/* DEBUG: a game started at a later wave of a stage (debug_jump.h) */
#include "debug_jump.h"
#include "game_state.h"
#include "model2_board.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

void mem_write(uint32_t a, uint32_t v, int bytes);   /* the host's (memory.h) */

namespace debug_jump {

namespace {

constexpr uint32_t STAGE = 0x502010, AREA = 0x502014, WAVE = 0x502018, TIME = 0x5060c8;
constexpr uint32_t WAVE_LISTS = 0xb9208;               /* [stage][route][area]: 8 bytes a wave, -1 ends */
constexpr uint32_t SLOTS = 0x502800, ENEMIES = 0x500800;
constexpr int SLOT_COUNT = 30, SLOT_SIZE = 28, ENEMY_SIZE = 0x1000, ENEMY_COUNT = 10;
constexpr uint32_t LIVES[2] = {0x502090, 0x502094};    /* bytes (vc2::P1_LIVES) */
constexpr uint32_t NONE = 0xffffffffu;
constexpr uint32_t STAGE_PLAYING = 8;                 /* vc2::state() */
/* the stage select: where each stage's picture is, as a gun aims (0..1 over the 4:3 screen) */
/* the stage index (0x502010) of FILE 1, 2 and 3 (BEGINNER, MEDIUM, EXPERT) */
constexpr uint32_t STAGE_INDEX[STAGES] = {0, 2, 1};
constexpr float SELECT_X[STAGES] = {0.17f, 0.5f, 0.83f}, SELECT_Y = 0.3f;
constexpr uint64_t GIVE_UP = 200000;                   /* frames: some 55 minutes of a game */

enum class Phase { OFF, ON_WAY };
Phase phase = Phase::OFF;
Point target;
bool put_credits = false;
bool invincible = false;                               /* INVINCIBLE asked for this game */
uint64_t frames = 0, playing_at = 0;
/* frames since start(); the one the game began at */
int wave_area = -1, wave_on = -1;                      /* (wave_time) the wave on and the frame it began */
uint64_t wave_began = 0;
int lives[2] = {-1, -1};                               /* kept for each player in a stage (-1: not yet seen) */

uint32_t rd(uint32_t a) { return mem_read(a, 4); }
float as_float(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
bool in_program(uint32_t a) { return a >= 0x10000 && a < 0x200000 && !(a & 3); }

uint32_t wave_list(int stage, int area)
{
  if (stage < 0 || stage >= STAGES || area < 0 || area >= AREAS) return 0;
  const uint32_t routes = rd(WAVE_LISTS + 4 * STAGE_INDEX[stage]);
  if (!in_program(routes)) return 0;
  const uint32_t areas = rd(routes);                   /* route 0 */
  if (!in_program(areas)) return 0;
  const uint32_t list = rd(areas + 4 * uint32_t(area));
  return in_program(list) ? list : 0;
}

void stop(const char *why)
{
  printf("DEBUG: %s (stage %d area %d wave %d asked; frame %llu of the jump, the camera's time %u)\n", why,
         target.stage + 1, target.area + 1, target.wave + 1, (unsigned long long)frames, rd(TIME));
  phase = Phase::OFF;
}

/* The lives each player had when first seen in the stage, put back whenever one is lost: on the
 * way to the wave, and all the game long with INVINCIBLE */
void keep_lives()
{
  for (int p = 0; p < 2; p++)
  {
    if (!vc2::playing(p)) { lives[p] = -1; continue; }
    const int now = int(mem_read(LIVES[p], 1));
    if (lives[p] < 0) lives[p] = now;
    else if (now < lives[p]) mem_write(LIVES[p], uint32_t(lives[p]), 1);
  }
}

/* As the game takes an enemy away (0x26f58): the slot dead and free, its object gone. Slots not
 * out yet are left to come out first: some waves carry an enemy on to the next */
void take_wave_away()
{
  const uint32_t enemies = rd(ENEMIES);
  for (int i = 0; i < SLOT_COUNT; i++)
  {
    const uint32_t slot = SLOTS + uint32_t(SLOT_SIZE * i), object = rd(slot + 8);
    if (rd(slot + 4) != 1 || object == NONE || object >= uint32_t(ENEMY_COUNT)) continue;
    mem_write(slot + 4, 0, 4);
    mem_write(slot + 8, NONE, 4);
    const uint32_t o = enemies + uint32_t(ENEMY_SIZE) * object;
    mem_write(o, rd(o) & 0x7fffffffu, 4);
  }
}

/* Where on the 4:3 screen (0..1) an enemy out is, from a part of its body (11 of them in the world
 * from +0x260, 0x30 apart) and the camera (eye 0x506054; turn 0x506090: yaw in the high half, a whole turn = 0x10000;
 * focus 0x506044): x * f / z + 248, 192 - y * f / z. False with none out in front */
bool enemy_on_screen(int pick, float &sx, float &sy)
{
  const uint32_t enemies = rd(ENEMIES);
  std::vector<uint32_t> out;
  for (int i = 0; i < SLOT_COUNT; i++)
  {
    const uint32_t slot = SLOTS + uint32_t(SLOT_SIZE * i), object = rd(slot + 8);
    if (rd(slot + 4) == 1 && object != NONE && object < uint32_t(ENEMY_COUNT)) out.push_back(enemies + uint32_t(ENEMY_SIZE) * object);
  }
  if (out.empty()) return false;
  const uint32_t o = out[size_t(pick) % out.size()], part = 0x260 + 0x30 * uint32_t(pick / int(out.size()) % 11);   /* its parts in turn */
  const double yaw = (rd(0x506090) >> 16) * (2.0 * 3.14159265358979 / 65536.0), pitch = int16_t(rd(0x506090) & 0xffff) * (2.0 * 3.14159265358979 / 65536.0);
  const double d[3] = {as_float(rd(o + part)) - as_float(rd(0x506054)), as_float(rd(o + part + 4)) - as_float(rd(0x506058)), as_float(rd(o + part + 8)) - as_float(rd(0x50605c))};
  const double c = std::cos(yaw), s = std::sin(yaw);
  const double x = c * d[0] - s * d[2], y0 = d[1], z0 = s * d[0] + c * d[2];
  const double cp = std::cos(pitch), sp = -std::sin(pitch);
  const double y = cp * y0 + sp * z0, z = -sp * y0 + cp * z0;
  if (z < 0.5) return false;
  const double f = as_float(rd(0x506044));
  sx = float((x * f / z + 248.0) / 496.0), sy = float((192.0 - y * f / z) / 384.0);
  return true;
}

}  // namespace

int wave_time = 0;

int waves(int stage, int area)
{
  const uint32_t list = wave_list(stage, area);
  if (!list) return 0;
  int n = 0;
  while (n < 100 && rd(list + 8 * uint32_t(n)) != NONE) n++;
  return n;
}

void start(const Point &p, bool credits, bool invincible_game)
{
  target = p;
  put_credits = credits;
  invincible = invincible_game;
  frames = playing_at = 0;
  lives[0] = lives[1] = -1;
  phase = Phase::ON_WAY;
  printf("DEBUG: on to stage %d, area %d, wave %d%s\n", p.stage + 1, p.area + 1, p.wave + 1, invincible ? ", invincible" : "");
}

bool busy() { return phase != Phase::OFF; }
void cancel() { phase = Phase::OFF; invincible = false; }
bool on() { return phase != Phase::OFF || invincible; }

void frame(Model2Board &b)
{
  if (phase == Phase::OFF)
  {
    if (!invincible) return;
    if (!vc2::anyone_playing()) { invincible = false; printf("DEBUG: the game is over, INVINCIBLE with it\n"); return; }
    if (vc2::state() == STAGE_PLAYING) keep_lives();
    return;
  }
  if (++frames > GIVE_UP) { stop("given up"); return; }
  const uint64_t k = frames % 60;
  if (put_credits) b.in0 = b.in1 = 0xff;               /* vcop2_headless: nobody else sets the buttons */
  if (!vc2::anyone_playing())
  {
    if (playing_at) { stop("the game ended on the way"); invincible = false; return; }
    if (put_credits && vc2::takes_credits())           /* a coin, start half a second later */
    {
      if (k < 6) b.in0 &= uint8_t(~Model2Board::COIN1);
      if (k >= 30 && k < 36) b.in0 &= uint8_t(~Model2Board::START1);
    }
    return;
  }
  if (!playing_at) playing_at = frames;
  if (!vc2::in_stage())   /* the stage select: player 1 aims at the stage, and shoots once the sight is there */
  {
    b.aim(0, SELECT_X[target.stage], SELECT_Y);
    if (frames - playing_at >= 90 && k % 30 < 4) b.in1 &= uint8_t(~Model2Board::TRIGGER1);
    return;
  }
  /* the stage proper (8): before it, the file's title and the stage's start (4-7), the stage index
   * not always set yet */
  if (vc2::state() != STAGE_PLAYING) return;
  if (rd(STAGE) != STAGE_INDEX[target.stage]) { stop("the stage select took another stage"); return; }
  keep_lives();
  const int area = int(rd(AREA)), wave = int(rd(WAVE));
  if (area > target.area || (area == target.area && wave >= target.wave)) { stop("arrived"); return; }
  if (area != wave_area || wave != wave_on) wave_area = area, wave_on = wave, wave_began = frames;
  if (wave_time > 0)
  {
    /* as a player: once the wave has been on for wave_time frames, a shot every SHOT frames at
     * the enemies out, in turn (the trigger held for half of them), a reload (off the screen)
     * every RELOAD */
    constexpr uint64_t SHOT = 6, RELOAD = 5;
    const uint64_t on = frames - wave_began;
    if (on < uint64_t(wave_time)) return;
    const uint64_t n = (on - uint64_t(wave_time)) / SHOT;
    float x = 0.f, y = 0.f;
    if (n % RELOAD == RELOAD - 1) b.aim(0, NAN, NAN);
    else if (enemy_on_screen(int(n), x, y)) b.aim(0, x, y);
    else return;
    if (on % SHOT < SHOT / 2) b.in1 &= uint8_t(~Model2Board::TRIGGER1);
    return;
  }
  take_wave_away();
}

}  // namespace debug_jump
