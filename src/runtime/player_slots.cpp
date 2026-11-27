/* PlayerSlots (player_slots.h) */
#include "player_slots.h"
#include <cstdio>
#include "../ui/frontend.h"

bool PlayerSlots::pads_auto() const { return settings->pad_player == 0; }

int PlayerSlots::pad_player_of(int i) const
{
  const int fixed = settings->pad_player;                /* 1: PLAYER 1, 2: PLAYER 2 */
  if (fixed) return i == 0 ? fixed - 1 : 2 - fixed;
  if (pad_owner[i] >= 0) return pad_owner[i];
  return pad_owner[1 - i] == 0 ? 1 : 0;                  /* player 1 taken by the other pad: player 2's */
}

PlayerSlots::PadStart PlayerSlots::pad_start(int i, const int status[2], bool can_pause, bool played_p1)
{
  if (i < 0) return PadStart::None;
  int p = pad_player_of(i);
  if (pads_auto() && pad_owner[i] < 0)
  {
    if (p == 0 && played_p1 && status[0])                /* shared with the mouse, but playing player 1's gun */
    {
      if (can_pause && status[0] == 1) return PadStart::Pause;
      join(0);                                            /* its CONTINUE? */
      return PadStart::Credit;
    }
    const bool p1_in = status[0] || auto_start[0] >= 0 || play_asked || pad_owner[1 - i] == 0;
    p = pad_owner[i] = p1_in ? 1 : 0;
    printf("gamepad %d joins as player %d\n", i + 1, p + 1);
    if (can_pause && status[p] == 1) return PadStart::Pause;   /* that player is in already */
    join(p);
    return PadStart::Joined;
  }
  if (can_pause && status[p] == 1) return PadStart::Pause;
  join(p);
  return PadStart::Credit;
}

void PlayerSlots::play_with_pad(int i)
{
  pad_owner[i] = 0;
  printf("gamepad %d plays as player 1\n", i + 1);
}

void PlayerSlots::credits(bool ready, bool coin[2], bool start[2])
{
  /* A coin put in where the game does not look (its power-on checks, the GAME OVER screen and
   * the blank after it) is lost, and the start after it too: PLAY would wait on LOADING for a
   * game that never comes. So a credit not yet begun waits until the game takes one. */
  const bool go = ready || waited >= MAX_WAIT;
  bool wait = false;
  if (play_asked)
  {
    if (go) { play_asked = false; if (auto_start[0] < 0) auto_start[0] = 0; }
    else wait = true;
  }
  for (int p = 0; p < 2; p++)
    if (auto_start[p] >= 0)
    {
      if (auto_start[p] == 0 && !go) { wait = true; continue; }
      const int t = auto_start[p]++;
      coin[p] = t < 6; start[p] = t >= 45 && t < 51;
      if (t >= 51) auto_start[p] = -1;
    }
  if (waited == 0 && wait) printf("credit: waiting for the game to take it\n");
  waited = wait ? waited + 1 : 0;
}

bool PlayerSlots::count_nobody(bool anyone_playing)
{
  if (anyone_playing || asked()) { nobody_frames = 0; return false; }
  if (++nobody_frames == 600 && (pad_owner[0] >= 0 || pad_owner[1] >= 0)) { share(); return true; }
  return false;
}

void PlayerSlots::reset()
{
  play_asked = false;
  auto_start[0] = auto_start[1] = -1;
  share(); nobody_frames = 0; waited = 0;
}
