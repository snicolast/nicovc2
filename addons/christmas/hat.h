// Santa hats for the enemies in File 1. The add-on build calls this
// once per game list, before motion matching and presentation.
#pragma once
#include "gpu.h"
#include "session.h"
#include "game_state.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace christmas {

// The game swaps the mesh as the camera approaches and recedes, including
// during the entrance. Only these hood meshes share the same fit and shades.
constexpr bool hood(uint32_t model)
{
  switch (model)
  {
    case 0x8291ac: case 0x8a5600: case 0x8a72e8: case 0x8afa45: // close
    case 0x88fcbd: case 0x8e11f9: case 0x8eba78:               // middle
    case 0x88fee4: case 0x8e1420: case 0x8ebc9f:               // distant
      return true;
    default: return false;
  }
}
// The guys with sunglasses have a wider crown set further back than a hood.
// Only use their known heads, never the bystanders in the same scene.
constexpr bool sunglasses(uint32_t model)
{
  switch (model)
  {
    case 0x81629c: case 0x89899b: case 0x898cb2:
    case 0x829848: case 0x88eb02: case 0x88ed79:
    case 0x8a1fed: case 0x8e898d: case 0x8e8ca4:
    case 0x82b957:
      return true;
    default: return false;
  }
}

constexpr int red = 98, white = 32;   // File 1's polygon palette
constexpr int material = 31;          // Unused by the supported heads.
constexpr int sides = 7, pom_sides = 6;
constexpr uint32_t hat_faces = sides * 3 + pom_sides * 2;

template<class T = uint32_t>
inline T read(const uint8_t *p, uint32_t offset)
{
  T value;
  std::memcpy(&value, p + offset, sizeof value);
  return value;
}

inline bool active(const uint8_t *work)
{
  if (!work || session.mode==Session::Normal) return false;
  const auto word = [work](uint32_t address) { return read(work, address - 0x500000); };
  if ((word(vc2::STATE) & 255) != 8 || word(vc2::STAGE) != 0) return false;
  if (word(vc2::PLAYING[0]) != 1 && word(vc2::PLAYING[1]) != 1) return false;
  return true;
}

using Point = std::array<float, 3>;

// Local axes of this head: -Z up, +X towards the face, Y across it.
// The turn in the last ring folds the point out over one ear.
inline void append_hat(std::vector<scene::GpuFace> &faces, uint32_t first, float *box, bool wide)
{
  const auto face = [&](int color, Point a, Point b, Point c, Point d) {
    const bool quad = c != d;
    scene::GpuFace &g = faces.emplace_back();
    int j = 0;
    for (const Point &p : {a, b, c, d})
    {
      for (int k = 0; k < 3; k++)
      {
        g.corner[j][k] = p[k];
        box[k] = std::min(box[k], p[k]);
        box[k + 3] = std::max(box[k + 3], p[k]);
      }
      g.corner[j++][3] = 1.f;
    }
    // Same cross product as scene.vert. Cloth is visible on both sides.
    for (int k = 0; k < 3; k++)
    {
      const int s = (k + 1) % 3, t = (k + 2) % 3;
      g.normal[k] = (a[s] - b[s]) * (c[t] - b[t]) - (a[t] - b[t]) * (c[s] - b[s]);
    }
    const float len = std::hypot(g.normal[0], g.normal[1], g.normal[2]);
    for (int k = 0; k < 3; k++) g.normal[k] /= len;
    g.header[3] = color << 6;
    // Matte cloth, two-sided, nearest sort depth, visible.
    g.attr = (material << 18) | (1 << 17) | (1 << 10) | (1 << 8) | int(quad);
    g.depth_from = int32_t(faces.size() - first - 1);
  };
  const float centre = wide ? 0.016f : 0.029f;
  const float rx = wide ? 0.108f : 0.097f, ry = wide ? 0.100f : 0.086f;
  std::array<Point, sides> cuff, rim, bend;
  for (int i = 0; i < sides; ++i)
  {
    const float angle = float(i) * (6.2831853f / sides);
    const float x = std::cos(angle), y = std::sin(angle);
    cuff[i] = {centre + rx*x, ry*y, (wide ? -0.171f : -0.177f) - 0.007f*x};
    rim[i]  = {centre + (rx - 0.004f)*x, (ry - 0.004f)*y, -0.222f - 0.007f*x};
    bend[i] = {0.022f + 0.056f*x, 0.038f + 0.025f*y, -0.293f + 0.047f*y};
  }
  const Point tip = {0.038f, 0.128f, -0.245f};
  for (int i = 0; i < sides; ++i)
  {
    const int j = (i + 1) % sides;
    face(white, cuff[i], cuff[j], rim[j], rim[i]);
    face(red, rim[i], rim[j], bend[j], bend[i]);
    face(red, bend[i], bend[j], tip, tip);
  }
  const auto puff = [&](int i) {
    const float a = float(i) * (6.2831853f / pom_sides);
    return Point{tip[0], tip[1] + 0.041f*std::cos(a), tip[2] + 0.041f*std::sin(a)};
  };
  for (int i = 0; i < pom_sides; ++i)
    for (const float r : {-0.040f, 0.040f})
    {
      const Point pole = {tip[0] + r, tip[1], tip[2]};
      face(white, puff(i), puff((i + 1) % pom_sides), pole, pole);
    }
}

