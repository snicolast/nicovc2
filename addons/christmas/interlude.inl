// Inside SdlFront::frame, on the game thread, before the machine can
// advance another frame. Keep servicing SDL, just as the pause menu does.
if (christmas::visible && christmas::bonus.gifts == christmas::Sleigh::goal && !replaying)
{
  using christmas::Score;
  auto &dance = christmas::dance;
  auto &bonus = christmas::bonus;
  park();
  gun_outputs::live().quiet();
  dance.active = true;
  dance.count = 0;
  dance.cast_seed = bonus.random;
  interp_on = false;
  if (audio) SDL_ClearAudioStream(audio);
  samples.clear();
  const auto start = SDL_GetPerformanceCounter();
  const auto clock = SDL_GetPerformanceFrequency();
  int sent = 0, cursor = 0;
  std::vector<int16_t> buffer;
  while (!quit && !fe.active() && !restart)
  {
    const auto now = SDL_GetPerformanceCounter();
    const int sample = int(std::min<uint64_t>((now-start)*Score::rate/clock, Score::duration));
    if (sample >= Score::duration) break;
    dance.beat = float(sample)/(2*Score::fast);
    if (audio)
    {
      const int end = std::min(Score::duration,sample+2646);
      if (sent<end)
      {
        buffer.assign((end-sent)*2,0);
        Score::render(buffer.data(),end-sent,cursor,true,0.25f*gain*music_gain);
        SDL_PutAudioStreamData(audio,buffer.data(),int(buffer.size()*sizeof(int16_t)));
        sent=end;
      }
    }
    last_parsed = ~0ull;
    if (!show(v,b,true,now)) break;
    events();
    gun_outputs::live().quiet();
    // Limit a vsync-off display without advancing the board clock.
    const auto next = now+clock/120;
    const auto took = SDL_GetPerformanceCounter();
    if (took<next) SDL_DelayPrecise((next-took)*1000000000ull/clock);
  }
  dance.active = false;
  bonus.encore();
  last_parsed = ~0ull;
  guns.input_tick = 0;
  guns.hold_fire = true;
  guns.still(b);
  b.in1 |= Model2Board::TRIGGER1 | Model2Board::TRIGGER2;
  if (quit || restart) return;
  if (fe.over_game()) pause(v,b);
  if (quit || restart) return;
  t_in = SDL_GetPerformanceCounter();
  pacer.next_tick = 0;
  list_at = t_in;
  held = true;
}
