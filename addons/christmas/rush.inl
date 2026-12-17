// Hold the opening street on the game thread. Never advance the board,
// submit player shots to it, or enter the rest of File 1 in this mode.
const bool rush_requested=christmas::session.mode==christmas::Session::Arcade;
if (menu && rush_requested && !debug_jump::busy() && !christmas::visible)
{
  // A failed or cancelled jump must never drop into invincible File 1.
  cancel_play();
  return;
}
if (rush_requested && christmas::visible && !replaying)
{
  using christmas::Rush;
  using christmas::Score;
  auto &game=christmas::rush;
  auto &s=christmas::bonus;
  auto &dance=christmas::dance;
  park();
  interp_on=false;
  if(menu) menu_draw(); // remove LOADING before the first held frame
  gun_outputs::live().quiet();
  // The menu intro already queued the opening bars. Let them finish.
  if(audio && !menu) SDL_ClearAudioStream(audio);
  samples.clear();
  game.mode=Rush::Ready;
  const char *base=SDL_GetBasePath();
  game.records.load(std::filesystem::path(reinterpret_cast<const char8_t *>(base ? base : ""))/"xmas-rush.scores");
  const uint64_t clock=SDL_GetPerformanceFrequency();
  uint64_t last=SDL_GetPerformanceCounter(), elapsed=0;
  int party_cursor=0;
  while(!quit && !restart)
  {
    const uint64_t now=SDL_GetPerformanceCounter();
    elapsed+=(now-last)*Rush::hz;
    last=now;
    events();
    if(fe.over_game() && !quit)
    {
      pause(v,b);
      if(quit || restart) break;
      menu_draw();
      last=SDL_GetPerformanceCounter();
      continue;
    }
    if(quit || restart || fe.active()) break;
    inputs(b);
    for(int p:{0,1})
    {
      const auto mask=p ? Model2Board::TRIGGER2 : Model2Board::TRIGGER1;
      game.press(s,p,(b.in1&mask)==0,!b.offscreen[p],guns.sight[p].x*495.f,
                 guns.sight[p].y*383.f,win.wide());
    }
    while(elapsed>=clock)
    {
      game.step(s,win.wide());
      elapsed-=clock;
    }
    const bool party=game.mode==Rush::Party;
    if (party!=dance.active)
    {
      if(audio) SDL_ClearAudioStream(audio);
      party_cursor=0;
      dance.cast_seed=s.random;
      dance.active=party;
    }
    dance.beat=party ? float(game.phase+double(elapsed)/clock)/24.f : 0.f;
    if(audio)
    {
      const int n=std::clamp(2205-SDL_GetAudioStreamQueued(audio)/4,0,2205);
      if(n>0)
      {
        samples.assign(2*n,0);
        if(party) Score::render(samples.data(),n,party_cursor,true,0.25f*gain*music_gain);
        else s.music.mix(samples,0.25f*gain*music_gain);
        s.sounds.mix(samples,0.25f*gain*fx_gain);
        game.sound(samples,0.35f*gain*fx_gain);
        SDL_PutAudioStreamData(audio,samples.data(),int(samples.size()*sizeof(int16_t)));
      }
    }
    last_parsed=~0ull;
    if (!show(v,b,true,now)) break;
    const auto next=now+clock/120, end=SDL_GetPerformanceCounter();
    if(end<next) SDL_DelayPrecise((next-end)*1000000000ull/clock);
  }
  if(game.mode==Rush::Initials) game.records.save();
  dance.active=false;
  if(game.sign_off)
  {
    #include "farewell.inl"
  }
  game.mode=Rush::Off;
  quit=true;
  return;
}
