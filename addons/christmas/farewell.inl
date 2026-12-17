// The score has already been saved. Keep the board parked and leave
// quit/restart intact so the requested destination is honoured.
game.mode=Rush::Farewell;
game.actors={};
fe.close();
SDL_HideCursor();
if(audio) SDL_ClearAudioStream(audio);
Crosshairs::Picture tag;
Frontend::load_image(find_dir("res")+"/menu/snicolast.png",tag.px,tag.w,tag.h);
int old_w=-1, old_h=-1;
const uint64_t start=SDL_GetPerformanceCounter();
uint64_t next_frame=start;
// Line up the end of the carol with the sleigh leaving the screen.
int note=128*Score::step-Rush::farewell_seconds*Score::rate;
while(game.sign_off)
{
  const uint64_t now=SDL_GetPerformanceCounter();
  game.phase=int((now-start)*Rush::hz/clock);
  if(game.phase>=Rush::farewell_ticks) break;
  events();
  if(!game.sign_off) break;
  int w=0,h=0;
  win.output_size(w,h);
  if(w<=0 || h<=0 || (SDL_GetWindowFlags(win.window)&SDL_WINDOW_MINIMIZED))
  {
    SDL_Delay(16);
    next_frame=SDL_GetPerformanceCounter();
    continue;
  }
  if(w!=old_w || h!=old_h)
  {
    old_w=w; old_h=h;
    const SDL_Rect rect=win.picture();
    game.logo_shown=false;
    if(!tag.empty())
    {
      const auto logo=Crosshairs::scaled(tag,0.55f*rect.h/tag.w);
      const int x=rect.x+(rect.w-logo.w)/2, y=rect.y+int(0.635f*rect.h)-logo.h/2;
      if(x>=0 && y>=0 && x+logo.w<=w && y+logo.h<=h)
      {
        overlay.assign(size_t(w)*h,0u);
        for(int row=0;row<logo.h;++row)
          std::copy_n(logo.px.data()+row*logo.w,logo.w,overlay.data()+size_t(y+row)*w+x);
        game.logo_shown=win.vk.set_overlay(overlay.data(),w,h);
      }
    }
    if(!game.logo_shown) win.vk.set_overlay(nullptr,0,0);
    overlay_shown=game.logo_shown;
  }
  if(audio)
  {
    const int n=std::clamp(2205-SDL_GetAudioStreamQueued(audio)/4,0,2205);
    if(n>0)
    {
      samples.assign(n*2,0);
      Score::render(samples.data(),n,note,false,0.25f*gain*music_gain*
                    std::min(1.f,(Rush::farewell_ticks-game.phase)/(Rush::hz*0.5f)));
      SDL_PutAudioStreamData(audio,samples.data(),int(samples.size()*sizeof(int16_t)));
    }
  }
  if(!show(v,b,true,now)) { restart=false; break; }
  wait_refresh(next_frame);
}
win.vk.set_overlay(nullptr,0,0);
overlay_shown=false;
game.sign_off=false;
if(audio) SDL_ClearAudioStream(audio);
