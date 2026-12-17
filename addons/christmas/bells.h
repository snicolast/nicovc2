#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace christmas {

// A voiced "ho" with a breathy onset, a glottal pulse and four resonances.
// Build once, outside gameplay. All sounds here are generated locally.
struct Bells
{
  static constexpr int hz = 44100;
  static constexpr float tau = 6.283185307f;
  struct Resonator
  {
    float last = 0, prev = 0;
    float step(float x, float f, float radius)
    {
      const float v = x + 2*radius*std::cos(tau*f/hz)*last - radius*radius*prev;
      prev = last; last = v;
      return v*(1-radius);
    }
  };

  std::vector<float> laugh;
  int voice = -1, chime = -1, notes = 0;
  float pan = 0;
  bool parcel = false, finale = false;

  Bells() : laugh(hz*3/2)
  {
    uint32_t seed = 527;
    float peak = 0;
    for (int h = 0; h < 3; ++h)
    {
      const int at = int(hz*(h == 0 ? 0.f : h == 1 ? 0.318f : 0.603f));
      const int length = int(hz*(h == 2 ? 0.442f : 0.278f));
      Resonator throat, lips, nose, air;
      float phase = 0, prev = 0;
      for (int i = 0; i < length; ++i)
      {
        const float u = float(i)/length, t = float(i)/hz;
        seed = seed*1664525u + 1013904223u;
        const float noise = float(seed>>8)/8388608.f - 1.f;
        // Short scoops up, then a relaxed ending on the third syllable.
        const float pitch = (h == 0 ? 160.f : h == 1 ? 174.f : 185.f)
                          + 35.f*std::sin(4.8f*u) - (h == 2 ? 25.f : 8.f)*u
                          + 2.5f*std::sin(35.f*t);
        phase += (pitch+noise*0.9f)/hz;
        if (phase >= 1) phase -= 1;
        const float glottis = phase < 0.41f ? 0.5f-0.5f*std::cos(phase*7.66242f) :
                              phase < 0.62f ? std::cos((phase-0.41f)*7.47998f) : 0.f;
        const float onset = std::clamp((t-0.060f)*25.f,0.f,1.f);
        const float breath = (1.f-onset)*0.178f + 0.0025f;
        const float x = (glottis-prev)*onset + (noise*breath)*(0.62f+0.38f*glottis);
        prev = glottis;
        const float open = std::sin(3.14159f*std::pow(u,0.64f));
        const float tone = throat.step(x, 401.f + 127.f*open, 0.989f)
                         + 0.94f*lips.step(x, 751.f + 162.f*open, 0.987f)
                         + 0.61f*nose.step(x, 2290.f + 130.f*open, 0.986f)
                         + 0.36f*air.step(x, 3180.f, 0.978f);
        const float env = std::min(1.f,t*29.f)*std::min(1.f, (1.f-u)*2.4f);
        float &v = laugh[at+i];
        v = env*(tone + 0.013f*(glottis-0.35f)*onset);
        peak = std::max(peak, std::abs(v));
      }
    }
    for (size_t i = 0; i < laugh.size(); ++i)
    {
      laugh[i] = std::tanh(laugh[i]*1.35f/peak);
      // Bells answer the laugh in a rising major triad.
      constexpr float tones[] = {1046.5f, 1318.51f, 1567.98f};
      for (int j = 0; j < 3; ++j)
      {
        const float t = float(i)/hz - (j == 0 ? 0.125f : j == 1 ? 0.438f : 0.723f);
        if (t < 0) break;
        const float s = tau*tones[j]*t;
        laugh[i] += 0.245f*std::min(1.f, t*260.f)*std::exp(-6.8f*t)*
                    (std::sin(s)+0.38f*std::sin(2.008f*s)+0.20f*std::sin(3.17f*s));
      }
    }
  }

  void enter(int dir) { voice = 0; pan = dir > 0 ? -0.6f : 0.6f; }
  void ding(int hits, bool awarded, bool complete)
  {
    chime = 0; notes = hits; parcel = awarded; finale = complete;
  }
  void stop() { voice = chime = -1; }

  void mix(std::vector<int16_t> &samples, float gain)
  {
    for (size_t i = 0; i+1 < samples.size() && (voice >= 0 || chime >= 0); i+=2)
    {
      float left = 0, right = 0;
      if (voice >= 0)
      {
        const float p = pan*(1.f - float(voice)/laugh.size());
        const float v = 6400.f*laugh[voice++];
        left += v*(1.f-p*0.6f); right += v*(1.f+p*0.6f);
        if (size_t(voice) == laugh.size()) voice = -1;
      }
      if (chime >= 0)
      {
        constexpr float scale[] = {659.26f, 783.99f, 987.77f, 1174.66f, 1318.51f, 1567.98f};
        const int n = finale ? 6 : parcel ? 3 : 1;
        const float t = float(chime++)/hz;
        for (int j = 0; j < n; ++j)
        {
          const float a = t-j*0.088f;
          if (a < 0.f) break;
          const float f = scale[n == 1 ? notes-1 : j+(n==3 ? 2 : 0)];
          const float s = tau*f*a;
          const float v = 4600.f*std::min(1.f,a*450.f)*std::exp(-9.f*a)*
                          (std::sin(s)+0.30f*std::sin(2.01f*s)+0.14f*std::sin(4.2f*s));
          left += v; right += v;
        }
        if (t > 0.6f + n*0.088f) chime = -1;
      }
      auto add = [gain](int16_t &s, float v) {
        s = int16_t(std::clamp(float(s)+gain*v, -32768.f, 32767.f));
      };
      add(samples[i], left);
      add(samples[i+1], right);
    }
  }
};

} // namespace christmas
