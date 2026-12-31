// No game files needed. Use small stand-ins for the two private range types.
#include "bonus.h"
#include "guests.h"
#include "rush_view.h"
#include "rush_hud.h"
#include "object_motion.h"
#include "snow.h"
#include <cstdio>
#include <map>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (0)

struct Range
{
  uint32_t first_face = 0, faces = 0;
  float box[6] = {};
  uint32_t object = 0;
};

int main()
{
  std::array<uint8_t, 0x2100> work{};
  CHECK(!christmas::active(nullptr));
  auto set = [&](uint32_t addr, uint32_t v) { std::memcpy(work.data() + (addr - 0x500000), &v, 4); };
  set(vc2::STATE, 0x808);
  CHECK(!christmas::active(work.data()));
  set(vc2::PLAYING[0], 1);
  using christmas::session;
  using christmas::Session;
  CHECK(!christmas::active(work.data()));
  session.configure(true,"1","1");
  session.select(Session::rush_row);
  CHECK(!christmas::active(work.data())); // incompatible renderer
  session.supported=true;
  session.select(Session::rush_row);
  CHECK(session.mode==Session::Arcade && christmas::active(work.data()));
  for(unsigned state:{2,3,4,5,6,6})
  {
    session.intro(true,state,0);
    CHECK(!session.arriving());
  }
  session.intro(true,6,0);
  CHECK(session.arriving());
  session.intro(true,7,0);
  CHECK(session.arriving());
  session.intro(true,8,0);
  CHECK(session.arriving());
  session.intro(false,8,0);
  CHECK(!session.arriving());
  session.play_menu=true;
  session.select(0);
  CHECK(!session.play_menu && !christmas::active(work.data()));
  session.configure(true,"0",nullptr);
  session.select(Session::rush_row);
  CHECK(session.disabled && !christmas::active(work.data()));
  session.configure(false,nullptr,"1");
  CHECK(session.mode==Session::Arcade);
  session.configure(false,"1",nullptr);
  CHECK(session.mode==Session::FileOne && christmas::active(work.data()));
  for (uint32_t file : {1, 2, 3, 4, 5, 6})
  {
    set(vc2::STAGE, file);
    CHECK(!christmas::active(work.data()));
  }
  set(vc2::STAGE, 0);
  set(vc2::PLAYING[0], 2);
  CHECK(!christmas::active(work.data()));
  set(vc2::PLAYING[1], 1);
  CHECK(christmas::active(work.data()));
  set(vc2::STATE, 1);
  CHECK(!christmas::active(work.data()));

  auto attached = [](const auto &, bool dedicated, bool) { return dedicated; };
  scene::DrawList list;
  list.instances.resize(5);
  list.setups.resize(1);
  for (auto &in : list.instances) in.model = 0x8291ac;
  list.instances[0].model = 123;
  list.instances[2].tag = 1;
  std::vector<scene::GpuFace> faces(4);
  faces[1].header[3] = 123;
  const auto original = faces;
  const std::vector<Range> fresh{{0,1}, {1,2}, {1,2}, {1,2}, {3,1}};
  std::map<scene::GpuLookKey, Range> looks;
  for (int frame = 0; frame < 20; ++frame)
  {
    auto parts = fresh;
    auto current = list;
    christmas::dress(current, parts, faces, looks, attached);
    CHECK(current.setups[0].shade[christmas::material].ambient == 0);
    CHECK(current.setups[current.instances[1].setup].shade[christmas::material].ambient == 64);
    CHECK(parts[0].first_face == 0 && parts[0].faces == 1);
    CHECK(parts[2].first_face == 1 && parts[2].faces == 2);
    CHECK(parts[1].first_face == parts[3].first_face && parts[1].first_face != parts[4].first_face);
    CHECK(parts[1].faces == 2 + christmas::hat_faces && parts[4].faces == 1 + christmas::hat_faces);
    CHECK(looks.size() == 2 && faces.size() == 4 + 3 + 2*christmas::hat_faces);
    CHECK(!std::memcmp(faces.data(), original.data(), original.size() * sizeof(scene::GpuFace)));
    const Range &hat = parts[1];
    CHECK(faces[hat.first_face].header[3] == 123);
    int triangles = 0;
    for (uint32_t j = 2; j < hat.faces; ++j)
    {
      const auto &f = faces[hat.first_face + j];
      triangles += 1 + (f.attr & 1);
      CHECK(f.depth_from == int(j));
      CHECK(std::abs(std::hypot(f.normal[0], f.normal[1], f.normal[2]) - 1.f) < 1e-5f);
      for (auto &v : f.corner)
        for (int k = 0; k < 3; k++) CHECK(hat.box[k] <= v[k] && v[k] <= hat.box[k+3]);
    }
    CHECK(triangles == 47);
  }
  // The opening approach, then the same actor moving back out of view.
  // The model changes without any input. Every distance gets its own cache entry.
  CHECK(!christmas::hood(0x889869));
  const uint32_t models[] = {0x88fee4, 0x88fcbd, 0x8291ac};
  std::vector<Range> lod{{0,44}, {44,54}, {98,74}};
  std::vector<scene::GpuFace> mesh(172);
  looks.clear();
  list.instances.resize(1);
  for (int level : {0, 1, 2, 1, 0})
  {
    auto current = list;
    current.instances[0].model = models[level];
    std::vector<Range> parts{lod[level]};
    christmas::dress(current, parts, mesh, looks, attached);
    CHECK(parts[0].faces == lod[level].faces + christmas::hat_faces);
  }
  CHECK(looks.size() == 3 && mesh.size() == 344 + 3*christmas::hat_faces);
  // Two copies in one view, with the one that falls second in the list.
  // Keep the remaining hood attached through a zoom, a blink and slot reuse.
  std::vector<uint8_t> ram(0x100000);
  auto put = [&](size_t offset, const auto &v) { std::memcpy(ram.data() + offset, &v, sizeof v); };
  constexpr uint32_t obj = 0x20000;
  constexpr uint32_t kills = vc2::GANGSTERS + vc2::OF_GAME - 0x500000;
  put(0x800, 0x500000u + obj);
  put(0x6044, 900.f);
  put(0x6054, christmas::Point{7.f, 1.f, -3.f});
  put(0x6090, 0x18000400u);
  put(obj, 0x80000000u);
  put(obj + 0x2c0, christmas::Point{17.f, 2.f, 9.f});
  put(obj + 0xc88, 1u);
  put(obj + 0xc90, 1u);
  christmas::Camera cam(ram.data());
  const auto pos = cam.view({17.f, 2.f, 9.f});
  list.windows.resize(2);
  list.instances.resize(3);
  list.instances[2].window = 1;  // HUD after the playfield
  for (int j : {0, 1})
  {
    auto &in = list.instances[j];
    in.model = 0x88fcbd;
    in.matrix[0] = in.matrix[4] = in.matrix[8] = 1.f;
    in.focus[0] = in.focus[1] = cam.focus;
    std::copy_n(pos.data(), 3, in.matrix + 9);
  }
  list.instances[0].matrix[9] += 0.8f;
  christmas::Holiday holiday;
  // The nearby static head would steal the hat's interpolation if its
  // face count or bounds were missing from Motion.
  model2::ObjectMotion motion;
  motion.by_objects = true;
  scene::Instance previous, registered;
  for (uint32_t tick = 1; tick <= 72; ++tick)
  {
    auto current = list;
    std::vector<Range> parts{lod[1], lod[1], lod[0]};
    if (tick == 2)
    {
      put(vc2::HITS + vc2::OF_GAME - 0x500000, 1u); // No takedown yet.
      put(obj + 0xc88, 0u);
      put(obj + 0xea8, 0xffff0002u);
      put(obj + 0xec0, 1u);
    }
    if (tick == 3) put(kills + 4, 1u);  // P2
    if (tick == 8) { put(obj + 0xea8, 0xffffu); put(obj + 0xec0, 0u); }
    if (tick == 10) put(0x6044, 550.f);
    if (tick == 12) current.instances[1].model = 0; // one frame hidden
    if (tick >= 13) { current.instances[1].model = 0x88fee4; parts[1] = lod[0]; }
    if (tick == 70) put(obj + 0xc88, 1u);
    const auto count = parts[1].faces;
    const auto &nearby = list.instances[0];
    motion.begin_object(1, 1, true, nearby.matrix, nearby.focus[0], nearby.focus[1]);
    motion.whole(motion.object(), 54, lod[1].box);
    holiday.frame(ram.data(), tick, current, parts, mesh, looks,
      [&](uint64_t key, const auto &hat, const float *box, uint32_t count) {
        if (count == christmas::hat_faces) registered = hat;
        motion.begin_object(key, key, true, hat.matrix, hat.focus[0], hat.focus[1]);
        return christmas::track_flight(motion, box, count);
      });
    motion.finish();
    CHECK(parts[0].faces == lod[1].faces + christmas::hat_faces);
    CHECK(parts[1].faces == count + ((tick <= 3 || tick >= 70) ? christmas::hat_faces : 0));
    CHECK(current.instances.back().window == 1 && parts.size() == current.instances.size());
    if (tick == 3)
    {
      CHECK(motion.objects() == 2 + christmas::Confetti::count);
      for (int j = 0; j < 12; ++j)
        CHECK(std::abs(registered.matrix[j] - list.instances[1].matrix[j]) < 1e-4f);
    }
    const bool flying = tick > 3 && tick <= 65;
    const size_t first = flying ? 3 : 2;
    CHECK(parts.size() >= first + 1);
    const size_t pieces = parts.size() - first - 1;
    if (tick <= 3 || tick >= 70) CHECK(pieces == 0);
    if (tick >= 4 && tick <= 44) CHECK(pieces == christmas::Confetti::count);
    if (pieces)
    {
      const auto turns = motion.turns();
      for (size_t j = first; j < first + pieces; j++)
      {
        CHECK(parts[j].faces == 1 && current.instances[j].window == 0);
        CHECK(parts[j].first_face < mesh.size());
        if (tick == 4)
          CHECK((mesh[parts[j].first_face].header[3] >> 6) == christmas::Confetti::colours[(j-first)%4]);
        const auto m = motion.between(parts[j].object, turns);
        CHECK(turns.close[parts[j].object] && m.was_own && m.kind == model2::ObjectMotion::Between::BETWEEN);
      }
    }
    if (flying)
    {
      CHECK(parts[2].object == 1 && parts[2].faces == christmas::hat_faces);
      const auto &hat = current.instances[2];
      const auto turns = motion.turns();
      const auto blend = motion.between(parts[2].object, turns);
      CHECK(turns.close[1] && blend.kind == model2::ObjectMotion::Between::BETWEEN && blend.was_own);
      for (int k = 0; k < 3; ++k)
        for (int j = 0; j < 4; ++j)
          CHECK(std::abs(blend.was[k*4+j] - previous.matrix[j*3+k] *
                         (k < 2 ? previous.focus[k] : 1.f)) < 0.001f);
      if (tick == 15)
      {
        CHECK(hat.focus[0] == 550.f && hat.matrix[10] > pos[1]);
        CHECK(std::abs(hat.matrix[0] - 1.f) > 0.2f);
      }
    }
    previous = registered;
    motion.next();
  }
  CHECK(looks.size() == 5);

  // The wider fit has its own mesh, including when a hood is already cached.
  CHECK(!christmas::sunglasses(0x889869) && !christmas::sunglasses(0x847e04));
  for (uint32_t model : {0x81629c, 0x89899b, 0x898cb2, 0x829848, 0x88eb02, 0x88ed79,
                         0x8a1fed, 0x8e898d, 0x8e8ca4, 0x82b957})
  {
    auto current = list;
    current.instances[1].model = model;
    std::vector<Range> parts{lod[1], lod[1], lod[0]};
    christmas::dress(current, parts, mesh, looks, attached);
    CHECK(parts[1].faces == lod[1].faces + christmas::hat_faces);
    CHECK(parts[1].box[4] > parts[0].box[4] || parts[1].box[1] < parts[0].box[1]);
    CHECK(parts[2].faces == lod[0].faces);
  }
  // Shared head on a driver and a passenger. Only the hostile actor
  // earns a hat, even before a ring appears. A reticle shares its pivot.
  const Range shared{0,44,{-0.056f,-0.073f,-0.222f,0.139f,0.073f,0.037f}};
  for (uint32_t role : {1u, 4u, 8u, 0x40u, 0x10u, 0x10000u})
  {
    put(obj + 0xc90, role);
    auto current = list;
    current.instances[0].model = current.instances[1].model = 0x88866c;
    current.instances[2] = current.instances[1];
    current.instances[2].model = 0x83990e;
    std::vector<Range> parts{shared, shared, lod[0]};
    christmas::Holiday scene;
    scene.frame(ram.data(), 1, current, parts, mesh, looks,
      [](uint64_t, const auto &, const float *, uint32_t) { return 0u; });
    const bool hostile = role < 0x10 || role == 0x40;
    CHECK(parts[0].faces == shared.faces && parts[2].faces == lod[0].faces);
    CHECK(parts[1].faces == shared.faces + (hostile ? christmas::hat_faces : 0));
  }

  // An incomplete pass keeps its progress. Width only changes the horizontal
  // distance. Higher levels shorten the crossing and increase the climb.
  christmas::Sleigh test;
  int lastTime = 1000, lastRange = 0;
  for (int level = 0; level < christmas::Sleigh::goal; ++level)
  {
    int normalTime = 0;
    for (int wide : {0, 83, 155})
    {
      test.reset();
      test.gifts = level;
      for (int i = 0; i < 24; ++i) test.advance(wide, 77, true);
      CHECK(test.flying && test.hits == 0);
      int top = 384, bottom = 0, time = 0;
      while (test.flying && time < 200)
      {
        top = std::min(top, test.y);
        bottom = std::max(bottom, test.y);
        if (time == 48) CHECK(test.press(0,true,true,float(test.x),float(test.y)));
        if (time == 49) CHECK(!test.press(0,false,true,0,0));
        ++time;
        test.advance(wide, 77, true);
      }
      CHECK(time < 200 && test.gifts == level && test.hits == 1);
      if (!wide)
      {
        CHECK(time < lastTime && bottom-top > lastRange);
        normalTime = lastTime = time;
        lastRange = bottom-top;
      }
      CHECK(time == normalTime && top >= 40 && bottom <= 150);
      const int gap = test.wait;
      CHECK(gap >= 288 && gap <= 460);
      for (int i = 0; i < gap; ++i) test.advance(wide, 77, true);
      CHECK(test.flying && test.hits == 1 && test.level == level);
    }
  }

  // Exercise the actual input filter with two players, including held
  // clicks, a miss, a reload and a shot that must pass through to VC2.
  struct Pad { struct {float x, y;} sight[2]{}; } guns;
  struct Board
  {
    enum : uint8_t { TRIGGER1 = 1, TRIGGER2 = 2 };
    uint8_t in1 = 255;
    bool offscreen[2] = {};
  } b;
  put(0x38, 8u);
  put(0x2088, 1u); put(0x208c, 1u);
  auto &santa = christmas::bonus;
  auto update = [&](int p, bool down, bool on, bool play = true) {
    b.in1 = uint8_t(down ? (255 ^ (1 << p)) : 255);
    guns.sight[p].x = float(santa.x)/495.f;
    guns.sight[p].y = on ? float(santa.y)/383.f : 0.85f;
    christmas::bonus_frame(b, guns, play, 0, ram.data(), 77);
    return (b.in1 & (1 << p)) != 0;
  };
  // A click near the trailing edge of the visible sprite must still count
  // even when the next frame would put the sleigh out of reach.
  santa.playing = santa.flying = true;
  CHECK(santa.goal==3 && santa.required==5);
  CHECK(santa.slot_x(0)==231 && santa.slot_x(1)==248 && santa.slot_x(2)==265);
  santa.gifts = santa.level = santa.goal-1;
  santa.age=65; santa.dir=1;
  update(0,false,false);
  CHECK(santa.contains(santa.x-31,santa.y));
  guns.sight[0].x=float(santa.x-31)/495.f;
  guns.sight[0].y=float(santa.y)/383.f;
  b.in1=254;
  christmas::bonus_frame(b,guns,true,0,ram.data(),77);
  CHECK(santa.hits==1 && b.in1==255);
  update(0,false,false);
  for(int j=0;j<2;++j)
  {
    CHECK(update(0,true,true)); update(0,false,false);
  }
  while (santa.flying) update(0,false,false);
  CHECK(santa.hits==3 && santa.gifts==santa.goal-1 && santa.wait>=575 && santa.wait<=1150);
  for(int i=0;i<1350 && (!santa.flying || santa.x<75 || santa.x>420);++i)
    update(0,false,false);
  CHECK(santa.flying && santa.hits==3);
  for(int j=0;j<2;++j)
  {
    CHECK(update(1,true,true)); update(1,false,false);
  }
  CHECK(santa.gifts==santa.goal && santa.sounds.finale);
  santa.reset();

  for (int pass=0; pass<=santa.goal; ++pass)
  {
    int wait=0;
    while ((!santa.flying || santa.x<70 || santa.x>425 || santa.hits==santa.required) && wait<2000)
    {
      update(0,false,false);
      ++wait;
    }
    CHECK(wait<2000 && santa.hits==0);
    CHECK(!update(0,true,false)); update(0,false,false);
    b.offscreen[0] = true;
    CHECK(!update(0,true,true)); update(0,false,true);
    b.offscreen[0] = false;
    CHECK(santa.hits == 0);
    if (pass==0)
    {
      while (santa.flying) update(0,false,false);
      CHECK(santa.gifts == 0);
      continue;
    }
    CHECK(santa.required == 5);
    CHECK(santa.level == pass-1);
    CHECK(!santa.contains(santa.x+30, santa.y-21));
    CHECK(!santa.contains(santa.x-santa.dir*46, santa.y+8));
    CHECK(santa.contains(santa.x, santa.y-23));
    CHECK(santa.contains(santa.x+31*santa.dir, santa.y));
    for (int j=0; j<santa.required; ++j)
    {
      CHECK(santa.gifts == pass-1);
      const int player = j & 1;
      CHECK(update(player,true,true));
      CHECK(update(player,true,true));
      CHECK(update(player,true,false));
      CHECK(santa.hits == j+1);
      update(player,false,true);
    }
    CHECK(santa.gifts == pass && santa.drop>0 && santa.level == pass-1);
    CHECK(santa.sounds.parcel && santa.sounds.finale == (pass==santa.goal));
    CHECK(update(0,true,true));
    CHECK(santa.gifts == pass);
    // Clip a full pass and gift into a guarded 4:3 HUD.
    std::vector<uint32_t> px(496*384+2,0);
    do
    {
      santa.draw({px.data()+1,nullptr,496,0});
      update(0,false,false);
    } while (santa.flying || santa.drop);
    CHECK(px.front()==0 && px.back()==0);
    CHECK(std::count(px.begin(),px.end(),0u)<496*384);
  }
  for (int i=0; i<3000; ++i) update(0,false,false);
  CHECK(santa.gifts == santa.goal && !santa.flying);
  const auto rngBefore = santa.random;
  santa.encore();
  CHECK(santa.gifts==0 && !santa.flying && santa.playing && !santa.drop && !santa.celebration);
  CHECK(santa.wait>0 && santa.sounds.voice<0 && santa.sounds.chime<0);
  for (int j=0; j<1200 && !santa.flying; ++j) update(0,false,false);
  CHECK(santa.flying && santa.required==5 && santa.level==0 && santa.random!=rngBefore);
  CHECK(!update(1,true,true,false) && santa.gifts==0);

  // Scene props and hostages cannot start a dance. Moving a shoulder
  // carries the entire arm, and the final pose matches the board again.
  christmas::Dance dance;
  auto posed=list;
  posed.setups[0].shade[christmas::material].ambient=64.f;
  put(obj+0xc90,0x10000u);
  dance.bind(ram.data(),posed,80);
  CHECK(dance.count==0);
  put(obj+0xc90,1u);
  put(obj+0x260+48,christmas::Point{17.f,1.6f,9.f});
  put(obj+0x260+3*48,christmas::Point{16.8f,1.9f,9.f});
  put(obj+0x260+4*48,christmas::Point{16.8f,1.6f,9.f});
  put(obj+0x260+5*48,christmas::Point{16.8f,1.3f,9.f});
  posed.instances[1].focus[0]=posed.instances[1].focus[1]=45.f;
  dance.beat=1.5f;
  dance.bind(ram.data(),posed,80);
  CHECK(dance.count==1);
  const auto &rig=dance.dancers[0];
  auto arm=christmas::Dance::sub(rig.joint[4],rig.joint[3]);
  CHECK(std::abs(christmas::Dance::dot(arm,arm)-0.09f)<1e-4f);
  CHECK(std::abs(rig.joint[2][0]-rig.bind[2][0])>0.01f);
  dance.beat=8.f;
  dance.bind(ram.data(),posed,80);
  for(int k=0;k<3;++k) CHECK(std::abs(rig.joint[2][k]-rig.bind[2][k])<1e-4f);

  CHECK(christmas::Snow::outdoors({83.f,-8.f,-270.f},1,0));
  CHECK(!christmas::Snow::outdoors({83.f,-8.f,-257.f},1,0));
  std::vector<uint32_t> screen(496*384+2);
  for(int count : {0,1}) for(int j=0;j<=16;++j)
  {
    dance.count=count; dance.beat=j*0.5f;
    christmas::showtime({screen.data()+1,nullptr,496,0},dance,-60,110);
  }
  CHECK(!screen.front() && !screen.back() && std::count(screen.begin(),screen.end(),0u)<496*384);

  // Reusing the snow mesh must not append another set of faces.
  {
    using Decor=christmas::StreetDecor;
    std::map<scene::GpuLookKey,Range> ranges;
    std::vector<scene::GpuFace> faces;
    Decor::prepare(faces,ranges);
    const size_t n=faces.size();
    Decor::prepare(faces,ranges);
    CHECK(n>0 && n==faces.size() && ranges.size()==1);
    const auto &range=ranges.at(Decor::key());
    CHECK(range.first_face==0 && range.faces==n);
    for(size_t f=0;f<n;++f)
    {
      const auto &face=faces[f];
      CHECK(face.depth_from==int(f));
      for(const auto &v:face.corner)
      {
        for(int k=0;k<3;++k) CHECK(v[k]>=range.box[k] && v[k]<=range.box[k+3]);
        float z=Decor::origin[2];
        for(int k=0;k<3;++k) z+=v[k]*Decor::basis[k][2];
        CHECK(z>26.5f && z<26.69f);
      }
    }
  }

  // The last camera pose must recover the original spans even when
  // the parked car is culled. Midpoints follow the same camera turn.
  {
    using Decor=christmas::StreetDecor;
    christmas::Camera cam(ram.data());
    cam.eye={122.482f,-8.42726f,-274.241f};
    cam.cy=0.1772873f; cam.sy=-0.9841591f;
    cam.cp=0.9997935f; cam.sp=0.02032385f;
    Decor::capture(cam,true);
    Decor::intro_time=2.5f;
    Decor::stage(0.f);
    float view[32]{};
    christmas::rush_view(christmas::Rush{},view);
    CHECK(view[18]==2.5f && view[19]==-0.75f);
    for(int i=0;i<12;++i) CHECK(std::abs(view[20+i]-(i==0 || i==4 || i==8))<0.0001f);
    cam.eye[1]+=2.f;
    Decor::capture(cam,false);
    Decor::stage(0.5f);
    CHECK(std::abs(Decor::camera[10]-cam.cp)<0.0001f);
    Decor::intro_time=-1.f;
    Decor::stage(0.f);
    christmas::rush_view(christmas::Rush{},view);
    CHECK(view[18]<0.f);
  }

  // No live slots are needed to build a full 3D lineup. A new dance can
  // change the cast, while repeated draws of the same beat never do.
  dance.count=0;
  int sizes=0;
  for (int side:{0,93,435}) for (int seed=1;seed<=48;++seed)
  {
    dance.cast_seed=seed;
    const christmas::Guests a(dance,posed,side), b2(dance,posed,side);
    CHECK(a.count>=3 && a.count<=5 && a.count==b2.count);
    sizes|=1<<a.count;
    for (int i=0;i<a.count;++i)
    {
      CHECK(a.spots[i].x>0 && a.spots[i].x<496+2*side);
      CHECK(a.spots[i].x==b2.spots[i].x && a.spots[i].shades==b2.spots[i].shades);
      for(int j=0;j<i;++j) CHECK(std::abs(a.spots[i].x-a.spots[j].x)>110);
    }
  }
  CHECK(sizes==56);
  using christmas::Rush;
  auto &game=christmas::rush;
  christmas::Sleigh rs;
  rs.advance(93,323,false);
  game.mode=Rush::Ready;
  game.enter(rs,93);
  CHECK(game.time==3600 && rs.target==2 && game.living()==1);
  // Side entries begin outside the full viewport. Covered entries begin
  // behind street geometry. No ring time elapses before clearing cover.
  for(int wide:{0,93,435}) for(int lane=0;lane<6;++lane)
  {
    Rush::Actor a;
    a.lane=lane;
    a.life=150;
    const float dest=lane%2 ? 350.f : 140.f;
    a.route(wide,dest,12.f);
    CHECK(a.age<0 && !a.exposed && !a.contains(a.x,a.y));
    if(lane==2) CHECK(a.blocked(42,224) && !a.blocked(42,215));
    if(lane==5) CHECK(a.blocked(420,230) && !a.blocked(420,210));
    if(lane==0 || lane==1 || lane==4)
      CHECK(a.x+a.size*0.65f < -wide || a.x-a.size*0.65f > 496+wide);
    const float firstSize=a.size;
    for(;a.age<140;)
    {
      const float x=a.x;
      ++a.age;
      a.move();
      CHECK(std::isfinite(a.x) && std::isfinite(a.y) && std::abs(a.x-x)<18.f);
      if(a.age>=0) CHECK(a.exposed && a.contains(a.x,a.y));
    }
    CHECK(a.size>firstSize && std::abs(a.x-dest)<0.01f && a.run==0.f);
  }
  // Both right-hand approaches pass the bumper before crossing in
  // front of the hood. Include the furthest ultrawide stop and fast waves.
  for(int lane:{3,5}) for(int life:{70,206}) for(float dest:{338.f,436.f,519.f,581.f})
    for(float depth:{14.f,17.5f})
    {
      Rush::Actor a;
      a.lane=lane; a.life=life;
      a.route(145,dest,depth);
      for(a.age=0;a.age<=100;++a.age)
      {
        a.move();
        const float z=a.lens/a.size;
        if(z>=25.5f) CHECK(Rush::Actor::ground(a.x,z).x<3.4f);
        if(a.x>=362) CHECK(z<christmas::StreetDecor::depth-1.f && !a.blocked(a.x,231));
      }
      CHECK(std::abs(a.x-dest)<0.01f && std::abs(a.lens/a.size-depth)<0.01f);
    }
  // Synthetic joint chain. Elbows are hinges, shoes have absolute axes.
  {
    std::array<christmas::Point,16> offsets{};
    offsets[4]={0.25f,0,0};
    offsets[5]={0.20f,0,0};
    std::array<int16_t,40> turns{};
    turns[12]=turns[29]=16384;
    auto f=christmas::StreetMotion::decode(offsets,{0,1,0},turns);
    CHECK(std::abs(f.joint[5][0]+0.25f)<0.0001f && std::abs(f.joint[5][1]-0.8f)<0.0001f);
    CHECK(f.axis[11][0][1]<-0.99f && f.axis[12][0][0]<-0.99f);
    christmas::StreetMotion bad;
    bad.load({},[](uint32_t){return 0u;});
    CHECK(!bad.ready);
  }
  // Reflect the articulated pose, including the root tilt and both legs.
  {
    using M=christmas::StreetMotion;
    std::array<christmas::Point,16> offset{};
    offset[2]={0.4f,0,0};
    offset[3]={0.29f,0,-0.24f}; offset[6]={0.29f,0,0.24f};
    offset[4]=offset[7]={0.26f,0,0};
    offset[5]=offset[8]={0.21f,0,0};
    offset[10]={0.18f,0,-0.09f}; offset[13]={0.18f,0,0.09f};
    offset[11]=offset[14]={0.39f,0,0};
    offset[12]=offset[15]={0.44f,0,0};
    std::array<int16_t,40> angles{};
    for(int i=0;i<40;++i) angles[i]=int16_t(i*437-3500);
    christmas::Point root{0.1f,1.f,-0.12f};
    const auto f=M::decode(offset,root,angles);
    M::mirror(root,angles);
    const auto m=M::decode(offset,root,angles);
    constexpr int swapped[]={0,1,2,6,7,8,3,4,5,9,13,14,15,10,11,12};
    for(int j=0;j<16;++j) for(int k=0;k<3;++k)
      CHECK(std::abs(m.joint[j][k]-(k ? 1.f : -1.f)*f.joint[swapped[j]][k])<0.0001f);
  }
  // A repeated head hit and an empty forearm entry must both keep the combo moving.
  {
    using Pose=christmas::RushPose;
    using M=christmas::StreetMotion;
    auto &table=christmas::street_motion.response;
    table[0][0][2]=table[1][0][2]={M::HeadFall};
    Pose a;
    a.zone=Pose::Head;
    a.hits=1; a.select_motion(false,-1);
    CHECK(a.action.id==M::HeadFall && a.action.mirror);
    a.hits=2; a.select_motion(false,1);
    const int second=a.action.id;
    CHECK(second && second!=a.first_clip);
    a.hits=3; a.select_motion(false,1);
    CHECK(a.action.id && a.action.id!=second && a.action.id!=a.first_clip);
    table[0][0][2]=table[1][0][2]={};
    Pose b;
    b.zone=Pose::ForearmR;
    b.hits=2; b.select_motion(true,1);
    CHECK(b.action.id==M::Flinch && b.action.mirror);
  }
  // A second gun can fire before the first reaction, even mid-packet.
  // A small SDL buffer must not delay a report or merge the MIDI bytes.
  using Gun=christmas::RushGun;
  {
    struct Synth
    {
      uint64_t generated=100;
      std::vector<uint64_t> times;
      std::vector<uint8_t> bytes;
      void midi(uint8_t b) { times.push_back(generated); bytes.push_back(b); }
      void run_to(uint64_t t) { generated=t; }
    } board;
    Gun gun;
    gun.fire(Gun::Silent,board.generated);
    gun.fire(Gun::High,board.generated);
    gun.render(board,1);
    gun.fire(Gun::LowLeft,board.generated);
    gun.render(board,200);
    gun.fire(Gun::Fire,board.generated);
    gun.render(board,3000);
    const std::vector<uint8_t> expected={0xa0,0x13,0x28,0xa0,0x13,0x28,0xa0,0x13,0x28,
                                         0xa0,0x12,0x10,0xa0,0x12,0x0f};
    CHECK(board.bytes==expected && board.generated==3301);
    CHECK(board.times[0]==100 && board.times[6]==301 && board.times[9]==100+Gun::delay);
    for(size_t i=1;i<board.times.size();++i)
      CHECK(board.times[i]>=board.times[i-1]+Gun::spacing);
  }
  // A held trigger never fires twice. A hit stops the countdown before
  // the optional follow-ups, which track the posed joints, not the ring.
  {
    using Pose=christmas::RushPose;
    Rush r;
    christmas::Sleigh sleigh;
    sleigh.advance(0,42,false);
    r.start(sleigh,0);
    auto &a=r.actors.back();
    a.lane=0;
    a.route(0,248,10);
    a.age=a.life-1;
    a.move();
    const auto standing=a;
    auto zone=[&](float x,float y){return a.zone_at(a.x+x*a.size,a.y+y*a.size);};
    CHECK(zone(0,-0.54f)==Pose::Head && zone(0,0)==Pose::Chest);
    CHECK(zone(-0.25f,-0.24f)==Pose::ArmL && zone(0.25f,-0.24f)==Pose::ArmR);
    CHECK(zone(-0.16f,0.56f)==Pose::LegL && zone(0.16f,0.56f)==Pose::LegR);
    CHECK(zone(0.55f,0.6f)==Pose::Miss);
    auto tap=[&](float x,float y,bool on=true,int p=0){
      const auto shot=r.press(sleigh,p,true,on,x,y,0);
      r.press(sleigh,p,false,on,x,y,0);
      return shot;
    };
    auto step=[&](int n){while(n--) r.step(sleigh,0);};
    for(auto z:{Pose::Head,Pose::Chest,Pose::ArmL,Pose::ArmR,Pose::LegL,Pose::LegR})
    {
      auto copy=standing;
      copy.strike(z,1);
      copy.fall=6;
      const auto rig=copy.rig();
      if(z==Pose::Head) CHECK(rig.joint[2][2]>0.15f);
      if(z==Pose::Chest) CHECK(rig.joint[2][2]<-0.20f);
      if(z==Pose::ArmL) CHECK(rig.joint[5][1]>rig.joint[2][1] && rig.joint[5][0]<rig.joint[3][0]);
      if(z==Pose::ArmR) CHECK(rig.joint[8][1]>rig.joint[2][1] && rig.joint[8][0]>rig.joint[6][0]);
      if(z==Pose::LegL || z==Pose::LegR) CHECK(rig.joint[1][1]<-0.20f);
    }
    CHECK(r.press(sleigh,0,true,true,a.x,a.y-0.55f*a.size,0)==Gun::High);
    CHECK(!r.flash && r.impacts[0].x==a.x && r.impacts[0].y==a.y-0.55f*a.size);
    step(2);
    CHECK(r.impacts[0].left==3 && !a.flashing() && !r.bursts[0].age);
    step(2);
    CHECK(r.impacts[0].left==1 && a.flashing() && !r.bursts[0].age);
    step(4);
    CHECK(!r.impacts[0].left && !a.flashing());
    CHECK(r.press(sleigh,0,true,true,a.x,a.y,0)==Gun::Silent);
    CHECK(a.hits==1 && !a.alive() && r.score==200 && r.ammo[0].left==5 && !r.loss_left);
    r.press(sleigh,0,false,true,0,0,0);
    tap(a.x,a.y);
    CHECK(r.score==400 && a.hits==2 && r.combo==1 && a.hat_age==9);
    step(Pose::window-1);
    tap(a.x,a.y);
    CHECK(r.score==600 && a.hits==3 && a.points==600 && !a.follow_up() && r.combo==1);
    tap(a.x,a.y);
    CHECK(r.score==600 && r.ammo[0].left==2);
    tap(0,0); tap(0,0);
    CHECK(!r.ammo[0].left && r.ammo[1].left==6);
    sleigh.flying=true; sleigh.x=248; sleigh.y=70;
    CHECK(tap(248,70)==Gun::Silent);
    CHECK(!sleigh.hits && !r.ammo[0].left && r.empty_fx==0);
    CHECK(tap(248,70,true,1)==Gun::Fire);
    CHECK(sleigh.hits==1 && r.ammo[1].left==5);
    CHECK(tap(248,70,false)==Gun::Silent);
    CHECK(r.ammo[0].left==6 && r.ammo[1].left==5 && r.reload_fx==0 && sleigh.hits==1);
    tap(248,70);
    CHECK(sleigh.hits==2 && r.ammo[0].left==5);
    step(34);
    CHECK(a.lane<0 && r.bursts[0].age>0 && r.pop_fx==0);
    a=standing;
    tap(a.x,a.y);
    step(Pose::window);
    CHECK(!a.follow_up() && a.collapse()>0);
    const int saved=r.score;
    tap(a.x,a.y);
    CHECK(r.score==saved && a.hits==1);
    a=standing;
    tap(a.x,a.y);
    r.actors[0]=standing;
    tap(a.x,a.y);
    CHECK(a.hits==1 && r.actors[0].hits==1 && r.combo==2);
    r.start(sleigh,0);
    CHECK(r.ammo[0].left==6 && !r.ammo[1].used && r.ammo[1].left==6);
    CHECK(!r.bursts[0].age && r.pop_fx<0 && !r.impacts[0].left);
    r.actors={};
    a=standing;
    tap(a.x,a.y);
    tap(a.x,a.y,true,1);
    CHECK(r.impacts[0].left && r.impacts[1].left && a.hits==2 && !r.bursts[0].age);
    a=standing;
    CHECK(tap(a.x+0.16f*a.size,a.y+0.56f*a.size)==Gun::LowRight);
    CHECK(tap(0,0)==Gun::Fire);
  }
  const int intro=game.actors.back().entrance;
  for(int i=0;i<intro;++i) game.step(rs,93);
  CHECK(game.actors.back().age==0 && game.time==3600-intro && game.combo==0);
  auto target=game.actors.back();
  game.press(rs,0,true,true,target.x,target.y,93);
  CHECK(game.score==100 && game.combo==1 && !game.living());
  game.press(rs,0,true,true,target.x,target.y,93);
  CHECK(game.combo==1);
  game.press(rs,0,false,true,0,0,93);
  for(int j=0;j<105;++j) game.step(rs,93);
  CHECK(game.living()>0);
  for(int round=0;round<6;++round)
  {
    if(round>0)
    {
      game.press(rs,0,true,true,0,0,93);
      CHECK(!rs.hits && game.combo==1);
      game.press(rs,0,false,true,0,0,93);
    }
    CHECK(rs.target>=2 && rs.target<=4 && !rs.gifts);
    const int oldtime=game.time, oldscore=game.score;
    for(int j=0;j<rs.target;++j)
    {
      game.press(rs,0,true,false,0,0,93);
      game.press(rs,0,false,false,0,0,93);
      rs.flying=true; rs.hits=0; rs.x=214; rs.y=75;
      for(int k=0;k<5;++k)
      {
        game.press(rs,0,true,true,214,75,93);
        game.press(rs,0,false,true,214,75,93);
      }
    }
    CHECK(game.mode==Rush::Party && game.time==oldtime+1200 && game.score==oldscore+1000);
    CHECK(game.cleared==round+1 && game.living()>0 && game.ammo[0].left==6);
    auto cast=christmas::Guests(dance,posed,93);
    CHECK(cast.count>=game.living());
    for(int j=0;j<Rush::party_ticks;++j)
    {
      game.press(rs,0,j%2,true,target.x,target.y,93);
      game.step(rs,93);
    }
    CHECK(game.time==oldtime+1200 && game.mode==Rush::Play && game.score==oldscore+1000);
    CHECK(!rs.gifts && !rs.flying && !rs.hits);
    if(round>=3) CHECK(rs.target==4);
  }
  game.time=1;
  game.step(rs,93);
  CHECK(game.mode==Rush::Initials && game.records.rank==0);
  game.letter('S');game.letter('E');game.letter('R');
  CHECK(game.records.rows[0].name=="SER");
  christmas::Records table;
  for(int points:{400,200,600,500,100,300}) CHECK(table.insert(points,1));
  CHECK(!table.insert(199,2));
  for(int j=0;j<5;++j) CHECK(table.rows[j].score==600-100*j);
  // The ranking accepts fresh on-screen shots on the two buttons only.
  // Neither the shot that saved initials nor a held trigger can pick Exit.
  {
    Rush r;
    christmas::Sleigh s;
    r.mode=Rush::Ranking;
    r.score=750;
    auto shot=[&](int p,bool held,float x,float y,bool on=true) {
      return r.press(s,p,held,on,x,y,83);
    };
    CHECK(Rush::button_at(164,287)==Rush::Retry && Rush::button_at(332,287)==Rush::Exit);
    CHECK(Rush::button_at(248,287)==Rush::Outside && Rush::button_at(332,260)==Rush::Outside);
    CHECK(Rush::button_at(332,313)==Rush::Outside);
    shot(0,true,332,287);
    r.phase=40;
    shot(0,true,332,287);
    shot(0,false,332,287);
    shot(0,true,248,287);
    shot(0,false,248,287);
    shot(1,true,332,287,false);
    shot(1,false,332,287);
    CHECK(r.mode==Rush::Ranking && !r.sign_off && r.score==750);
    r.choice=Rush::Exit;
    CHECK(shot(0,true,164,287)==Gun::Silent);
    CHECK(r.mode==Rush::Play && r.time==3600 && r.score==0 && !r.sign_off);
    shot(0,true,164,287);
    CHECK(r.ammo[0].left==Rush::capacity);
    r.time=1;
    r.step(s,83);
    CHECK(r.mode==Rush::Ranking && r.choice==Rush::Retry);
    r.phase=40;
    CHECK(shot(1,true,332,287)==Gun::Silent);
    CHECK(r.mode==Rush::Farewell && r.sign_off);
    r.enter(s,83);
    CHECK(r.mode==Rush::Farewell && r.sign_off);
    r={}; r.mode=Rush::Ranking; r.phase=40; r.choice=Rush::Exit;
    r.enter(s,83);
    CHECK(r.mode==Rush::Farewell && r.sign_off);
  }
  game.mode=Rush::Ranking;
  game.phase=40;
  game.enter(rs,0);
  CHECK(game.mode==Rush::Play && game.score==0 && game.time==3600 && !game.cleared);
  CHECK(game.records.rows[0].name=="SER");
  // A final-tick hit saves the time. A miss alone costs no time.
  auto &last=game.actors.back();
  last.age=last.life-1;
  last.move();
  // Filtering and HD atlas settings survive leaving the mini-game.
  for(auto mode:{Rush::Off,Rush::Ready,Rush::Play,Rush::Party,Rush::Initials,Rush::Ranking,Rush::Farewell})
    for(float atlas:{0.f,4.f})
    {
      Rush view;
      view.mode=mode;
      float params[32]{};
      params[6]=atlas;
      params[9]=1.f;
      christmas::rush_view(view,params);
      CHECK(params[6]==(mode==Rush::Off ? atlas : -1.f));
      CHECK(params[9]==1.f && (params[18]>=0)==(mode!=Rush::Off && mode!=Rush::Farewell));
      if(mode==Rush::Party) CHECK(params[19]<=-1.f);
      if(mode==Rush::Ready || mode==Rush::Ranking || mode==Rush::Initials) CHECK(params[19]==-0.5f);
    }
  float look[32]{};
  look[17]=1.f;
  christmas::rush_view(game,look);
  uint32_t ring[2]{};
  std::memcpy(ring,look+20,sizeof ring);
  CHECK(look[17]==1.f && look[18]>=0 && !look[19]);
  CHECK(std::abs(float(ring[0]&65535)/16.f-512.f-last.x)<0.04f);
  CHECK(std::abs(float(ring[1]&1023)/8.f-last.size)<0.07f);
  CHECK((ring[1]>>20)>3900u);
  game.press(rs,0,false,true,0,0,0);
  game.press(rs,0,true,true,0,0,0);
  CHECK(game.time==3600 && !last.fall);
  game.press(rs,0,false,true,0,0,0);
  game.press(rs,0,true,true,last.x,last.y,0);
  game.step(rs,0);
  CHECK(last.fall && game.time==3599 && game.combo==1);
  // Simultaneous escapes each cost two seconds, once per actor.
  game.spawn(rs,0); game.spawn(rs,0);
  for(auto &a:game.actors) if(a.alive()) a.age=a.life-1;
  game.step(rs,0);
  CHECK(!game.living() && game.time==3598-240 && !game.combo);
  CHECK(game.loss_left==Rush::loss_ticks && game.loss_seconds==4);
  christmas::rush_view(game,look);
  CHECK(look[19]==1.f && !look[20] && !look[21]);
  CHECK(look[30]==game.shot_x && look[31]==game.shot_y);
  std::vector<int16_t> alert(christmas::Score::rate,0);
  game.sound(alert,0.25f);
  CHECK(*std::max_element(alert.begin(),alert.end())>500 && game.damage_fx==-1);
  CHECK(std::count_if(game.escapes.begin(),game.escapes.end(),
    [](const auto &e){return e.left>0;})==2);
  game.step(rs,0);
  CHECK(game.time==3597-240);
  game.next=Rush::pulse_ticks+Rush::loss_ticks+1;
  for(int j=0;j<Rush::pulse_ticks;++j) game.step(rs,0);
  christmas::rush_view(game,look);
  CHECK(look[19]==0.f && game.loss_left>0);
  for(int j=0;j<Rush::loss_ticks;++j) game.step(rs,0);
  CHECK(game.loss_left==0);
  // A penalty can end a game immediately, without negative time or a spawn.
  CHECK(!game.living());
  game.spawn(rs,0);
  for(auto &a:game.actors) if(a.alive()) a.age=a.life-1;
  game.next=1;
  game.time=90;
  game.step(rs,0);
  CHECK(game.time==0 && game.mode==Rush::Initials && !game.living());
  CHECK(game.loss_seconds==2);
  christmas::rush_view(game,look);
  CHECK(look[18]>=0 && look[19]==-0.5f);
  game.start(rs,0);
  CHECK(!game.loss_left && !game.loss_seconds && game.damage_fx==-1);
  for(const auto &e:game.escapes) CHECK(!e.left);
  game.mode=Rush::Off;

  // The sign-off covers the full frame, including wide margins. No
  // writes outside the front plane, with or without the menu logo.
  for(int side:{0,83,420})
  {
    const int width=496+side*2;
    std::vector<uint32_t> frame(384*width+2,0u);
    const christmas::Marquee card{{frame.data()+1+side,nullptr,width,side}};
    for(bool logo:{false,true})
    for(int tick:{0,Rush::farewell_ticks/2,Rush::farewell_ticks-1})
    {
      std::fill(frame.begin(),frame.end(),0u);
      christmas::farewell_card(card,tick,logo);
      CHECK(frame.front()==0 && frame.back()==0);
      // The yellow racer follows the sleigh. Both clear the picture
      // before the menu returns, even in the narrowest aspect ratio.
      const auto yellow=std::count(frame.begin()+1,frame.begin()+1+width*80,0xffffca00u);
      CHECK(tick==Rush::farewell_ticks/2 ? yellow>500 : yellow==0);
      CHECK(std::all_of(frame.begin()+1,frame.end()-1,[](uint32_t v){return (v>>24)==255;}));
    }
  }
  // Same car centre, different spoke phase, suspension and exhaust.
  {
    std::array<uint32_t,240*90> first{},second{};
    christmas::holiday_gt({first.data(),nullptr,240,0},140,40,0);
    christmas::holiday_gt({second.data(),nullptr,240,0},140,40,3);
    int spoke=0, body=0, smoke=0;
    for(int y=0;y<90;++y) for(int x=0;x<240;++x)
      if(first[y*240+x]!=second[y*240+x])
      {
        if(x<78) ++smoke;
        if(y<37 && x>90) ++body;
        if(std::abs(x-111)<6 && std::abs(y-50)<6) ++spoke;
      }
    CHECK(spoke && body && smoke);
  }
  // Separate music volume, buffer boundaries and an exact eight-beat loop.
  using christmas::Score;
  std::vector<int16_t> a(Score::duration*2), split(a);
  int p=0,q=0;
  Score::render(a.data(),Score::duration,p,true,1.f);
  Score::render(split.data(),997,q,true,1.f);
  Score::render(split.data()+1994,Score::duration-997,q,true,1.f);
  CHECK(p==0 && q==0 && a==split && *std::max_element(a.begin(),a.end())>1000);
  Score::render(split.data(),1024,q,false,0.f);
  CHECK(a==split && q==1024);
  std::vector<int16_t> sound(2*44100);
  santa.sounds.enter(1);
  santa.sounds.mix(sound,0.f);
  CHECK(std::all_of(sound.begin(),sound.end(),[](int v){return v==0;}));
  santa.sounds.enter(1);
  santa.sounds.mix(sound,1.f);
  int64_t left=0,right=0;
  for (size_t i=0; i<sound.size(); i+=2)
  {
    left+=std::abs(sound[i]); right+=std::abs(sound[i+1]);
  }
  CHECK(left>right && right>0);
  std::puts("Christmas hats, confetti, motion, both players, sleigh, snow, score, dance, encore and laugh OK");
}
