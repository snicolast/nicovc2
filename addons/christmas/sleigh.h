#pragma once
#include "bells.h"
#include "score.h"
#include "santa_art.h"

namespace christmas {

struct Sleigh
{
  static constexpr int goal = 3, required = 5;
  int target=goal, rush=-1;
  static constexpr int slot_x(int index, int spacing = 17, int total = goal)
  {
    return 248 + (2*index - (total-1))*spacing/2;
  }
  Bells sounds;
  Score music;
  uint32_t random = 1;
  bool playing = false, flying = false, quick = false;
  bool held[2]{}, claimed[2]{};
  int wait = 0, age = 0, dir = 1, altitude = 74, margin = 0;
  int level = 0, phase = 0;
  int x = 0, y = 0, hits = 0, flash = 0, gifts = 0;
  int drop = 0, from_x = 0, from_y = 0, celebration = 0;

  int roll(int limit)
  {
    random ^= random << 13; random ^= random >> 17; random ^= random << 5;
    return int(random % uint32_t(limit));
  }
  void reset()
  {
    playing = flying = false;
    gifts = hits = drop = flash = celebration = wait = 0;
    sounds.stop();
    music.cursor = 0;
    for (int p : {0,1}) held[p] = claimed[p] = false;
  }

  int next_wait()
  {
    // Board clock is 57.52 Hz. Leave breathing room even in practice.
    if (rush>=0) return 222+roll(123);
    return quick ? 288 + roll(173) : 575 + roll(576);
  }

  void encore()
  {
    flying = false;
    gifts = hits = drop = flash = celebration = level = 0;
    wait = next_wait();
    sounds.stop();
    for (int p : {0,1}) held[p] = claimed[p] = false;
  }

  void advance(int wide, uint32_t seed, bool test)
  {
    if (!playing)
    {
      playing = true;
      quick = test;
      random = seed ? seed : 1;
      wait = quick ? 24 : 190 + roll(240);
    }
    if (flash) --flash;
    if (drop && --drop == 0) celebration = gifts == target ? 150 : 33;
    else if (celebration) --celebration;
    if (!flying)
    {
      if (gifts >= target || --wait > 0) return;
      flying = true; age = 0;
      if (level != gifts) hits = 0; // partial progress belongs to this parcel
      dir = roll(2) ? 1 : -1;
      level = gifts; // Lock the path and goal until this pass has ended.
      altitude = 79 + roll(31);
      phase = roll(360);
      margin = std::min(155, wide);
      sounds.enter(dir);
    }
    const int distance = 496 + 2*margin + 88;
    // Equal time to track the target in 4:3 and widescreen. Cue the
    // entrance a little early so either player can turn towards the bells.
    const int duration = 145 - 6*level - std::clamp(rush,0,6)*4;
    const float t = float(age - 14)/duration;
    const float a = 6.2831853f*(phase/360.f + (1.32f + 0.13f*level)*t);
    const int left = int(std::lround(t*distance)) - margin - 44;
    x = dir > 0 ? left : 495 - left;
    y = altitude + int((18.f + 3.f*level)*std::sin(a) + 5.f*std::sin(2.f*a));
    ++age;
    if (t > 1.f)
    {
      flying = false;
      wait = next_wait();
    }
  }

  // Local coordinates follow the mirrored art. Leave the sparkling trail
  // and the empty space either side of the cap available to the game.
  bool contains(float px, float py) const
  {
    const float u = (px-x)*dir, v = py-y;
    return (v >= -26 && v < -18 && u >= -13 && u <= 12) ||
           (v >= -18 && v < -4 && u >= -29 && u <= 24) ||
           (v >= -4 && v <= 12 && u >= -33 && u <= 33) ||
           (v > 12 && v <= 20 && u >= -30 && u <= 27);
  }

  // Only consume a press on a visible bonus target. Keep it consumed until
  // release so holding a click cannot also send a shot into the scene.
  bool press(int player, bool down, bool on_screen, float px, float py)
  {
    const bool edge = down && !held[player];
    held[player] = down;
    if (!down) claimed[player] = false;
    if (edge && on_screen && flying && contains(px,py))
    {
      claimed[player] = true;
      if (hits < required)
      {
        ++hits;
        flash = 6;
        if (hits == required)
        {
          ++gifts;
          drop = 57; from_x = x; from_y = y+9;
        }
        sounds.ding(hits, hits == required, gifts == target);
      }
    }
    return claimed[player];
  }

  void draw(const Canvas &c) const
  {
    if (!playing) return;
    if (flying) c.santa(x, y, dir, age, hits, required, flash);
    if (rush<0 && !flying && !gifts && !hits) return;
    if (hits && hits < required)
      for (int j=0; j<required; ++j)
      {
        const int x0 = 248 + (2*j-required+1)*5;
        c.box(x0-4,24,9,6,Canvas::edge);
        c.box(x0-3,25,7,4,j<hits ? Canvas::mint : 0xff485577);
        if (j<hits) c.box(x0-2,25,5,1,Canvas::snow);
      }
    const int filled = gifts - (drop ? 1 : 0);
    for (int i=0;i<target;++i)
    {
      const int gx = slot_x(i,17,target);
      const int hop = celebration && (i==filled-1 || filled==target)
          ? int(std::abs(std::sin(0.18f*celebration+i))*std::min(5,celebration)) : 0;
      c.gift(gx,15-hop,i,i<filled);
    }
    if (drop)
    {
      const float t = 1.f - drop/57.f;
      const int end = slot_x(gifts-1,17,target);
      const float ease = t*t*(3.f-2.f*t);
      const int gx = int(from_x + (end-from_x)*ease);
      const int gy = int(from_y + (15-from_y)*ease + 66.f*std::sin(3.141593f*t));
      c.star(gx+18,gy-9,2); c.star(gx-17,gy+6,2,Canvas::mint);
      c.gift(gx,gy,gifts-1,true,drop>12 ? 2 : 1);
    }
    if (celebration)
    {
      const int x0 = filled==target ? 248 : slot_x(filled-1,17,target);
      const int w = filled==target ? target*17/2+8 : 12;
      c.star(x0-w,14,1+celebration%4);
      c.star(x0+w,14,1+(celebration/2)%4);
      if (filled==target)
        for (int j=0;j<14;++j) c.star(187+(j*29)%125,25+(j*17+150-celebration)%28,
                                         1+(j+celebration/5)%2, j%2 ? Canvas::gold : Canvas::mint);
    }
  }
};

} // namespace christmas
