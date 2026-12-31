#version 450
// SCENE DRAWN: the 3D layer from the models and the frame's objects (src/scene/gpu.h), not from
// polygons the CPU placed. Eighteen vertices a face (the fan of the most corners its window's
// four sides can cut it into, 8; the triangles it does not need are empty), one draw an object.
// Each vertex works its whole face out as the board does: the geometrizer's arithmetic
// (scene/board.cpp: place, light, texture detail) and the rasterizer's (model2_3d_process_polygon:
// what is left out, its depth for the sort, its cut by the window), then what
// Model2Video::export_polygons adds for the PC picture. poly.frag (its SCENE variants) paints it.
struct Face { vec4 p[4]; vec4 n; ivec4 th; ivec4 uv[2]; ivec4 k; };   // k: attribute, depth_from, tag, flags
// m: the matrix's columns, w: lens x, lens y, texture detail, normals' scale; light.w: the depth before it
// a: first face, faces, setup, mode; b: window, flags, sort setting, faces before it in its window; c: centre, lens for the camera's space
// band: no pixel of it from x to y (wide screen); z: its faces' shares of its shadow (see Frame)
// side, side_z: its window's left, right, top and bottom as planes through the eye (the normal's x or y, and z)
// was, to: its motion between two lists, matrices by rows from the model's point to a corner through
// the lens; more: the lens for the camera's space of the list before, which motion (MOVES_*), and
// how much of a shadow it casts; inside.x: not 0, a hollow model seen from outside (SEEN INSIDE):
// its one-sided faces are drawn from behind too, at that sort depth, its farthest corner's
struct Instance { vec4 m[4]; vec4 light; vec4 flash; ivec4 a; ivec4 b; ivec4 vp; vec4 c; ivec4 band; vec4 side; vec4 side_z;
                  vec4 was[3]; vec4 to[3]; vec4 more; vec4 inside; };
layout(std430, set = 1, binding = 0) readonly buffer Faces { Face faces[]; };
layout(std430, set = 1, binding = 1) readonly buffer Instances { Instance instances[]; };
// 0: fit, wide, the HUD's shift, the z clip; 1: the world's up, COCKPIT; 2, 3: the HUD's boxes;
// 4: HD HUD textures, the screen's x and y offsets, faces a sort depth; 5: SUN, its light and 1 when
// there is one; 6: the sun's share of the light, and what it makes of a texture's ambient (times
// this, plus its diffuse times this) and of an unlit one in shadow; 7: the world's up of the list
// before, and 1 when the game's dotted shadows are left out;
// from 8 on 40 a light setup (32 shades, 8 x 4 detail factors); after them, under the ceiling's
// lamps (SUN indoors), each face's share of its object's shadow (Instance band.z - 1: its first)
layout(std430, set = 1, binding = 2) readonly buffer Frame { vec4 frame[]; };
// 1024 colours, the detail table's 0x8000 bytes, the HD HUD's textures (header words, entry)
layout(std430, set = 1, binding = 3) readonly buffer Tables { uint tables[]; };
// (poly.frag's, and) sc.x: 1 only the checkered faces (ALPHA BLENDING's passes), 2 only the scene's
// see-through textures' (SMOOTH CUTOUTS: their edges, blended over the picture), 3 what casts a
// shadow, seen from the sun (m0, m1, m2: the shadow map's matrix; shadow.frag); sc.y: MOTION
// SMOOTH, the picture's part of the way from the previous list to this one (1: this list's own)
layout(push_constant) uniform Push { float scale; float hud_k; float hud_w; float smooth_checker;
                                     float shadow; float shadow_k; float texel; float pad; vec4 m0, m1, m2; vec4 fx; vec4 rd; vec4 sc; } u;
layout(location = 0) flat out ivec4 f_hdr; layout(location = 1) flat out ivec4 f_vp; layout(location = 2) out vec2 s_uv;
layout(location = 3) flat out int f_hud;
layout(location = 4) out vec3 s_view; layout(location = 5) flat out int f_sun;
layout(location = 6) flat out float f_key; layout(location = 7) flat out ivec2 f_band;
layout(location = 8) flat out int f_tie;           // REAL DEPTH's ties (poly.frag): how much nearer in the board's order, 0 never
// REAL DEPTH between pieces (poly.frag): the faces that share one depth for the board's sort (a
// face and those "as the polygon before" after it: what the model lays on it) are one group
layout(location = 9) flat out int f_group;

