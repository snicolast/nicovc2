/* The game's frames at a steady clock, the board's 57.5 a second. With sound, the clock runs up
 * to half a percent slower or faster to keep QUEUE_MS of it queued (the sound card's clock is not
 * quite ours): waiting for the queue itself, the frames came in bursts of the card's blocks (some
 * 4 ms apart, then 23), and MOTION SMOOTH's pictures between them went on in jerks. */
#pragma once
#include <SDL3/SDL.h>
#include <cstdint>
#include <functional>

struct FramePacer
{
  static constexpr int QUEUE_MS = 60;      /* sound kept queued ahead of the sound card */
  uint64_t next_tick = 0;                  /* when the next game frame is due (0: now) */
  uint64_t fps_tick = 0, fps_frames = 0;

  /* the monitor's refresh rate, for pictures drawn on their own (VC2_REFRESH=HZ in tests) */
  static double refresh_hz(SDL_Window *window);
  /* waits for the next game frame, `period` counter ticks after the last one; `rest` is called
   * while waiting, always when `resting` (it draws MOTION SMOOTH's pictures), and while far too
   * much sound is queued; turbo: no waiting. by_refresh (SYNC TO MONITOR, refresh_pace.h): the
   * refreshes a second the pictures already wait for, one a frame: no waiting here, and the sound
   * played that much slower or faster, a little more or less to keep QUEUE_MS of it (0: by the clock) */
  void wait(SDL_AudioStream *audio, bool turbo, bool resting, double period, double by_refresh, const std::function<void()> &rest);
  float sound_speed = 1.f;                 /* the audio stream's, as last set */
  /* counts a frame: true once a second, with the frames a second since the last time */
  bool count(double &fps);
};
