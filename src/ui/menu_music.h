/* Music for the main menu: res/menu/music.mp3 (or your own third_party/menu/music.mp3 or .wav),
 * looped while the menu is up over its background (not over a paused game) and faded out when
 * the game starts; the attract's own sound is faded the other way meanwhile.
 * The file is decoded into memory once, on a thread of its own so the game does not wait for
 * it, and mixed into the game's samples (sdl_front.h, play()). After Sega Rally 2's menu_music. */
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>
#include "../audio/limiter.h"

class MenuMusic
{
public:
  ~MenuMusic() { close(); }
  bool open(const std::string &res_dir);  /* false: there is no music file. It is read in the background */
  bool load(const char *path);            /* 16-bit PCM WAV or MP3, by its content */
  void close();
  /* the music wanted or not, and its gain (0..1) */
  void update(bool want, float gain) { want_ = want; gain_ = gain; }
  bool ready() const { return ready_.load(std::memory_order_acquire); }
  /* how far it is faded in, 0..1: the game's own sound gets the rest */
  float level() const { return level_; }
  /* turns the game's interleaved stereo 44.1 kHz samples into the mix of the two, its peaks
   * brought down by the limiter (limiter.h) */
  void mix(std::vector<int16_t> &samples, float game_gain, Limiter &limiter);

private:
  std::thread loader_;
  std::string path_;
  std::vector<float> pcm_;                /* stereo, full scale = 1; written before ready_ */
  int rate_ = 0;
  std::atomic<bool> ready_{false};
  bool want_ = false;
  float gain_ = 0;
  double pos_ = 0;                        /* frames into pcm_ */
  float level_ = 0;                       /* the fade, 0..1 */
};