const int FACE_VERTICES = 18;                                     // (vk_renderer.h)
const int GROUPS = 16384;                                         // (scene::GpuInstance::GROUPS)
const float TINY = 1.17549435e-38;                                // (the rasterizer adds it to a depth it divides by)
const int FRAME_HEAD = 8, SETUP = 40, COLORS = 1024, DETAIL = 0x2000;
const int SCENE_WINDOW = 1, HUD_WINDOW = 2, SUN_WINDOW = 4, GONE = 16, STACKED = 32, STACK_SHIFT = 8;   // Instance flags
const int MOVES_BETWEEN = 1, MOVES_STEADY = 2, SHADOW_BETWEEN = 3;   // Instance more.z (scene::GpuInstance::motion)
const int SCENE = 0x400, UNLIT = 0x800, REAL = 1 << 24, U_EVEN = 1 << 25, V_EVEN = 1 << 26;   // GpuVertex::sun
const float REAL_SCALE = 1.0 / 1048576.0;                         // (poly.frag's)
const vec3 WORLD_LIGHT = vec3(0.5774, -0.5774, 0.5774);           // the game's own light, the same in every stage
// SUN indoors (model2_video.h): the game's light inside, the sun's share under which the lamps
// light and over which its shadows are whole, a floor's normal along up, a lamp's shade
const float INDOOR_LIGHT = 0.7, LAMPS_BELOW = 0.2, SUN_SHADOWS_WHOLE = 0.4, LAMP_FLOOR = 0.8, LAMP_SHADE = 0.6;

// a number as the geometrizer hands it to the rasterizer: 24 of its 32 bits
float cut(float v) { return intBitsToFloat(floatBitsToInt(v) & ~0xff); }

vec3 place(vec3 p, Instance o)
{
  precise vec3 r;
  r.x = (p.x * o.m[0].x) + (p.y * o.m[1].x) + (p.z * o.m[2].x) + o.m[3].x;
  r.y = (p.x * o.m[0].y) + (p.y * o.m[1].y) + (p.z * o.m[2].y) + o.m[3].y;
  r.z = (p.x * o.m[0].z) + (p.y * o.m[1].z) + (p.z * o.m[2].z) + o.m[3].z;
  return r;
}

// the face's depth for the board's sort, by its attribute: its nearest or its farthest corner
float sort_depth(Face f, Instance o)
{
  int from = (f.k.x >> 10) & 3;
  if (from == 3) return 1e10;
  float z0 = cut(place(f.p[0].xyz, o).z), z1 = cut(place(f.p[1].xyz, o).z), z2 = cut(place(f.p[2].xyz, o).z);
  float z3 = (f.k.x & 1) != 0 ? cut(place(f.p[3].xyz, o).z) : z2;
  return from == 1 ? min(min(z0, z1), min(z2, z3)) : max(max(z0, z1), max(z2, z3));
}

// Model2Video::float_to_zval: the 16 bits the board sorts by, and `fine` more of the same depth
// (a face of the board's 16 is that times 1 << fine, in the middle of those it rounds to)
int sort_key(float z, int adjust, int fine)
{
  int fpint = floatBitsToInt(z);
  int exponent = ((fpint >> 23) & 0xff) - ((adjust >> 23) & 0xff);
  int mantissa = fpint & 0x7fffff;
  mantissa += 0x400 >> fine;
  if (mantissa > 0x7fffff) { exponent++; mantissa = (mantissa & 0x7fffff) >> 1; }
  mantissa >>= 11 - fine;
  if (fpint < 0) return 0;
  if (exponent < -12) return 0;
  if (exponent < 0) return (mantissa | (0x1000 << fine)) >> -exponent;
  if (exponent < 15) return ((exponent + 1) << (12 + fine)) | mantissa;
  return (0x10000 << fine) - 1;
}
// as many more bits as fit with the faces of a window (frame[4].w) under the order's keys (Model2Video::ORDER_KEYS)
int fine_bits(int per_depth)
{
  int room = 16128 / max(per_depth, 1);
  return room >= 16 ? 4 : room >= 8 ? 3 : room >= 4 ? 2 : room >= 2 ? 1 : 0;
}

