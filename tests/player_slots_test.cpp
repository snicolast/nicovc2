/* PlayerSlots (src/runtime/player_slots.h): what a gamepad's START does. As in Lost World, it
 * pauses when its player is in the game and puts a credit in and starts otherwise (to join or to
 * continue); with GAMEPAD PLAYER on AUTO, a pad still shared with the mouse joins as player 2
 * unless it has been playing player 1's gun. And when the credits of PLAY and START go in: only
 * where the game takes them (not on the GAME OVER screen), MAX_WAIT frames at most. */
#include "player_slots.h"
#include <cstdio>
#include "../ui/frontend.h"

using PS = PlayerSlots::PadStart;
static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

int main()
{
  FrontendSettings settings;
  const int none[2] = {0, 0}, p1[2] = {1, 0}, p2[2] = {0, 1}, both[2] = {1, 1}, p1_continue[2] = {2, 0}, p1_and_continue[2] = {1, 2};

  {  /* AUTO: the pad chose PLAY, so it is player 1's: START pauses, never another credit */
    settings.pad_player = 0;
    PlayerSlots s{&settings};
    s.play_with_pad(0);
    check(s.pad_start(0, p1, true, true) == PS::Pause, "player 1's pad pauses while player 1 plays");
    check(s.auto_start[0] < 0 && s.auto_start[1] < 0, "the pause puts no credit in");
    check(s.pad_start(0, p1_continue, true, true) == PS::Credit && s.auto_start[0] == 0, "player 1 on CONTINUE?: credit and start");
    s.auto_start[0] = -1;
    check(s.pad_start(0, none, true, true) == PS::Credit && s.auto_start[0] == 0, "after the game over: credit and start");
    check(s.pad_start(0, p1, false, true) == PS::Credit, "without the pause menu: credit and start as before");
  }
  {  /* AUTO: a pad shared with the mouse that has been aiming for player 1 pauses */
    PlayerSlots s{&settings};
    check(s.pad_start(0, p1, true, true) == PS::Pause, "a shared pad that played player 1 pauses");
    check(s.pad_owner[0] < 0 && s.mouse_player() == 0, "and stays shared: the mouse is still player 1's");
    /* one that has not played joins as player 2 */
    check(s.pad_start(1, p1, true, false) == PS::Joined && s.pad_owner[1] == 1 && s.auto_start[1] == 0,
          "an idle pad's START while player 1 plays joins player 2");
    check(s.pad_start(1, both, true, true) == PS::Pause, "then that pad pauses while player 2 plays");
    s.auto_start[1] = -1;
    check(s.pad_start(1, p1_and_continue, true, true) == PS::Credit && s.auto_start[1] == 0, "and continues player 2 on its CONTINUE?");
    check(s.pad_start(0, p1_continue, true, true) == PS::Credit && s.auto_start[0] == 0, "the shared pad that played continues player 1");
    check(s.pad_owner[0] < 0, "still shared after continuing");
  }
  {  /* AUTO: an idle pad on player 1's CONTINUE? joins as player 2, as before */
    PlayerSlots s{&settings};
    check(s.pad_start(1, p1_continue, true, false) == PS::Joined && s.pad_owner[1] == 1, "an idle pad on player 1's CONTINUE? joins player 2");
  }
  {  /* AUTO: nobody playing, a pad's START is player 1's credit and start */
    PlayerSlots s{&settings};
    check(s.pad_start(0, none, true, false) == PS::Joined && s.pad_owner[0] == 0 && s.auto_start[0] == 0, "first START: player 1 joins");
    check(s.mouse_player() == 1, "the mouse is then player 2's");
  }
  {  /* AUTO: a shared pad that joins as player 2 while player 2 already plays (second mouse) pauses */
    PlayerSlots s{&settings};
    check(s.pad_start(0, both, true, false) == PS::Pause && s.auto_start[1] < 0, "player 2 in already: the pause, no credit");
  }
  {  /* PLAYER 2: the first pad is player 2's, a second one player 1's */
    settings.pad_player = 2;
    PlayerSlots s{&settings};
    check(s.pad_start(0, p1, true, true) == PS::Credit && s.auto_start[1] == 0, "player 2's pad joins while only player 1 plays");
    check(s.pad_start(0, p2, true, true) == PS::Pause, "player 2's pad pauses while player 2 plays");
    check(s.pad_start(1, p1, true, false) == PS::Pause, "the second pad (player 1's) pauses while player 1 plays");
  }
  {
    PlayerSlots s{&settings};
    check(s.pad_start(-1, p1, true, true) == PS::None, "an unknown pad does nothing");
  }
  {  /* PLAY after a GAME OVER: the credit waits until the game takes one, then coin and start */
    PlayerSlots s{&settings};
    s.play_asked = true;
    bool coin[2] = {}, start[2] = {};
    for (int i = 0; i < 300; i++) { coin[0] = start[0] = false; s.credits(false, coin, start); check(!coin[0] && !start[0], "no coin while the game would lose it"); }
    check(s.waiting() && s.asked(), "still on its way");
    int coins = 0, starts = 0;
    for (int i = 0; i < 60; i++) { coin[0] = start[0] = false; s.credits(true, coin, start); coins += coin[0]; starts += start[0]; }
    check(coins == 6 && starts == 6 && !s.asked() && !s.waiting(), "once it takes them: coin, start, done");
  }
  {  /* the game never ready: the credit goes in anyway after MAX_WAIT frames (LOADING never stays forever) */
    PlayerSlots s{&settings};
    s.play_asked = true;
    bool coin[2] = {}, start[2] = {};
    int first = -1;
    for (int i = 0; i < PlayerSlots::MAX_WAIT + 10 && first < 0; i++) { coin[0] = false; s.credits(false, coin, start); if (coin[0]) first = i; }
    check(first == PlayerSlots::MAX_WAIT, "after MAX_WAIT frames the coin goes in");
  }
  {  /* a pad's START during the GAME OVER screen waits too; one already begun is not cut short */
    PlayerSlots s{&settings};
    s.join(1);
    bool coin[2] = {}, start[2] = {};
    s.credits(false, coin, start);
    check(!coin[1] && s.auto_start[1] == 0, "player 2's credit waits");
    s.credits(true, coin, start);
    check(coin[1] && s.auto_start[1] == 1, "and goes in when the game takes it");
    coin[1] = false;
    s.credits(false, coin, start);
    check(coin[1] && s.auto_start[1] == 2, "once begun it goes on");
  }
  {  /* PLAY during the power-on checks (the game takes no credit yet) waits for them */
    PlayerSlots s{&settings};
    s.play_asked = true;
    bool coin[2] = {}, start[2] = {};
    s.credits(false, coin, start);
    check(!coin[0] && s.play_asked && s.waiting(), "during the checks nothing yet");
    s.credits(true, coin, start);
    check(coin[0] && !s.play_asked, "once they are over the coin");
  }
  if (failures) return 1;
  printf("player slots: all checks passed\n");
  return 0;
}
