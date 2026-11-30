#version 450
// SCENE DRAWN: the 3D layer from the models and the frame's objects (src/scene/gpu.h), not from
// polygons the CPU placed. Six vertices a face (two triangles; a triangle's second is empty),
// one draw an object. Each vertex works its whole face out as the board does: the geometrizer's
// arithmetic (scene/board.cpp: place, light, texture detail) and the rasterizer's choices
// (model2_3d_process_polygon: what is left out, its depth for the sort), then what
// Model2Video::export_polygons adds for the PC picture. poly.frag (its SCENE variants) paints it.
struct Face { vec4 p[4]; vec4 n; ivec4 th; ivec4 uv[2]; ivec4 k; };   // k: attribute, depth_from, tag, flags
// m: the matrix's columns, w: lens x, lens y, texture detail, normals' scale; light.w: the depth before it
// a: first face, faces, setup, mode; b: window, flags, sort setting, faces before it in its window; c: centre, lens for the camera's space
struct Instance { vec4 m[4]; vec4 light; vec4 flash; ivec4 a; ivec4 b; ivec4 vp; vec4 c; ivec4 band; };
layout(std430, set = 1, binding = 0) readonly buffer Faces { Face faces[]; };
layout(std430, set = 1, binding = 1) readonly buffer Instances { Instance instances[]; };
// 0: fit, wide, the HUD's shift, the z clip; 1: the world's up, COCKPIT; 2, 3: the HUD's boxes;
// 4: HD HUD textures, the screen's x and y offsets, faces a sort depth; from 8 on 40 a light setup (32 shades, 8 x 4 detail factors)
layout(std430, set = 1, binding = 2) readonly buffer Frame { vec4 frame[]; };
// 1024 colours, the detail table's 0x8000 bytes, the HD HUD's textures (header words, entry)
layout(std430, set = 1, binding = 3) readonly buffer Tables { uint tables[]; };
// (poly.frag's, and) sc.x: 1 only the checkered faces (ALPHA BLENDING's passes)
layout(push_constant) uniform Push { float scale; float hud_k; float hud_w; float smooth_checker;
                                     float shadow; float shadow_k; float texel; float pad; vec4 m0, m1, m2; vec4 fx; vec4 rd; vec4 sc; } u;
layout(location = 0) flat out ivec4 f_hdr; layout(location = 1) flat out ivec4 f_vp; layout(location = 2) out vec2 s_uv;
layout(location = 3) flat out int f_hud;
layout(location = 4) out vec3 s_view; layout(location = 5) flat out int f_sun;
layout(location = 6) flat out float f_key; layout(location = 7) flat out ivec2 f_band;
out gl_PerVertex { vec4 gl_Position; float gl_ClipDistance[4]; };

const int CORNER[6] = int[6](0, 1, 2, 0, 2, 3);
const int FRAME_HEAD = 8, SETUP = 40, COLORS = 1024, DETAIL = 0x2000;
const int SCENE_WINDOW = 1, HUD_WINDOW = 2;                       // Instance flags
const int SCENE = 0x400, UNLIT = 0x800, REAL = 1 << 24, U_EVEN = 1 << 25, V_EVEN = 1 << 26;   // GpuVertex::sun
const float REAL_SCALE = 1.0 / 1048576.0;                         // (poly.frag's)
const vec3 WORLD_LIGHT = vec3(0.5774, -0.5774, 0.5774);           // the game's own light, the same in every stage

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

// Model2Video::float_to_zval: the 16 bits the board sorts by
int sort_key(float z, int adjust)
{
  int fpint = floatBitsToInt(z);
  int exponent = ((fpint >> 23) & 0xff) - ((adjust >> 23) & 0xff);
  int mantissa = fpint & 0x7fffff;
  mantissa += 0x400;
  if (mantissa > 0x7fffff) { exponent++; mantissa = (mantissa & 0x7fffff) >> 1; }
  mantissa >>= 11;
  if (fpint < 0) return 0;
  if (exponent < -12) return 0;
  if (exponent < 0) return (mantissa | 0x1000) >> -exponent;
  if (exponent < 15) return ((exponent + 1) << 12) | mantissa;
  return 0xffff;
}

void none()                                        // a face left out: all its vertices at one place
{
  gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
  for (int i = 0; i < 4; i++) gl_ClipDistance[i] = 0.0;
}