void none()                                        // a face, or a triangle of its fan, left out: its vertices at one place
{
  gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
}

void main()
{
  Instance o = instances[gl_InstanceIndex];
  int fi = gl_VertexIndex / FACE_VERTICES, vi = gl_VertexIndex % FACE_VERTICES;
  Face f = faces[fi];
  int attr = f.k.x, mode = o.a.w;
  int th0 = f.th.x, th2 = f.th.z;
  bool quad = (attr & 1) != 0, checker = (th0 & 0x8000) != 0;
  int corners = quad ? 4 : 3;
  f_hdr = ivec4(0); f_vp = o.vp; s_uv = vec2(0.0); f_hud = 0; s_view = vec3(0.0); f_sun = 0; f_key = 0.0; f_band = o.band.xy; f_tie = 0; f_group = 0;

  // ---- the geometrizer (scene/board.cpp) ----
  vec2 focus = vec2(o.m[0].w, o.m[1].w);
  vec3 P[4], S[4];                                 // before the camera; through the lens, as the rasterizer gets them
  for (int i = 0; i < 4; i++)
  {
    P[i] = place(f.p[i].xyz, o);
    precise float sx = P[i].x * focus.x, sy = P[i].y * focus.y;
    S[i] = vec3(cut(sx), cut(sy), cut(P[i].z));
  }
  precise vec3 n;
  if ((mode & 2) != 0)                             // the face's own, from its first three corners as placed
  {
    precise vec3 a = P[0] - P[1], b = P[2] - P[1];
    n.x = (a.y * b.z) - (a.z * b.y);
    n.y = (a.z * b.x) - (a.x * b.z);
    n.z = (a.x * b.y) - (a.y * b.x);
    precise float len = sqrt((n.x * n.x) + (n.y * n.y) + (n.z * n.z));
    if (len != 0.0)
    {
      precise float oon = 1.0 / len;
      n.x *= oon; n.y *= oon; n.z *= oon;
    }
  }
  else                                             // the model's, turned with it
  {
    n.x = (f.n.x * o.m[0].x) + (f.n.y * o.m[1].x) + (f.n.z * o.m[2].x);
    n.y = (f.n.x * o.m[0].y) + (f.n.y * o.m[1].y) + (f.n.z * o.m[2].y);
    n.z = (f.n.x * o.m[0].z) + (f.n.y * o.m[1].z) + (f.n.z * o.m[2].z);
    if (o.m[3].w != 1.0) { n.x *= o.m[3].w; n.y *= o.m[3].w; n.z *= o.m[3].w; }
  }
  // STEADY LIGHT: an explosion's light only adds to the world's (Model2Video::geo_object_data)
  bool flash = o.flash.w != 0.0;
  // SUN: the world's light replaced by the sun's, and the ambient of what it lights with it
  bool world = abs(o.light.x - WORLD_LIGHT.x) < 0.01 && abs(o.light.y - WORLD_LIGHT.y) < 0.01 && abs(o.light.z - WORLD_LIGHT.z) < 0.01;
  bool sunlit = frame[5].w != 0.0 && (world || flash);

  // ---- SUN shadows, the map's pass: every face the sun lights casts one (Model2Video's casters:
  // neither checkered, the game's own dotted shadows, nor see-through), those the rasterizer leaves
  // out too: out of the picture, behind the camera, facing away. In the camera's space, between two
  // lists that far from where it was, seen from the sun ----
  if (u.sc.x > 2.5)
  {
    float casts = o.more.w;
    if (!(casts > 0.0) || !(sunlit || (o.b.y & GONE) != 0) || ((attr >> 8) & 3) == 0 || (th0 & 0xa000) != 0) { none(); return; }
    int of_fan = vi / 3;
    if (of_fan + 2 >= corners) { none(); return; }
    if (focus.x == 0.0 || focus.y == 0.0) { none(); return; }
    vec3 at[4];                                    // (as the rasterizer has them, and the faces they shade: s_view)
    for (int i = 0; i < 4; i++) at[i] = vec3(S[i].x / focus.x, S[i].y / focus.y, S[i].z);
    if (o.band.z > 0)                              // SUN indoors: the ceiling, where the lamps are, casts none (Model2Video::fade_objects)
    {
      int share_at = o.band.z - 1 + (fi - o.a.x);
      casts *= frame[share_at >> 2][share_at & 3];
      if (!(casts > 0.0)) { none(); return; }
    }
    if (int(o.more.z) == MOVES_STEADY)             // (STEADY COCKPIT: where the picture has it)
    {
      float s = clamp(u.sc.y, 0.0, 1.0);
      for (int i = 0; i < 4; i++)
      {
        vec4 p = vec4(f.p[i].xyz, 1.0);
        vec3 a = vec3(dot(o.was[0], p), dot(o.was[1], p), dot(o.was[2], p)), c = vec3(dot(o.to[0], p), dot(o.to[1], p), dot(o.to[2], p));
        a += (c - a) * s;
        at[i] = vec3(a.x / focus.x, a.y / focus.y, a.z);
      }
    }
    else if ((int(o.more.z) == MOVES_BETWEEN || int(o.more.z) == SHADOW_BETWEEN) && u.sc.y < 1.0 && o.more.x != 0.0 && o.more.y != 0.0)
      for (int i = 0; i < 4; i++)
      {
        vec4 p = vec4(f.p[i].xyz, 1.0);
        vec3 a = vec3(dot(o.was[0], p) / o.more.x, dot(o.was[1], p) / o.more.y, dot(o.was[2], p));
        at[i] = a + (at[i] - a) * u.sc.y;
      }
    vec4 p = vec4(at[vi % 3 == 0 ? 0 : of_fan + vi % 3], 1.0);
    f_key = casts;
    gl_Position = vec4(dot(u.m0, p), dot(u.m1, p), dot(u.m2, p), 1.0);
    return;
  }

  vec3 light = sunlit ? frame[5].xyz : flash ? WORLD_LIGHT : o.light.xyz;
  precise float dotl = (n.x * light.x) + (n.y * light.y) + (n.z * light.z);
  precise float dotp = (n.x * P[2].x) + (n.y * P[2].y) + (n.z * P[2].z);
  bool behind = !(dotp >= 0.0);
  int setup = FRAME_HEAD + o.a.z * SETUP;
  vec4 shade = frame[setup + ((attr >> 18) & 31)];   // diffuse, ambient, specular scale, specular control
  float game_ambient = shade.y;
  if (sunlit && shade.x > 0.0) shade.y = shade.y * frame[6].y + shade.x * frame[6].z;
  precise float lit = (dotl * dotp) < 0.0 ? 0.0 : abs(dotl);
  precise float luminance;
  int control = int(shade.w);
  if ((mode & 1) != 0)
  {
    precise float specular = ((2.0 * dotl) * n.z) - light.z;
    if (specular < 0.0) specular = 0.0;
    if (control == 0) specular = 0.0;
    if ((control >> 1) != 0) specular *= specular;
    if ((control >> 2) != 0) specular *= specular;
    if (((control + 1) >> 3) != 0) specular *= specular;
    specular *= shade.z;
    luminance = (lit * shade.x) + shade.y + specular;
  }
  else luminance = (lit * shade.x) + shade.y;
  float unclamped = luminance;                     // HDR LIGHTING: the light past the board's white
  luminance = clamp(luminance, 0.0, 255.0);
  float flashed = 0.0;
  if (flash)
  {
    float fl = dot(n, o.flash.xyz);
    flashed = clamp((fl * dotp < 0.0 ? 0.0 : abs(fl)) * shade.x + shade.y, 0.0, 255.0);
    luminance = max(luminance, flashed);
  }
  int light_past = shade.x > 0.0 ? int(clamp(max(unclamped, luminance), 0.0, 4095.0)) : -2;   // (polygon::light; -2 unlit)
  // SUN shadows: its light in the sun's shadow (polygon::shade)
  // (what the game does not light, diffuse 0, shines on its own: no shadow on it; Model2Video::Sun)
  int in_shade = sunlit ? int(shade.x > 0.0 ? clamp(shade.y, 0.0, 255.0) : luminance) : -1;
  if (sunlit && frame[6].x < 1.0 && shade.x > 0.0)   // SUN indoors (Model2Video::sun_fade): towards the game's own light; not the unlit
  {
    float wl = dot(n, WORLD_LIGHT);
    float game = (wl * dotp < 0.0 ? 0.0 : abs(wl)) * shade.x + game_ambient;
    if ((mode & 1) != 0 && control != 0)
    {
      float specular = max(0.0, (2.0 * wl) * n.z - WORLD_LIGHT.z);
      if ((control >> 1) != 0) specular *= specular;
      if ((control >> 2) != 0) specular *= specular;
      if (((control + 1) >> 3) != 0) specular *= specular;
      game += specular * shade.z;
    }
    game *= INDOOR_LIGHT;
    float game_light = max(game, 0.0);
    game = clamp(game, 0.0, 255.0);
    if (flash) game = max(game, flashed);
    float share = frame[6].x, sun_lum = luminance;
    float k = clamp((share - LAMPS_BELOW) / (SUN_SHADOWS_WHOLE - LAMPS_BELOW), 0.0, 1.0), e = share * k * k * (3.0 - 2.0 * k);
    luminance = game + e * (luminance - game);
    float nl = length(n);
    float flat_ = nl > 0.0 ? abs(dot(n, frame[7].xyz)) / nl : 0.0;
    float floor_ = clamp((flat_ - (LAMP_FLOOR - 0.15)) / 0.15, 0.0, 1.0);
    float depth = share >= LAMPS_BELOW ? e * (sun_lum - float(in_shade)) : (1.0 - share / LAMPS_BELOW) * floor_ * (1.0 - LAMP_SHADE) * game;
    in_shade = int(clamp(luminance - depth, 0.0, 255.0));
    if (light_past >= 0)
    {
      float l = max(game_light, game);
      light_past = int(clamp(l + e * (float(light_past) - l), 0.0, 4095.0));
    }
  }
  int luma = int(luminance);
  if (sunlit) in_shade = min(in_shade, luma & 0xff);

  int coef_at = (attr >> 27) & 31;
  precise float detail_at = (frame[setup + 32 + (coef_at >> 2)][coef_at & 3] * abs(dotp)) * o.m[2].w;

  // ---- the rasterizer (model2_3d_process_polygon) ----
  float min_z = S[0].z, max_z = S[0].z;
  for (int i = 1; i < corners; i++) { min_z = min(min_z, S[i].z); max_z = max(max_z, S[i].z); }
  bool cull = ((attr >> 17) & 1) == 0 && behind;   // one-sided, seen from behind
  // SEEN INSIDE (Model2Video::export_scene): some cars are a shell with holes for windows, and the
  // far side the player would see through them is all faces seen from behind
  bool inner = cull && o.inside.x > 0.0;
  if (inner) cull = false;
  if (((attr >> 8) & 3) == 0) cull = true;         // a link only
  float z_clip = frame[0].w;
  if (z_clip != 255.0 && min_z > 0.0)
  {
    float inv = 1.0 / min_z;
    if (inv >= z_clip + 1.0 && inv < 2147483648.0) cull = true;
  }
  if (max_z < 0.0) cull = true;
  if (((th0 >> 13) & 3) == 1) cull = true;         // (export_polygons: this kind is not drawn)
  // SUN shadows: the game's own dotted shadows under the cars and the people, left out
  if (frame[7].w != 0.0 && sunlit && th0 == 0xc000 && (o.b.y & SCENE_WINDOW) != 0) cull = true;
  uint detail = uint(floatBitsToInt(detail_at)) >> 8;
  uint at = detail & 0x7fffu;
  int texlod = int((detail >> 8) & 0x7f80u) - 0x3f80 + int((tables[COLORS + int(at >> 2)] >> ((at & 3u) * 8u)) & 0xffu);
  int depth_from = f.k.y;
  f_group = depth_from < 0 && o.band.w != 0 ? o.band.w : (gl_InstanceIndex + 1) * GROUPS + min(depth_from + 1, GROUPS - 1);
  float z = depth_from < 0 ? o.light.w : depth_from == fi - o.a.x ? sort_depth(f, o) : sort_depth(faces[o.a.x + depth_from], o);
  // the board draws a window from its nearest sort depth on, and a pixel is the first polygon's
  // that takes it; in one depth, the last polygon sent first. Here that order is the depth the
  // fragment writes, one number a face: its sort depth first, then the later face nearer. A float
  // holds them exactly as the numbers one after another from the smallest ordinary one up (their
  // bits counted up: 65536 depths times the faces of a window fit below 1); the windows are
  // drawn one after another, each over the ones before (vk_renderer, record_3d)
  int per_depth = int(frame[4].w);
  // STACKED (Model2Video::export_scene): two copies of a model that meet, a fire escape's flights
  // one on the other (FILE 1). Where one's faces touch the other's they are a hair apart and
  // shared one of the 16 depths in some frames and not in others, as their last bits rounded:
  // the later one on top, then the nearer, a landing's base light and dark by turns. They get more
  // bits, and each copy goes half a depth of the 16 behind the one after it in its stack (that
  // hair is a few of the 15 bits cut() leaves, more than the bits that fit in a busy window), so
  // the later is on top in every frame, as the board shows it most. Only for them: what one object
  // lays on another in its plane (a window's frame on its glass, FILE 3) counts on sharing one
  // depth, the later on top
  int fine = fine_bits(per_depth);
  int key = sort_key(z, o.b.z, 0) << fine;
  if (inner) key = min(sort_key(o.inside.x, o.b.z, 0) + 1, 0xffff) << fine;   // behind all of its outside, one depth more
  else if ((o.b.y & STACKED) != 0)
    key = min(sort_key(z, o.b.z, fine) + ((o.b.y >> STACK_SHIFT) & 15) * max((1 << fine) >> 1, 1), (0x10000 << fine) - 1);
  f_key = intBitsToFloat(0x00800000 + key * per_depth + (per_depth - 1 - min(o.b.w + (fi - o.a.x), per_depth - 1)));

  if (cull) { none(); return; }

  // ---- MOTION SMOOTH, STEADY COCKPIT (FrameMotion::between): the list's polygons, each corner a
  // part of the way from where its object had it in the list before ----
  vec2 view_focus = o.c.zw;
  int moves = int(o.more.z);
  float part = u.sc.y;
  if (moves == MOVES_STEADY)
  {
    float s = clamp(part, 0.0, 1.0);
    for (int i = 0; i < 4; i++)
    {
      vec4 p = vec4(f.p[i].xyz, 1.0);
      vec3 a = vec3(dot(o.was[0], p), dot(o.was[1], p), dot(o.was[2], p)), c = vec3(dot(o.to[0], p), dot(o.to[1], p), dot(o.to[2], p));
      S[i] = a + (c - a) * s;
    }
  }
  else if (moves == MOVES_BETWEEN && part < 1.0)
  {
    // (but a picture laid over the whole of the board's screen, the red of a hit: it stays where it is)
    bool whole = frame[0].y > 0.0;
    if (whole)
    {
      float x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
      for (int i = 0; i < corners; i++)
      {
        if (!(S[i].z > 0.0) || S[i].z != S[0].z) { whole = false; break; }
        float x = o.c.x + S[i].x / S[i].z, y = o.c.y - S[i].y / S[i].z;
        x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y);
      }
      float wide = frame[0].y;
      whole = whole && abs(x0 - (float(o.vp.x) + wide)) < 0.5 && abs(x1 - (float(o.vp.y) + 1.0 - wide)) < 0.5 &&
              abs(y0 - float(o.vp.z)) < 0.5 && abs(y1 - (float(o.vp.w) + 1.0)) < 0.5;
    }
    if (!whole)
    {
      for (int i = 0; i < 4; i++)
      {
        vec4 p = vec4(f.p[i].xyz, 1.0);
        vec3 a = vec3(dot(o.was[0], p), dot(o.was[1], p), dot(o.was[2], p));
        S[i] = a + (S[i] - a) * part;
      }
      if (o.more.x != 0.0 && o.more.y != 0.0) view_focus = o.more.xy + (o.c.zw - o.more.xy) * part;
    }
  }

  // ---- the rasterizer's cut (Model2Video::clip_polygon): by each of its window's four sides in
  // turn, a new corner where an edge crosses one, its texture's place along with it ----
  vec3 C[8]; vec2 T[8];
  for (int i = 0; i < 8; i++) { C[i] = S[min(i, 3)]; T[i] = vec2(0.0); }
  T[0] = vec2(f.uv[0].xy); T[1] = vec2(f.uv[0].zw); T[2] = vec2(f.uv[1].xy); T[3] = vec2(f.uv[1].zw);
  int count = corners;
  for (int k = 0; k < 4; k++)
  {
    vec3 side = k < 2 ? vec3(o.side[k], 0.0, o.side_z[k]) : vec3(0.0, o.side[k], o.side_z[k]);
    vec3 D[8] = C; vec2 U[8] = T;
    int kept = 0;
    precise float curdot = (C[0].x * side.x) + (C[0].y * side.y) + (C[0].z * side.z);
    bool curin = curdot >= 0.0;
    for (int i = 0; i < count; i++)
    {
      int next = i + 1 == count ? 0 : i + 1;
      if (curin && kept < 8) { D[kept] = C[i]; U[kept] = T[i]; kept++; }
      precise float nextdot = (C[next].x * side.x) + (C[next].y * side.y) + (C[next].z * side.z);
      bool nextin = nextdot >= 0.0;
      if (curin != nextin && !isnan(curdot) && !isnan(nextdot) && kept < 8)
      {
        precise float scale = (0.0 - curdot) / (nextdot - curdot);
        precise vec3 d; precise vec2 t;
        d.x = C[i].x + ((C[next].x - C[i].x) * scale);
        d.y = C[i].y + ((C[next].y - C[i].y) * scale);
        d.z = C[i].z + ((C[next].z - C[i].z) * scale);
        t.x = T[i].x + ((T[next].x - T[i].x) * scale);
        t.y = T[i].y + ((T[next].y - T[i].y) * scale);
        D[kept] = d; U[kept] = t; kept++;
      }
      curdot = nextdot; curin = nextin;
    }
    count = kept; C = D; T = U;
  }
  if (count < 3) { none(); return; }

  // ---- the PC picture (Model2Video::export_polygons): the cut polygon, a fan from its first corner ----
  bool in_scene = (o.b.y & SCENE_WINDOW) != 0;
  vec3 V[8];                                       // in the camera's space
  for (int i = 0; i < 8; i++) V[i] = vec3(C[i].x / view_focus.x, C[i].y / view_focus.y, C[i].z);
  bool real = false;                               // REAL DEPTH: not the sprites, nor what lies flat
  bool lying = false;                              // what lies flat (a floor, a ceiling, a dotted shadow on it): REAL DEPTH's ties
  if (in_scene)
  {
    bool sprite = ((th0 >> 13) & 3) == 3;
    for (int i = 1; i < count; i++) sprite = sprite && abs(C[i].z - C[0].z) <= C[0].z * 1e-4;
    vec3 fan = vec3(0.0);
    for (int i = 2; i < count; i++) fan += cross(V[i - 1] - V[0], V[i] - V[0]);
    float along = dot(fan, frame[1].xyz), size2 = dot(fan, fan);
    bool flat_ = size2 > 0.0 && along * along > 0.82 * size2;
    real = !checker && !sprite && !flat_;
    lying = !sprite && flat_;
  }
  if (u.rd.x > 1.5) { if (!real || checker) { none(); return; } }          // REAL DEPTH's nearest depth: only those
  else if (u.sc.x > 1.5) { if ((th0 & 0xe000) != 0x6000) { none(); return; } }   // SMOOTH CUTOUTS: the see-through textures' edges
  else if (u.sc.x > 0.5) { if (!checker) { none(); return; } }             // ALPHA BLENDING: the checkered ones, after the rest
  else if (u.smooth_checker != 0.0 && checker) { none(); return; }
  int tri = vi / 3;                                // its triangle of the fan: corners 0, tri + 1, tri + 2
  if (tri + 2 >= count) { none(); return; }
  int ci = vi % 3 == 0 ? 0 : tri + vi % 3;

  float farthest = 0.0;
  for (int i = 0; i < count; i++) farthest = max(farthest, C[i].z);
  int sun = real ? REAL : 0;
  // REAL DEPTH's ties: what lies flat may go two sort depths nearer where it is in front of all
  // that stands (poly.frag)
  f_tie = lying ? (2 * per_depth) << fine : 0;
  if (sunlit && (o.b.y & SUN_WINDOW) != 0) sun |= in_shade | 0x100;   // SUN shadows: it takes them
  if ((f.k.w & 1) != 0) sun |= U_EVEN;
  if ((f.k.w & 2) != 0) sun |= V_EVEN;
  if (in_scene && farthest > frame[1].w) sun |= SCENE | (light_past == -2 ? UNLIT : 0) | (light_past > 255 ? light_past << 12 : 0);
  f_sun = sun;
  f_hdr = ivec4(th0 | ((luma & 0xff) << 16), th2 | ((f.th.y & 0xff) << 16), int(tables[(f.th.w >> 6) & 0x3ff]), texlod);
  if ((th0 & 0x4000) != 0)                         // HD HUD: the pack's entry for its texture
  {
    int in_pack = int(frame[4].x);
    uint key = uint(th0) | (uint(th2) << 16);
    for (int i = 0; i < in_pack; i++)
      if (tables[COLORS + DETAIL + i * 2] == key) f_hud = int(tables[COLORS + DETAIL + i * 2 + 1]);
  }
  if (u.sc.x > 1.5 && ((sun & SCENE) == 0 || f_hud != 0)) { none(); return; }   // (SMOOTH CUTOUTS: the scene's, not the HD HUD's)
  s_uv = T[ci] * 0.125;
  s_view = V[ci];

  // the corner on the picture: x across the board's 496 (the wide picture fitted into them), y down its 384
  float fit = frame[0].x, wide = frame[0].y;
  vec3 s = C[ci];
  float cx = (o.c.x * s.z + s.x) * fit, cy = o.c.y * s.z - s.y;   // times its depth
  float shift = 0.0;                               // a move across, in fitted pixels
  bool moved = false; float to = 0.0;              // or its place
  if (wide > 0.0 || (o.b.y & HUD_WINDOW) != 0)
  {
    float x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
    bool level = true;
    for (int i = 0; i < count; i++)
    {
      float x = o.c.x + C[i].x / (C[i].z + TINY), y = o.c.y - C[i].y / (C[i].z + TINY);
      x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y);
      level = level && C[i].z == C[0].z;
    }
    // a flat piece that goes exactly from one side of the board's screen to the other (a band, a
    // shade over the scene) goes on to the sides of the wide picture
    float left = wide * fit, right = (wide + 496.0) * fit, mine = (o.c.x + s.x / (s.z + TINY)) * fit;
    if (wide > 0.0 && level && abs(x0 * fit - left) < 0.5 && abs(x1 * fit - right) < 0.5)
    {
      if (abs(mine - left) < 0.5) { moved = true; to = 0.0; }
      else if (abs(mine - right) < 0.5) { moved = true; to = 496.0; }
    }
    // the HUD's revolvers follow the wide picture's sides
    if ((o.b.y & HUD_WINDOW) != 0)
      for (int k = 0; k < 2; k++)
      {
        vec4 box = frame[2 + k];
        if (x0 - wide >= box.x && y0 >= box.y && x1 - wide <= box.z && y1 <= box.w) { shift = (k == 1 ? frame[0].z : -frame[0].z) * fit; break; }
      }
  }
  if (moved) cx = to * s.z;
  cx += shift * s.z;
  // REAL DEPTH's nearest depth (rd.x 2): 1/z scaled down, the greater the nearer; else the fragment's is f_key
  float depth = u.rd.x > 1.5 ? min(REAL_SCALE, s.z) : 0.5 * s.z;
  gl_Position = vec4(cx / 248.0 - s.z, cy / 192.0 - s.z, depth, s.z);
}
