/* The achievement notice's chime (as the other recomps' AchievementToast): a quick rising
 * arpeggio (C6 E6 G6) into a ringing C7, sines with a little third harmonic for an arcade edge.
 * Made once, then mixed into the game's samples (44.1 kHz stereo) when a notice comes in, at the
 * game's volume (sdl_front.cpp, play()) */
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

class AchievementChime
{
public:
  static constexpr int RATE = 44100;
  void start(float gain)                  /* gain: of full scale (0: silent) */
  {
    if (pcm_.empty()) make();
    gain_ = gain;
    pos_ = gain > 0.f ? 0 : pcm_.size();
  }
  bool playing() const { return pos_ < pcm_.size(); }
  void mix(std::vector<int16_t> &samples)
  {
    for (size_t i = 0; i + 1 < samples.size() && pos_ < pcm_.size(); i += 2, pos_++)
    {
      const float v = pcm_[pos_] * gain_ * 32767.f;
      for (size_t c = 0; c < 2; c++)
        samples[i + c] = int16_t(std::clamp(float(samples[i + c]) + v, -32768.f, 32767.f));
    }
  }

private:
  std::vector<float> pcm_;
  size_t pos_ = 0;
  float gain_ = 0.f;
  void make()
  {
    struct Note { double at, freq, decay, level; };
    static const Note NOTES[] = {{0.000, 1046.5, 0.10, 0.55}, {0.065, 1318.5, 0.10, 0.55}, {0.130, 1568.0, 0.12, 0.55},
                                 {0.195, 2093.0, 0.38, 0.80}, {0.195, 3136.0, 0.20, 0.18}};
    const int n = int(RATE * 0.95);
    pcm_.assign(size_t(n), 0.f);
    for (const Note &note : NOTES)
    {
      const int from = int(note.at * RATE);
      for (int i = from; i < n; i++)
      {
        const double t = double(i - from) / RATE;
        const double env = std::min(1.0, t / 0.004) * std::exp(-t / note.decay);
        if (env < 1e-4 && t > 0.01) break;
        const double ph = 2 * 3.14159265358979 * note.freq * t;
        pcm_[size_t(i)] += float(note.level * env * (std::sin(ph) + 0.22 * std::sin(3 * ph)));
      }
    }
    pos_ = pcm_.size();
  }
};