void main()
{
  Instance o = instances[gl_InstanceIndex];
  int fi = gl_VertexIndex / 6, ci = CORNER[gl_VertexIndex % 6];
  Face f = faces[fi];
  int attr = f.k.x, mode = o.a.w;
  int th0 = f.th.x, th2 = f.th.z;
  bool quad = (attr & 1) != 0, checker = (th0 & 0x8000) != 0;
  int corners = quad ? 4 : 3;
  f_hdr = ivec4(0); f_vp = o.vp; s_uv = vec2(0.0); f_hud = 0; s_view = vec3(0.0); f_sun = 0; f_key = 0.0; f_band = o.band.xy;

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
  vec3 light = flash ? WORLD_LIGHT : o.light.xyz;
  precise float dotl = (n.x * light.x) + (n.y * light.y) + (n.z * light.z);
  precise float dotp = (n.x * P[2].x) + (n.y * P[2].y) + (n.z * P[2].z);
  bool behind = !(dotp >= 0.0);
  int setup = FRAME_HEAD + o.a.z * SETUP;
  vec4 shade = frame[setup + ((attr >> 18) & 31)];   // diffuse, ambient, specular scale, specular control
  precise float lit = (dotl * dotp) < 0.0 ? 0.0 : abs(dotl);
  precise float luminance;
  if ((mode & 1) != 0)
  {
    int control = int(shade.w);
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
  if (flash)
  {
    float fl = dot(n, o.flash.xyz);
    luminance = max(luminance, clamp((fl * dotp < 0.0 ? 0.0 : abs(fl)) * shade.x + shade.y, 0.0, 255.0));
  }
  int light_past = shade.x > 0.0 ? int(clamp(max(unclamped, luminance), 0.0, 4095.0)) : -2;   // (polygon::light; -2 unlit)
  int luma = int(luminance);
  int coef_at = (attr >> 27) & 31;
  precise float detail_at = (frame[setup + 32 + (coef_at >> 2)][coef_at & 3] * abs(dotp)) * o.m[2].w;

  // ---- the rasterizer (model2_3d_process_polygon) ----
  float min_z = S[0].z, max_z = S[0].z;
  for (int i = 1; i < corners; i++) { min_z = min(min_z, S[i].z); max_z = max(max_z, S[i].z); }
  bool cull = ((attr >> 17) & 1) == 0 && behind;   // one-sided, seen from behind
  if (((attr >> 8) & 3) == 0) cull = true;         // a link only
  float z_clip = frame[0].w;
  if (z_clip != 255.0 && min_z > 0.0)
  {
    float inv = 1.0 / min_z;
    if (inv >= z_clip + 1.0 && inv < 2147483648.0) cull = true;
  }
  if (max_z < 0.0) cull = true;
  if (((th0 >> 13) & 3) == 1) cull = true;         // (export_polygons: this kind is not drawn)
  uint detail = uint(floatBitsToInt(detail_at)) >> 8;
  uint at = detail & 0x7fffu;
  int texlod = int((detail >> 8) & 0x7f80u) - 0x3f80 + int((tables[COLORS + int(at >> 2)] >> ((at & 3u) * 8u)) & 0xffu);
  int depth_from = f.k.y;
  float z = depth_from < 0 ? o.light.w : depth_from == fi - o.a.x ? sort_depth(f, o) : sort_depth(faces[o.a.x + depth_from], o);
  // the board draws a window from its nearest sort depth on, and a pixel is the first polygon's
  // that takes it; in one depth, the last polygon sent first. Here that order is the depth the
  // fragment writes, one number a face: its sort depth first, then the later face nearer. A float
  // holds them exactly as the numbers one after another from the smallest ordinary one up (their
  // bits counted up: 65536 depths times the faces of a window fit below 1); the windows are
  // drawn one after another, each over the ones before (vk_renderer, record_3d)
  int per_depth = int(frame[4].w);
  f_key = intBitsToFloat(0x00800000 + sort_key(z, o.b.z) * per_depth + (per_depth - 1 - min(o.b.w + (fi - o.a.x), per_depth - 1)));

  // ---- the PC picture (Model2Video::export_polygons) ----
  bool in_scene = (o.b.y & SCENE_WINDOW) != 0;
  vec3 V[4];                                       // in the camera's space
  for (int i = 0; i < 4; i++) V[i] = vec3(S[i].x / o.c.z, S[i].y / o.c.w, S[i].z);
  bool real = false;                               // REAL DEPTH: not the sprites, nor what lies flat
  if (in_scene && !checker)
  {
    bool sprite = ((th0 >> 13) & 3) == 3;
    for (int i = 1; i < corners; i++) sprite = sprite && abs(S[i].z - S[0].z) <= S[0].z * 1e-4;
    vec3 fan = cross(V[1] - V[0], V[2] - V[0]);
    if (quad) fan += cross(V[2] - V[0], V[3] - V[0]);
    float along = dot(fan, frame[1].xyz), size2 = dot(fan, fan);
    bool flat_ = size2 > 0.0 && along * along > 0.82 * size2;
    real = !sprite && !flat_;
  }
  if (u.rd.x > 1.5) { if (!real || checker) cull = true; }          // REAL DEPTH's nearest depth: only those
  else if (u.sc.x > 0.5) { if (!checker) cull = true; }             // ALPHA BLENDING: the checkered ones, after the rest
  else if (u.smooth_checker != 0.0 && checker) cull = true;
  if (cull) { none(); return; }

  int sun = real ? REAL : 0;
  if ((f.k.w & 1) != 0) sun |= U_EVEN;
  if ((f.k.w & 2) != 0) sun |= V_EVEN;
  if (in_scene && max_z > frame[1].w) sun |= SCENE | (light_past == -2 ? UNLIT : 0) | (light_past > 255 ? light_past << 12 : 0);
  f_sun = sun;
  f_hdr = ivec4(th0 | ((luma & 0xff) << 16), th2 | ((f.th.y & 0xff) << 16), int(tables[(f.th.w >> 6) & 0x3ff]), texlod);
  if ((th0 & 0x4000) != 0)                         // HD HUD: the pack's entry for its texture
  {
    int in_pack = int(frame[4].x);
    uint key = uint(th0) | (uint(th2) << 16);
    for (int i = 0; i < in_pack; i++)
      if (tables[COLORS + DETAIL + i * 2] == key) f_hud = int(tables[COLORS + DETAIL + i * 2 + 1]);
  }
  ivec2 uv = ci == 0 ? f.uv[0].xy : ci == 1 ? f.uv[0].zw : ci == 2 || !quad ? f.uv[1].xy : f.uv[1].zw;
  s_uv = vec2(uv) * 0.125;
  s_view = V[ci];

  // the corner on the picture: x across the board's 496 (the wide picture fitted into them), y down its 384
  float fit = frame[0].x, wide = frame[0].y;
  vec3 s = S[ci];
  float cx = (o.c.x * s.z + s.x) * fit, cy = o.c.y * s.z - s.y;   // times its depth
  float shift = 0.0;                               // a move across, in fitted pixels
  bool moved = false; float to = 0.0;              // or its place
  if ((wide > 0.0 || (o.b.y & HUD_WINDOW) != 0) && min_z > 0.0)
  {
    float x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
    bool level = true;
    for (int i = 0; i < corners; i++)
    {
      float x = o.c.x + S[i].x / S[i].z, y = o.c.y - S[i].y / S[i].z;
      x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y);
      level = level && S[i].z == S[0].z;
    }
    // a flat piece that goes exactly from one side of the board's screen to the other (a band, a
    // shade over the scene) goes on to the sides of the wide picture
    float left = wide * fit, right = (wide + 496.0) * fit, mine = (o.c.x + s.x / s.z) * fit;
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
  // cut to its window as the board cuts it (half a pixel more: poly.frag keeps the exact pixels),
  // so the card never works on more of a polygon than its window shows. (A quad's texture is
  // spread over its two triangles, the same two however it is cut; the usual path fans the cut
  // polygon from its first corner left and the board goes line by line between its edges: three
  // ways that agree on a flat quad evenly painted and are a texel apart on others)
  gl_ClipDistance[0] = cx - (float(o.vp.x) - 0.5) * fit * s.z;
  gl_ClipDistance[1] = (float(o.vp.y) + 1.5) * fit * s.z - cx;
  gl_ClipDistance[2] = cy - (float(o.vp.z) - 0.5) * s.z;
  gl_ClipDistance[3] = (float(o.vp.w) + 1.5) * s.z - cy;
  // REAL DEPTH's nearest depth (rd.x 2): 1/z scaled down, the greater the nearer; else the fragment's is f_key
  float depth = u.rd.x > 1.5 ? min(REAL_SCALE, s.z) : 0.5 * s.z;
  gl_Position = vec4(cx / 248.0 - s.z, cy / 192.0 - s.z, depth, s.z);
}