inline uint32_t cloth_setup(scene::DrawList &list, scene::Setup cloth)
{
  // Keep luminance out of the special-effect range of the game's colour LUT.
  cloth.shade[material] = {61.f, 64.f, 0, 0.f};
  list.setups.push_back(cloth);
  return uint32_t(list.setups.size() - 1);
}

// A reticle and impact sprites can be centred on the exact same neck
// pivot. Only consider a local head-sized mesh, with -Z pointing up.
inline bool head_shape(const float *b)
{
  return b[0] > -0.15f && b[0] < -0.03f && b[3] > 0.08f && b[3] < 0.16f &&
         b[1] > -0.12f && b[1] < -0.04f && b[4] > 0.04f && b[4] < 0.12f &&
         b[2] > -0.30f && b[2] < -0.18f && b[5] > 0.01f && b[5] < 0.11f;
}

inline bool enemy_role(uint32_t role)
{
  // Actor + 0xc90 in File 1. The same head also appears on background
  // extras (0x10) and hostages (0x10000), even in active wave slots.
  return role == 1 || role == 4 || role == 8 || role == 0x40;
}

// Reuse the game's per-video look cache. Real entries always have a ROM
// model in field 0. Zero reserves a separate range for these visual copies.
// A fresh scene gets the original ranges again. Never change an existing
// GPU face, even when the same model occurs elsewhere in the same game.
template<class Parts, class Looks, class Wear>
void dress(scene::DrawList &list, Parts &parts, std::vector<scene::GpuFace> &faces, Looks &looks,
           Wear wear)
{
  for (size_t i = 0; i < list.instances.size() && i < parts.size(); ++i)
  {
    auto &in = list.instances[i];
    auto &part = parts[i];
    if (in.tag || !in.in_rom() || !part.faces) continue;
    const bool dedicated = hood(in.model) || sunglasses(in.model);
    if (!dedicated && !head_shape(part.box)) continue;
    if (in.setup >= list.setups.size() || part.first_face > faces.size() ||
        part.faces > faces.size() - part.first_face) continue;
    const bool wide = sunglasses(in.model) ||
                      (!dedicated && (part.box[0] < -0.065f || part.box[4] > 0.08f));
    if (!wear(in, dedicated, wide)) continue;
    in.setup = cloth_setup(list, list.setups[in.setup]);

    const scene::GpuLookKey key{0, in.model, part.first_face, part.faces, 0};
    const auto [where, fresh] = looks.try_emplace(key);
    auto &look = where->second;
    if (fresh)
    {
      look.first_face = uint32_t(faces.size());
      look.faces = part.faces + hat_faces;
      std::copy_n(part.box, 6, look.box);
      faces.resize(faces.size() + part.faces);
      std::copy_n(faces.data() + part.first_face, part.faces, faces.data() + look.first_face);
      append_hat(faces, look.first_face, look.box, wide);
    }
    part.first_face = look.first_face;
    part.faces = look.faces;
    std::copy_n(look.box, 6, part.box);
  }
}


// Same camera and ten actor records as runtime/debug_jump.cpp. All addresses
// here are offsets in the 1 MiB work RAM. Do not write to the game.
struct Camera
{
  Point eye;
  float cy, sy, cp, sp, focus;
  explicit Camera(const uint8_t *w)
  {
    constexpr float rad = 6.2831853f / 65536.f;
    const float yaw = read<int16_t>(w, 0x6092)*rad, pitch = read<int16_t>(w, 0x6090)*rad;
    cy = std::cos(yaw); sy = std::sin(yaw);
    cp = std::cos(pitch); sp = std::sin(pitch);
    focus = read<float>(w, 0x6044);
    std::memcpy(eye.data(), w + 0x6054, 12);
  }
  Point turn(Point a) const
  {
    const float z = sy*a[0] + cy*a[2];
    return {cy*a[0] - sy*a[2], cp*a[1] - sp*z, sp*a[1] + cp*z};
  }
  Point unturn(Point a) const
  {
    const float z = -sp*a[1] + cp*a[2];
    return {cy*a[0] + sy*z, cp*a[1] + sp*a[2], -sy*a[0] + cy*z};
  }
  Point view(Point a) const
  {
    for (int k = 0; k < 3; ++k) a[k] -= eye[k];
    return turn(a);
  }
};

