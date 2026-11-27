/* Glue between the board and Model2Sound: MIDI bytes from the main board's UART go to the
 * sound board at their own time, and the sound board is kept running up to the main CPU's
 * time (44,100 samples per 12,500,000 instructions). Optionally writes everything to a WAV.
 *
 * Music and effects apart (split): the game sends three-byte commands, a0 XX YY, where XX 0x10
 * starts a tune and 0x11-0x14 play effects and voices (0x14: the cars' explosions). The SCSP's
 * slots are handed out in turn to both, so they cannot be told apart in one chip; instead a
 * second sound board (fx) gets the effect commands and the first only the music, and their
 * outputs are mixed with a gain each. Every other byte goes to both. Without split (the default) there is one board, as the arcade. */
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "../runtime/model2_board.h"
#include "sound_board.h"

struct SoundHost
{
  Model2Sound sound;                                     /* everything, or the music alone when split */
  Model2Sound fx;                                        /* the effects, when split */
  bool on = false;
  bool split = false;                                    /* set before start() */
  float music_gain = 1.f, fx_gain = 1.f;                 /* when split */
  uint8_t packet[3] = {0};                               /* the command being received, when split */
  uint64_t packet_at[3] = {0};                           /* the sample each of its bytes came at */
  int packet_len = 0;
  /* when split, a command goes to its board once its kind is known, two bytes late, but byte by
   * byte as it came: the sound program takes one byte per MIDI interrupt, and three at once put
   * it out of step (the effects board then stopped taking commands: a looping sound left on) */
  struct Pending { uint64_t at; int to; uint8_t byte; };
  std::vector<Pending> pending;
  bool log_bytes = getenv("VC2_SOUND_LOG") != nullptr;   /* each byte from the main board, printed */
  FILE *wav = nullptr;
  uint64_t wav_samples = 0;
  int peak = 0;

  static uint64_t samples_at(uint64_t insns)
  {
    return insns * Model2Sound::SAMPLE_RATE / (Model2Board::CPU_HZ / Model2Board::CYCLES_PER_INSN);
  }

  bool start(const std::string &datadir, Model2Board &b, const char *wav_path);

  /* both boards from their reset again (the machine's reset, QUIT TO MAIN MENU) */
  void reset();

  /* when split: both boards run to sample t, the pending bytes given to them at their time */
  void advance(uint64_t t);

  /* when split: a byte that came at sample t (the boards there) to the music board, the
   * effects board or both */
  void route(uint8_t byte, uint64_t t);

  /* brings the sound up to the board's time; the new samples stay in sound.out */
  void catch_up(Model2Board &b);

  /* writes pending samples to the WAV, if there is one */
  void record();

  void drain() { record(); sound.out.clear(); }

  void finish();
};
