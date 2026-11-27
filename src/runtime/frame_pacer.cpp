/* FramePacer (frame_pacer.h) */
#include "frame_pacer.h"
#include <algorithm>
#include <cstdlib>

double FramePacer::refresh_hz(SDL_Window *window)
{
  static const char *const forced = getenv("VC2_REFRESH");        /* tests: another monitor rate */
  if (forced && atof(forced) >= 30.0) return atof(forced);
  const SDL_DisplayMode *m = window ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)) : nullptr;
  return m && m->refresh_rate >= 30.f ? double(m->refresh_rate) : 60.0;
}

void FramePacer::wait(SDL_AudioStream *audio, bool turbo, bool resting, double period, const std::function<void()> &rest)
{
  const uint64_t freq = SDL_GetPerformanceFrequency();
  uint64_t now = SDL_GetPerformanceCounter();
  double tick = period;
  if (audio && !turbo)
  {
    const int target = 44100 * 4 * QUEUE_MS / 1000, queued = SDL_GetAudioStreamQueued(audio);
    tick *= 1.0 + std::clamp(0.02 * (double(queued) / target - 1.0), -0.005, 0.005);
    /* far too much queued (after a pause in the program): wait for it, a quarter of a second at most */
    while (SDL_GetAudioStreamQueued(audio) > 2 * target && SDL_GetPerformanceCounter() - now < freq / 4) rest();
    now = SDL_GetPerformanceCounter();
  }
  next_tick += uint64_t(tick);
  if (turbo || now > next_tick + freq / 4) next_tick = now;       /* too late: do not try to catch up */
  while (now < next_tick)
  {
    const uint64_t left_ms = (next_tick - now) * 1000 / freq;
    if (resting) rest();
    else if (left_ms > 1) SDL_Delay(uint32_t(left_ms - 1));
    now = SDL_GetPerformanceCounter();
  }
}

bool FramePacer::count(double &fps)
{
  const uint64_t freq = SDL_GetPerformanceFrequency(), now = SDL_GetPerformanceCounter();
  if (++fps_frames, now - fps_tick < freq) return false;
  fps = double(fps_frames) * freq / double(now - fps_tick);
  fps_tick = now; fps_frames = 0;
  return true;
}