struct Flight
{
  uint64_t key = 0;
  uint32_t start = 0;
  scene::Instance head{};
  scene::Setup cloth{};
  Point centre{}, right{}, forward{};
  std::array<Point, 3> axes{};
  bool wide = false;
  float side = 1.f;
  static constexpr Point pivot{0.028f, 0.016f, -0.232f};

  void launch(const Camera &cam, const scene::Instance &in, const scene::Setup &setup,
              uint32_t frame, int slot)
  {
    key = 0x584d000000000000ull | (uint64_t(frame) << 8) | uint64_t(slot);
    start = frame;
    head = in;
    cloth = setup;
    side = (slot ^ frame) & 1 ? 1.f : -1.f;
    right = {cam.cy, 0.f, -cam.sy};
    forward = {cam.sy, 0.f, cam.cy};
    const auto column = [&](int i) {
      return cam.unturn({in.matrix[i], in.matrix[i+1], in.matrix[i+2]});
    };
    centre = column(9);
    for (int k = 0; k < 3; ++k) centre[k] += cam.eye[k];
    for (int i = 0; i < 3; ++i)
    {
      axes[i] = column(3*i);
      for (int k = 0; k < 3; ++k) centre[k] += axes[i][k]*pivot[i];
    }
  }

  // Spin around the cloth, not around the neck, and integrate in world
  // coordinates so camera movement and zoom don't drag the hat with them.
  bool place(const Camera &cam, uint32_t frame, scene::Instance &out) const
  {
    const float t = float(frame - start) / 57.52f;
    if (!key || t >= 1.08f || !(cam.focus > 0.f)) return false;
    out = head;
    out.focus[0] = out.focus[1] = cam.focus;
    const float angle = -side * 9.6f*t, c = std::cos(angle), s = std::sin(angle);
    const float scale = std::min(1.f, (1.08f - t)*6.f);
    Point pos = centre;
    for (int k = 0; k < 3; ++k)
      pos[k] += t * (side*1.45f*right[k] - 1.75f*forward[k]);
    pos[1] += (4.3f - 5.5f*t)*t;
    for (int i = 0; i < 3; ++i)
    {
      const Point &a = axes[i];
      const float x = right[0]*a[0] + right[2]*a[2];
      Point v = a;
      for (int k = 0; k < 3; ++k) v[k] += ((c - 1.f)*x - s*a[1])*right[k];
      v[1] = s*x + c*a[1];
      for (int k = 0; k < 3; ++k) { v[k] *= scale; pos[k] -= v[k]*pivot[i]; }
      const Point axis = cam.turn(v);
      std::copy_n(axis.data(), 3, out.matrix + 3*i);
    }
    const Point origin = cam.view(pos);
    std::copy_n(origin.data(), 3, out.matrix + 9);
    return origin[2] > 0.5f;
  }
};

// The scene path tests a moving object's box for continuity. Without whole()
// it can silently take a nearby object's transform as its previous pose.
// The hat should never get a vote in the camera's rotation.
template<class Motion>
uint32_t track_flight(Motion &motion, const float *box, uint32_t count)
{
  const auto id = motion.object();
  motion.whole(id, count, box);
  motion.weigh(id, 0);
  return id;
}

// Each strip has a fixed mesh and its own motion history. Reconstruct the
// trajectory from board time, even if the display renders extra pictures.
struct Confetti
{
  static constexpr int count = 24;
  static constexpr int colours[] = {red, 294, white, 242}; // green, gold in File 1
  static constexpr float box[6] = {-0.018f, -0.035f, 0, 0.018f, 0.035f, 0};
  uint32_t start = 0;
  uint64_t key = 0;
  scene::Instance source{};
  Point origin{}, right{}, forward{};

  void pop(const Camera &cam, const scene::Instance &in, Point neck, uint32_t frame, int index)
  {
    start = frame;
    key = 0x4346000000000000ull | (uint64_t(frame) << 10) | uint64_t(index*64);
    source = in;
    source.first_polygon = source.polygons = 0;
    origin = neck;
    right = {cam.cy, 0.f, -cam.sy};
    forward = {cam.sy, 0.f, cam.cy};
  }

