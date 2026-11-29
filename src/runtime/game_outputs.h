/* GUN OUTPUTS: what the game does to the players (a shot, a hit, the bullets and lives left)
 * for the force-feedback programs of light guns, Hook Of The Reaper and QMamehook (which read
 * MAMEHooker's configurations), that fire a GUN4IR's, an OpenFIRE's or a Sinden's recoil and rumble.
 * (The old MAMEHooker itself listens to Windows messages, not to this.)
 *
 * It speaks MAME's network outputs, a server on TCP 127.0.0.1:8000 (MAME's `-output network`,
 * DemulShooter's "Network Outputs"): lines of text "name = value\r".
 *   a client connects   "mame_stop = 1\r" "mame_start = vcop2\r", then every output's value
 *   an output changes   "<name> = <value>\r"
 *   the game ends       "mame_stop = 1\r"
 * The game's name and the outputs are DemulShooter's for Virtua Cop 2 on Model 2 Emulator
 * (Game_Model2Vcop2.cs), so the configurations made for it ("vcop2") work as they are:
 *   P1_CtmRecoil  P2_CtmRecoil   1 for a moment at each bullet fired (a machine gun's too), then 0
 *   P1_Damaged    P2_Damaged     1 for a moment when the player loses a life
 *   P1_Ammo       P2_Ammo        bullets in the gun (0 when not playing)
 *   P1_Clip       P2_Clip        1 while the gun has bullets, 0 empty or not playing
 *   P1_Life       P2_Life        lives left (0 when not playing)
 *   P1_LmpStart   P2_LmpStart    the cabinet's start lamps
 *   Credits                      credits
 * The cabinet had no recoil: the shots and hits are seen in the game's RAM (game_state.h), as
 * DemulShooter does. The recoil follows the bullets: a trigger with the gun empty, a reload, the
 * menus and the attract's demonstration fire nothing. */
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace gun_outputs {

/* what the game shows of its players at a frame */
struct Game
{
  int status[2] = {0, 0};      /* vc2::status: 0 not playing, 1 playing, 2 on its CONTINUE? count */
  int lives[2] = {0, 0};
  int ammo[2] = {0, 0};
  bool lamp[2] = {false, false};
  int credits = 0;
};

/* The outputs from the game's frames: values, pulses and what changed (no sockets: tests) */
class Outputs
{
public:
  /* a pulse's length in game frames (57.5 a second): recoil on and the pause before the next,
   * so that a machine gun's bullets are each one (DemulShooter's 40 ms each, about); a hit */
  static constexpr int RECOIL_ON = 3, RECOIL_OFF = 2, DAMAGED_ON = 12;
  static constexpr int QUEUE_MAX = 4;   /* bullets still to give recoil for, at most */

  Outputs();
  /* a game frame: the values follow the game and the pulses move on */
  void frame(const Game &g);
  /* the menu over the game, a reset: pulses off, none waiting (values kept) */
  void quiet();
  /* the outputs, in DemulShooter's order */
  struct Value { const char *name; int value; };
  const std::vector<Value> &values() const { return out; }
  /* the outputs whose value changed since the last call */
  std::vector<int> take_changed();

private:
  enum { LMP1, LMP2, AMMO1, AMMO2, CLIP1, CLIP2, RECOIL1, RECOIL2, LIFE1, LIFE2, DAMAGED1, DAMAGED2, CREDITS, COUNT };
  struct Pulse { int queued = 0, left = 0; bool on = false; };
  std::vector<Value> out;
  std::vector<bool> changed;
  Pulse recoil[2], damaged[2];
  int last_ammo[2] = {-1, -1}, last_lives[2] = {-1, -1}, last_status[2] = {0, 0};
  void set(int i, int v);
  void run(Pulse &p, int output, int on, int off);
};

/* The server: one for the game, polled from its frames (no thread) */
class Server
{
public:
  ~Server() { close(); }
  /* listens on 127.0.0.1:port; false (and why in `error`) if it cannot, as with MAME or
   * DemulShooter already on the port */
  bool open(int port, std::string &error);
  /* "mame_stop" to the clients and the port closed */
  void close();
  bool is_open() const { return listener != BAD; }
  /* new clients welcomed (mame_start and every value), the outputs `changed` sent to all */
  void poll(const Outputs &o, const std::vector<int> &changed);
  int clients() const { return int(conns.size()); }

  static constexpr const char *GAME = "vcop2";

private:
  static constexpr uintptr_t BAD = ~uintptr_t(0);
  uintptr_t listener = BAD;
  std::vector<uintptr_t> conns;
  bool send_to(uintptr_t s, const std::string &text);
};

/* the game's one: the window's GUN OUTPUTS, headless --outputs-port / --outputs-log */
struct Live
{
  Outputs outputs;
  Server server;
  FILE *log = nullptr;          /* tests: every change, "frame name = value" */
  void frame(const Game &g, uint64_t game_frame);
  void quiet();
  void close();
};
Live &live();

}  // namespace gun_outputs
