/* Who plays with what: the credit and start that PLAY or a gamepad's Start asks for, and which
 * player each gamepad and the mouse move (GAMEPAD PLAYER).
 *
 * AUTO (pad_player 0): a pad shares player 1 with the mouse until it joins with START; with
 * player 1 already in, it joins as player 2 (or a second pad does); a pad that started the game
 * from the menu is player 1's, and the mouse then player 2's. With nobody playing for ten
 * seconds (a game over, the menu) they are shared again. PLAYER 1 / PLAYER 2: the first pad that
 * player's, a second one the other's.
 *
 * A pad's START, as in Lost World: a credit and start when its player is not in the game (to
 * join, or on CONTINUE? to continue), the pause menu when its player is playing. A pad still shared with the
 * mouse pauses too when it has been playing player 1's gun; one that has not joins as player 2.
 *
 * No SDL here: the window tells it what happened and asks it whose each device is. */
#pragma once
#include <cstdint>

struct FrontendSettings;

struct PlayerSlots
{
  /* The cabinet checks its memory when switched on (state 0, some 685 frames): at most this
   * many frames. A credit asked for meanwhile waits for them, as for any time the game does not
   * take one (vc2::takes_credits) */
  static constexpr uint64_t BOOT_FRAMES = 1400;
  /* A credit asked for while the game does not take one (vc2::takes_credits) waits for it, this
   * many frames at most (the GAME OVER screen and the blank after it take some 560) */
  static constexpr int MAX_WAIT = 1200;

  const FrontendSettings *settings = nullptr;   /* GAMEPAD PLAYER */
  int auto_start[2] = {-1, -1};                  /* frames since a credit and start were asked for that player (-1: no) */
  bool play_asked = false;                       /* PLAY chosen, its credit not begun yet */
  int pad_owner[2] = {-1, -1};                   /* AUTO: the player each pad joined as (-1: not yet) */
  int nobody_frames = 0;                         /* frames with nobody playing: after a while, AUTO starts over */
  int waited = 0;                                /* frames a credit has been waiting for the game to take it */

  bool pads_auto() const;
  /* the player pad i moves */
  int pad_player_of(int i) const;
  /* the mouse is player 2's once a pad has taken player 1 (AUTO) */
  int mouse_player() const { return pads_auto() && (pad_owner[0] == 0 || pad_owner[1] == 0) ? 1 : 0; }
  /* a credit and start for player p, unless one is on its way */
  void join(int p) { if (auto_start[p] < 0) auto_start[p] = 0; }
  /* what START on a pad did */
  enum class PadStart { None, Credit, Joined, Pause };
  /* START on pad i during the game. status: players 1 and 2 as the game has them (vc2::status:
   * 0 out, 1 playing, 2 on CONTINUE?);
   * can_pause: there is a pause menu; played_p1: the pad has been aiming or shooting for player 1
   * in this game. Pause: open the pause menu, nothing else done. Credit: a credit and start for
   * its player. Joined (AUTO): the pad took a player first and has its credit and start (the
   * pointer may change) */
  PadStart pad_start(int i, const int status[2], bool can_pause, bool played_p1);
  /* PLAY chosen with pad i (AUTO): that pad is player 1's */
  void play_with_pad(int i);
  /* a credit, and start a moment later, for whoever asked: the coin and start buttons this frame.
   * ready: the game takes a credit now (vc2::takes_credits); until it does, they wait */
  void credits(bool ready, bool coin[2], bool start[2]);
  /* a credit waiting for the game to take one */
  bool waiting() const { return waited > 0; }
  /* something on its way to a game: PLAY, or a credit and start */
  bool asked() const { return play_asked || auto_start[0] >= 0 || auto_start[1] >= 0; }
  /* once a frame: true when nobody has played for so long that the pads are shared again */
  bool count_nobody(bool anyone_playing);
  void share() { pad_owner[0] = pad_owner[1] = -1; }
  /* the machine was reset */
  void reset();
};