  static void paper(scene::GpuFace &g, int color)
  {
    for (int i = 0; i < 4; ++i)
    {
      g.corner[i][0] = box[i == 1 || i == 2 ? 3 : 0];
      g.corner[i][1] = box[i >= 2 ? 4 : 1];
      g.corner[i][3] = 1.f;
    }
    g.normal[2] = -1.f;
    g.header[3] = color << 6;
    g.attr = (material << 18) | (1 << 17) | (1 << 10) | (1 << 8) | 1;
    g.depth_from = 0;
  }

  bool place(const Camera &cam, float t, int i, scene::Instance &in) const
  {
    const float phase = 2.399963f*i + float(start % 31)*0.21f;
    const float life = 0.73f + 0.027f*((i*7) % 17);
    if (t >= life) return false;
    const float drift = (1.f - std::exp(-3.6f*t))*0.28f;
    const float spread = 1.7f + 0.23f*((i*3)%11);
    const float x = std::cos(phase)*spread*drift + 0.055f*std::sin(phase + 10.f*t);
    const float z = (1.85f*std::sin(phase) - 1.65f)*drift - 0.16f;
    Point p = origin;
    for (int k = 0; k < 3; ++k) p[k] += x*right[k] + z*forward[k];
    p[1] += (1.8f + 0.32f*((i*13)%16))*drift - 1.8f*t - 0.10f;
    p = cam.view(p);
    if (!(p[2] > 0.5f)) return false;
    in = source;
    in.focus[0] = in.focus[1] = cam.focus;
    std::copy_n(p.data(), 3, in.matrix + 9);
    const float spin = phase + ((i & 1) ? -1.f : 1.f)*(3.f + i%5)*t;
    const float tilt = 1.29f*std::sin(phase + 4.4f*t);
    const float c = std::cos(spin), s = std::sin(spin), a = std::cos(tilt), b = std::sin(tilt);
    const float size = (0.76f + 0.1f*(i%5))*std::min(1.f, (life-t)*6.f);
    const float axes[] = {c*a, s*a, b, -s, c, 0.f, -c*b, -s*b, a};
    for (int j = 0; j < 9; ++j) in.matrix[j] = axes[j]*size;
    return true;
  }

  template<class Parts, class Looks, class Motion>
  void draw(const Camera &cam, uint32_t tick, scene::DrawList &list, Parts &parts,
            std::vector<scene::GpuFace> &faces, Looks &looks, Motion motion)
  {
    if (!key) return;
    const float t = float(tick-start)/57.52f;
    if (t >= 1.17f) { key = 0; return; }
    if (source.window >= list.windows.size() || !(cam.focus > 0.f)) return;
    size_t at = list.instances.size();
    while (at && list.instances[at-1].window != source.window) --at;
    if (!at) return;
    const auto [where, fresh] = looks.try_emplace(scene::GpuLookKey{0, 0, 0, 0, 2});
    auto &look = where->second;
    if (fresh)
    {
      look.first_face = uint32_t(faces.size());
      look.faces = 4;
      for (int colour : colours) paper(faces.emplace_back(), colour);
    }
    const uint32_t setup = uint32_t(list.setups.size());
    list.setups.emplace_back().shade[material] = {25.f, 100.f, 0, 0.f};
    for (int i = 0; i < count; ++i)
    {
      scene::Instance in;
      if (!place(cam, t, i, in)) continue;
      in.setup = setup;
      const auto object = motion(key + i, in, box, 1);
      if (tick == start) continue;
      typename Parts::value_type part{};
      part.first_face = look.first_face + i%4;
      part.faces = 1;
      part.object = object;
      std::copy_n(box, 6, part.box);
      list.instances.insert(list.instances.begin() + at, in);
      parts.insert(parts.begin() + at, part);
      ++at;
    }
  }
};

struct Holiday
{
  struct Actor { bool down = false; Flight hat; };
  std::array<Actor, 10> actors{};
  std::array<Confetti, 3> bursts{};
  size_t next_burst = 0;
  const uint8_t *previous = nullptr;
  uint32_t last = 0, kills = 0, area = 0;

