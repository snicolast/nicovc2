#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace christmas {

// Two traditional tunes, arranged here for bell, plucked bass, offbeat
// chords and a small drum kit. The interlude and choreography share a clock.
struct Score
{
  static constexpr int rate = 44100, step = 11025, fast = 8820;
  static constexpr int duration = fast*16;
  static constexpr float seconds = float(duration)/rate;
  int cursor = 0;

  float audible(int queued) const
  {
    constexpr int loop=step*128;
    return float((cursor+loop-queued%loop)%loop)/rate;
  }

  static float wave(float cycles)
  {
    return std::sin(6.283185307f*cycles);
  }
  static float hz(int n) { return 440.f*std::exp2((n-69)/12.f); }

  // Finish the current eighth at a buffer boundary without rounding
  // the beat to either the board's clock or the display refresh.
  static void render(int16_t *dest, int frames, int &position, bool party, float gain)
  {
    constexpr int jingle[] = {
      76,76,76,0,76,76,76,0,76,79,72,74,76,0,0,0,
      77,77,77,77,77,76,76,76,76,74,74,76,74,0,79,0,
      76,76,76,0,76,76,76,0,76,79,72,74,76,0,0,0,
      77,77,77,77,77,76,76,76,79,79,77,74,72,0,0,0,
      79,0,77,76,74,72,74,76,72,74,76,77,76,74,72,71,
      79,0,77,76,74,72,74,76,72,74,76,77,76,74,72,0,
      74,76,77,74,76,77,79,74,76,78,79,81,83,84,83,81,
      79,0,77,76,74,72,74,76,81,81,79,77,76,74,72,0
    };
    constexpr int bass[] = {36,36,36,36,41,36,38,43,36,36,36,36,41,36,43,36,
                             36,43,36,43,36,43,36,36,43,36,38,43,36,43,41,36};
    constexpr int finale[] = {76,76,88,79,76,76,88,79,76,79,84,86,88,91,96,0};
    const int size = party ? fast : step;
    while (frames > 0)
    {
      const int beat = position/size, offset = position%size;
      const int count = std::min(frames, size-offset);
      const int note = party ? finale[beat%16] : jingle[beat%128];
      const int root = party ? (beat<8 ? 36 : beat<12 ? 43 : 36) : bass[(beat/4)%32];
      const float lead = hz(note), low = hz(root + (beat%4==2 ? 7 : 0));
      const float chord = hz(root+24), third = hz(root+(root==38 ? 27 : 28));
      const float pan = beat%2 ? 0.17f : -0.17f;
      for (int j=0; j<count; ++j)
      {
        const float t = float(j+offset)/rate, u = float(j+offset)/size;
        const float env = std::min({1.f, t*220.f, (1.f-u)*14.f});
        const float p = t*lead;
        const float bell = !note ? 0.f : (wave(p) + 0.42f*wave(2.004f*p) + 0.19f*wave(3.012f*p))*
                          std::exp(-8.f*t) + (party ? 0.48f*wave(0.5f*p) : 0.14f*wave(p*0.5f));
        const float bassline = (wave(low*t)+0.31f*wave(2*low*t))*std::exp(-6.f*t);
        const float keys = beat%2 ? (wave(chord*t)+wave(third*t)+wave(1.5f*chord*t))*std::exp(-13.f*t) : 0.f;
        const uint32_t v = uint32_t(position+j)*0x9368e53du;
        const float noise = float(((v^(v>>16))*0x7feb352du)>>8)/8388608.f-1.f;
        const float kick = beat%2 ? 0.f : std::exp(-20.f*t)*wave(53*t+2.4f*(1-std::exp(-52*t)));
        const float hat = (noise + 0.38f*wave(6300*t))*std::exp(-44.f*t);
        const float clap = beat%4==2 ? noise*std::exp(-23.f*t) : 0.f;
        const float backing = 0.68f*bassline + 0.22f*keys + (party ? 1.2f : 0.68f)*(kick+0.53f*clap+0.45f*hat);
        const float volume = env*gain*(party ? 2550.f : 1530.f);
        for (float side : {1.f,-1.f})
        {
          const float value = volume*(backing+bell*(1+pan*side));
          *dest = int16_t(std::clamp(float(*dest)+value,-32768.f,32767.f));
          ++dest;
        }
      }
      position = (position+count)%(size*(party ? 16 : 128));
      frames -= count;
    }
  }

  void mix(std::vector<int16_t> &samples, float gain)
  {
    render(samples.data(), int(samples.size()/2), cursor, false, gain);
  }
};
} // namespace christmas