  template<class Parts, class Looks, class Motion>
  void frame(const uint8_t *work, uint32_t tick, scene::DrawList &list, Parts &parts,
             std::vector<scene::GpuFace> &faces, Looks &looks, Motion motion)
  {
    if (list.instances.size() != parts.size()) return;
    constexpr uint32_t score = vc2::GANGSTERS + vc2::OF_GAME - 0x500000;
    const uint32_t total = read(work, score) + read(work, score + 4);
    const uint32_t here = read(work, 0x2014);
    if (work != previous || tick != last + 1 || here != area || total < kills)
    {
      actors = {};
      bursts = {};
      next_burst = 0;
      kills = total;
    }
    previous = work;
    last = tick;
    area = here;
    const bool scored = total > kills;
    kills = total;
    const Camera cam(work);
    const uint32_t base = read(work, 0x800) - 0x500000u;
    const bool valid = base <= 0x100000 - 10*0x1000 && !(base & 3);
    std::array<Point, 10> heads{};
    std::array<bool, 10> enemy{}, released{};
    for (int i = 0; i < 10; ++i)
    {
      Actor &actor = actors[i];
      if (!valid) { actor.down = false; continue; }
      const auto *o = work + base + i*0x1000;
      if (!(read(o, 0) & 0x80000000u)) { actor.down = false; continue; }

      enemy[i] = enemy_role(read(o, 0xc90));
      if (!enemy[i]) { actor.down = false; continue; }
      // Part 2 is the neck pivot across detail levels (0x260 + 2*0x30).
      heads[i] = cam.view(read<Point>(o, 0x2c0));
      // The hit record clears partway through some falls. Latch the loss of
      // the hat until the game recycles this actor, even if the body blinks.
      const bool falling = read(o, 0xc88) == 0 && read<uint16_t>(o, 0xea8) == 2 &&
                           read(o, 0xec0) == 1;
      if (read(o, 0xc88) == 1) actor.down = false;
      if (scored && falling && !actor.down)
      {
        released[i] = true;
        actor.down = true;
      }
    }

    dress(list, parts, faces, looks, [&](const scene::Instance &in, bool dedicated, bool wide) {
      for (int i = 0; i < 10; ++i)
      {
        Actor &actor = actors[i];
        if (!enemy[i]) continue;
        // Match in camera space, never by draw order, model ID or target ring.
        const auto &p = heads[i];
        if (!(std::abs(p[0] - in.matrix[9]) < 0.01f && std::abs(p[1] - in.matrix[10]) < 0.01f &&
              std::abs(p[2] - in.matrix[11]) < 0.01f)) continue;
        if (!actor.down) return true;
        if (released[i] && in.window < list.windows.size())
        {
          const auto neck = read<Point>(work, base + i*0x1000 + 0x2c0);
          bursts[next_burst].pop(cam, in, neck, tick, i);
          next_burst = (next_burst + 1) % bursts.size();
          actor.hat.wide = wide;
          actor.hat.launch(cam, in, list.setups[in.setup], tick, i);
          released[i] = false;
          // This last attached frame still has the head's previous transform.
          // Also record the launch pose below so the first free frame has it.
          return true;
        }
        return false;
      }
      // The original hood and sunglasses meshes also occur during
      // scripted entrances before the actor becomes an active enemy.
      return dedicated;
    });

    for (auto &actor : actors)
    {
      auto &hat = actor.hat;
      scene::Instance in;
      if (!hat.key) continue;
      if (!hat.place(cam, tick, in)) continue;
      if (in.window >= list.windows.size()) continue;
      size_t at = list.instances.size();
      while (at && list.instances[at-1].window != in.window) --at;
      if (!at) continue;
      // One flying mesh per fit, with no head faces.
      const bool wide = hat.wide;
      const auto [where, fresh] = looks.try_emplace(scene::GpuLookKey{0, 0, 0, 0, uint64_t(wide)});
      auto &look = where->second;
      if (fresh)
      {
        look.first_face = uint32_t(faces.size());
        look.faces = hat_faces;
        std::copy_n(Flight::pivot.data(), 3, look.box);
        std::copy_n(Flight::pivot.data(), 3, look.box + 3);
        append_hat(faces, look.first_face, look.box, wide);
      }
      const auto object = motion(hat.key, in, look.box, hat_faces);
      if (tick == hat.start) continue; // registered above, already visible on the head
      in.setup = cloth_setup(list, hat.cloth);
      in.first_polygon = in.polygons = 0;
      typename Parts::value_type part{};
      part.first_face = look.first_face;
      part.faces = look.faces;
      std::copy_n(look.box, 6, part.box);
      part.object = object;
      list.instances.insert(list.instances.begin() + at, in);
      parts.insert(parts.begin() + at, part);
    }
    for (auto &burst : bursts) burst.draw(cam, tick, list, parts, faces, looks, motion);
  }
};

} // namespace christmas
