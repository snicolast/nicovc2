#version 450
// The 3D layer: draw_scanline_tex and draw_scanline_solid of model2_video.cpp (MAME's
// model2rd.ipp: get_texel, fetch_bilinear_texel, fast_log2) with the same integer arithmetic
layout(location = 0) flat in ivec4 f_hdr; layout(location = 1) flat in ivec4 f_vp;
layout(location = 3) flat in int f_hud;     // HD HUD: the pack's entry for this texture (hud_pack.h), 0 none
layout(location = 5) flat in int f_sun;     // SUN shadows (poly.vert)
#ifdef SCENE_DRAWN
// SCENE DRAWN (scene.vert; this file compiled with SCENE_DRAWN 1, or 2 for REAL DEPTH's nearest depth,
// or 3 for that depth as it is and the group of the face that has it):
// the corners come with their depth and the card cuts the polygon to the picture, so what
// poly.vert gives over z (f_par, f_view) is the card's own 1/w times what it carried along
layout(location = 2) in vec2 s_uv; layout(location = 4) in vec3 s_view;
// the board's order as a depth (SCENE_DRAWN 1), and the 4:3 screen's columns a side piece of the wide screen keeps out of
layout(location = 6) flat in float f_key; layout(location = 7) flat in ivec2 f_band;
layout(location = 8) flat in int f_tie;
layout(location = 9) flat in int f_group;
vec3 f_par, f_view;
#else
layout(location = 2) noperspective in vec3 f_par;
layout(location = 4) noperspective in vec3 f_view;   // SUN shadows: the corner / its z
#endif
layout(set = 0, binding = 0) uniform usampler2D u_sheet0;
layout(set = 0, binding = 1) uniform usampler2D u_sheet1;
layout(set = 0, binding = 2) uniform usampler2D u_luma;
layout(set = 0, binding = 3) uniform sampler2D u_color;
layout(set = 0, binding = 4) uniform sampler2D u_hud;        // HD HUD: per pixel two texel values, how far between, alpha
layout(set = 0, binding = 5) uniform sampler2D u_hud_rest;   // ... and what is left over
layout(set = 0, binding = 6) uniform usampler2D u_hud_table; // entry -> its place in the atlas
layout(set = 0, binding = 7) uniform sampler2DShadow u_shadow;  // SUN shadows: the casters' depth seen from the sun
// HDR LIGHTING: the exposure, 1x1, two of them (one is read while the other is measured, vk_renderer)
layout(set = 0, binding = 8) uniform sampler2D u_exposure0;
layout(set = 0, binding = 9) uniform sampler2D u_exposure1;
// REAL DEPTH: the scene's nearest depth on each pixel, a little behind it (vk_renderer.h)
layout(set = 0, binding = 10) uniform sampler2D u_near;
// REAL DEPTH between pieces (SCENE DRAWN): the nearest depth as it is, not pushed back, and of
// the face that has it the group (scene.vert, in r) and which way it faces (facing(), three floats' bits in g, b, a)
layout(set = 0, binding = 11) uniform sampler2D u_exact;
layout(set = 0, binding = 12) uniform usampler2D u_group;
const int REAL = 1 << 24;
const int U_EVEN = 1 << 25, V_EVEN = 1 << 26;   // EVEN TEXTURE (GpuVertex): the texture's u / v the same at every corner
const float REAL_SCALE = 1.0 / 1048576.0;   // (poly.vert's)
const float TIE_NEARER = 1.001;             // REAL DEPTH's ties: how much nearer than what stands
const float BEHIND = 0.9999;                // REAL DEPTH between pieces: how far behind the nearest to be left out
const float ALONG = 0.9995, INLAID = 0.7;   // and the cosine between two faces from which one lies along the other, and is set into it (one object's)
const float SET_IN = 0.98;                  // how far behind its own object's face what is set into it may be
const int GROUPS = 16384;                   // (scene.vert's: an object's groups)
#if defined(SCENE_DRAWN) && SCENE_DRAWN == 3
const bool EXACT = true;                    // (this is REAL DEPTH between pieces' own pass)
#else
const bool EXACT = false;
#endif
// scale: of the picture over the board's 496x384; hud_k: HD HUD's pixels per atlas pixel (0 off), hud_w: the atlas's width;
// smooth_checker: ALPHA BLENDING, the checkerboard polygons drawn whole (blended half over what is behind, vk_renderer)
// shadow: SUN shadows on, shadow_k their strength, texel: a texel of the map, pad: how far they reach; m0-m2: the view to the map
// fx: x HDR LIGHTING on, y BLOOM on (o_glow is kept), z which exposure to read (0, 1)
// rd: x REAL DEPTH (1 tested against it, 2 drawing it), y TEXTURE FILTERING on,
//     z SMOOTH CUTOUTS (1 the picture: only what is wholly solid of them, 2 their edges, blended), w its edge's width in pixels
layout(push_constant) uniform Push { float scale; float hud_k; float hud_w; float smooth_checker;
                                     float shadow; float shadow_k; float texel; float pad; vec4 m0, m1, m2; vec4 fx; vec4 rd; } u;
#if defined(SCENE_DRAWN) && SCENE_DRAWN == 3
layout(location = 0) out uvec4 o_group;
vec4 o_color;
#else
layout(location = 0) out vec4 o_color;
#endif
// ANTI-ALIASING: the 3D picture's samples per pixel (vk_renderer sets it when it makes the pipeline)
layout(constant_id = 0) const int SAMPLES = 1;
// BLOOM: what of the scene glows (its light past the picture's white, and what shines bright on
// its own), alpha 1 where a polygon outside the scene (the HUD's: sights, revolvers) is drawn
#if defined(SCENE_DRAWN) && SCENE_DRAWN == 3
vec4 o_glow;
#else
layout(location = 1) out vec4 o_glow;
#endif

// ---- HDR LIGHTING and BLOOM (GpuVertex::sun) ----
const int SCENE = 0x400, UNLIT = 0x800;
// The board's light stops at its white (luma 63 of the colour tables); HDR LIGHTING carries it
// on, as far as the light the geometry gave the polygon (its specular highlights, an
// explosion's flash: polygon::light), times the exposure, and then rolls the highlights off
// smoothly towards white instead of clipping them. Below the knee the picture is the board's
const float KNEE = 0.9;
vec3 tone(vec3 x)
{
  vec3 over = max(x - KNEE, 0.0);
  return min(x, vec3(KNEE)) + (1.0 - KNEE) * (1.0 - exp(-over / (1.0 - KNEE)));
}
float exposure() { return u.fx.z > 0.5 ? texelFetch(u_exposure1, ivec2(0), 0).r : texelFetch(u_exposure0, ivec2(0), 0).r; }
// the colour as the board shows it at `luma` (0-63), carried on past 63 (light beyond its white)
vec3 lut(int luma, int c)
{
  return vec3(texelFetch(u_color, ivec2(luma, c & 31), 0).r, texelFetch(u_color, ivec2(luma, 32 + ((c >> 5) & 31)), 0).r,
              texelFetch(u_color, ivec2(luma, 64 + ((c >> 10) & 31)), 0).r);
}
// the finished colour of a pixel of the scene: exposure and tone (HDR LIGHTING), and the glow
void finish(vec3 c, float alpha)
{
  bool scene = (f_sun & SCENE) != 0;
  if (u.fx.x > 0.0 && scene)
  {
    c *= exposure();
    o_color = vec4(tone(c), alpha);
  }
  else o_color = vec4(min(c, vec3(1.0)), alpha);
  if (u.fx.y > 0.0)
  {
    // what shines on its own (fire, explosions, lamps, muzzle flashes) glows from a little below
    // white; whatever else only with its light past white (HDR LIGHTING), and less
    float peak = max(c.r, max(c.g, c.b));
    vec3 glow = !scene ? vec3(0.0) : (f_sun & UNLIT) != 0 ? c * smoothstep(0.5, 0.95, peak) : c * (0.6 * smoothstep(0.95, 1.6, peak));
    o_glow = vec4(glow, scene ? 0.0 : 1.0);
  }
  else o_glow = vec4(0.0);
}

// ---- SMOOTH CUTOUTS (vk_renderer.h soft_edges) ----
// The board draws a texel of a see-through texture (a tree's leaves, a fence, a sign) where its
// alpha, blended between 4 texels, is half or more, so its outline steps from one pixel to the
// next. Here the alpha is made as steep as the outline is wide (rd.w pixels) around that same
// half, the outline kept where the board has it: what is wholly over it is drawn with the
// picture, the rest (its edge) after it, blended over what is behind (record_3d)
float g_texel_px;                                  // the pixels a texel of the level used spans
float soft_alpha(uint t)
{
  float a = float((t >> 16) & 0xffu) / 128.0;
  float k = max(g_texel_px / max(u.rd.w, 0.25), 1.0);
  return clamp((a - 0.5) * k + 0.5, 0.0, 1.0);
}

int th0, th2;
bool translucent;

uint get_texel(int base_x, int base_y, int x, int y, int sheet)
{
  int x2 = base_x + x, y2 = base_y + y;
  if (x2 >= 1024) { x2 -= 1024; y2 ^= 1024; }      // sheets are mapped as 2048x1024 but stored as 1024x2048
  int offset = ((y2 / 2) * 512) + (x2 / 2);
  int w = offset >> 1;
  ivec2 at = ivec2(w & 255, (w >> 8) & 2047);
  uint texel = sheet == 0 ? texelFetch(u_sheet0, at, 0).r : texelFetch(u_sheet1, at, 0).r;
  if ((offset & 1) != 0) texel >>= 16;
  if ((y & 1) == 0) texel >>= 8;
  if ((x & 1) == 0) texel >>= 4;
  return texel & 15u;
}

uint lerp(uint x, uint y, uint a) { return (x + (((y - x) * a) >> 8)) & 0x00ff00ffu; }

uint fetch(int miplevel, int u, int v)
{
  bool mirr_x = (th0 & 0x100) != 0, mirr_y = (th0 & 0x200) != 0;
  bool wrap_x = (th0 & 0x40) != 0 && !mirr_x, wrap_y = (th0 & 0x80) != 0 && !mirr_y;
  int base = (th2 >> 12) & 1;
  int tw, th, tx, ty, sheet;
  if (miplevel == -1)
  {
    int minlod = (th0 >> 10) & 3;
    tw = 128; th = 128;
    tx = ((th2 >> 13) & 1) * 128; ty = ((th2 >> 14) & 3) * 128;
    sheet = base ^ 1;
    u <<= 1 << minlod; v <<= 1 << minlod;
  }
  else
  {
    tw = (32 << (th0 & 7)) >> miplevel; th = (32 << ((th0 >> 3) & 7)) >> miplevel;
    tx = int(((uint(32 * (th2 & 0x3f)) - 2048u) >> uint(miplevel)) & 2047u);
    ty = int(((uint(32 * ((th2 >> 6) & 0x1f)) - 1024u) >> uint(miplevel)) & 1023u);
    sheet = base ^ (miplevel & 1);
    u >>= miplevel; v >>= miplevel;
  }
  if (mirr_x && (u & (tw << 8)) != 0) u = ~u;
  if (mirr_y && (v & (th << 8)) != 0) v = ~v;
  u -= 0x80; v -= 0x80;                              // subtract 1/2 texel
  uint ufrac = uint(u) & 0xffu, vfrac = uint(v) & 0xffu;
  int u0 = (u >> 8) & (tw - 1), u1 = (u0 + 1) & (tw - 1);
  int v0 = (v >> 8) & (th - 1), v1 = (v0 + 1) & (th - 1);
  if (!wrap_x && u1 == 0)
  {
    if (ufrac >= 0x80u) { u0 = u1; u1++; ufrac = 0u; } else { u1 = u0; u0--; ufrac = 0x100u; }
  }
  if (!wrap_y && v1 == 0)
  {
    if (vfrac >= 0x80u) { v0 = 0; v1++; vfrac = 0u; } else { v1 = v0; v0--; vfrac = 0x100u; }
  }
  uint tex00 = get_texel(tx, ty, u0, v0, sheet) << 4;
  uint tex01 = get_texel(tx, ty, u1, v0, sheet) << 4;
  uint tex10 = get_texel(tx, ty, u0, v1, sheet) << 4;
  uint tex11 = get_texel(tx, ty, u1, v1, sheet) << 4;
  if (translucent)
  {
    if (tex00 != 0xf0u) tex00 |= 0x00800000u;
    if (tex01 != 0xf0u) tex01 |= 0x00800000u;
    if (tex10 != 0xf0u) tex10 |= 0x00800000u;
    if (tex11 != 0xf0u) tex11 |= 0x00800000u;
    if (tex00 == 0xf0u) tex00 = tex01 & 0xffu;
    if (tex01 == 0xf0u) tex01 = tex00 & 0xffu;
    if (tex10 == 0xf0u) tex10 = tex11 & 0xffu;
    if (tex11 == 0xf0u) tex11 = tex10 & 0xffu;
  }
  uint tex0x = lerp(tex00, tex01, ufrac), tex1x = lerp(tex10, tex11, ufrac);
  if (translucent)
  {
    if (tex0x == 0xf0u) tex0x = tex1x & 0xffu;
    if (tex1x == 0xf0u) tex1x = tex0x & 0xffu;
  }
  return lerp(tex0x, tex1x, vfrac);
}

// TEXTURE FILTERING (rd.y 1): the board picks a texture's level once per polygon's distance
// (its z and the polygon's texlod) for its own 496x384 pixels, so a polygon seen at a slant (a
// pavement, a wall along the street) takes one level for its near and far ends: too fine far
// away, where a pixel spans several texels and the texel it lands on changes as the camera moves
// (the shimmer of railings, window frames and kerbs), too blurred near. Here the level is each
// pixel's own, from how many texels it spans at this picture's size, between two levels as the
// board blends them, and where the pixel spans many more texels one way than the other it takes
// up to 4 lookups along the longer way (anisotropic) at the level of the shorter: about 40% fewer
// pixels flickering frame to frame in a street (snap_1650), sharp up close. The board's own
// texel lookups and arithmetic (fetch, lerp) are kept
vec2 g_dx, g_dy;
uint channels_avg(uint sum0, uint sum1, uint n) { return ((sum0 / n) & 0xffu) | (((sum1 / n) & 0xffu) << 16); }
uint filtered(vec2 tuv, int max_level)
{
  float lx = length(g_dx), ly = length(g_dy);
  vec2 major = lx >= ly ? g_dx : g_dy;
  float lmaj = max(lx, ly), lmin = max(min(lx, ly), 1e-6);
  int n = int(clamp(ceil(lmaj / lmin), 1.0, 4.0));
  float lod = log2(max(lmaj / float(n), 1e-6));
  float lv = clamp(lod, 0.0, float(max_level));
  int level = int(floor(lv));
  uint frac = uint((lv - float(level)) * 256.0);
  g_texel_px = exp2(lv) * float(n) / max(lmaj, 1e-6);   // SMOOTH CUTOUTS
  uint s0 = 0u, s1 = 0u;
  for (int i = 0; i < n; i++)
  {
    vec2 at = tuv + major * ((float(i) + 0.5) / float(n) - 0.5);
    int uu = int(at.x * 256.0), vv = int(at.y * 256.0);
    uint t = fetch(level, uu, vv);
    if (level < max_level && frac > 0u) t = lerp(t, fetch(level + 1, uu, vv), frac);
    else if ((th0 & 0x1000) != 0 && lod < 0.0) t = lerp(t, fetch(-1, uu, vv), uint(min(int(-lod * 128.0) >> ((th0 >> 10) & 3), 127)));
    s0 += t & 0xffu; s1 += (t >> 16) & 0xffu;
  }
  return channels_avg(s0, s1, uint(n));
}

int fast_log2(float value)                           // log2 with 8 fractional bits
{
  if (value <= 0.0) return 0;
  int ival = floatBitsToInt(value) >> 16;
  int e = (ival >> 7) - 127;
  return (e << 8) | int(log2(1.0 + float(ival & 127) / 128.0) * 256.0);
}

// ---- HD HUD: the texture from the pack, its colours from this polygon's luma and colour ----
int poly_luma_, lumabase_, color_;
vec3 value_color(uint v)
{
  int at = lumabase_ + int(v << 3);                 // the texel value alone: (v << 4) >> 1
  int luma = min(int(texelFetch(u_luma, ivec2(at & 255, at >> 8), 0).r) * poly_luma_ / 256, 0x3f);
  return vec3(texelFetch(u_color, ivec2(luma, color_ & 31), 0).r, texelFetch(u_color, ivec2(luma, 32 + ((color_ >> 5) & 31)), 0).r,
              texelFetch(u_color, ivec2(luma, 64 + ((color_ >> 10) & 31)), 0).r);
}
vec4 hud_texel(ivec2 p, int l, ivec4 box)
{
  p = clamp(p, box.xy, box.zw);
  vec4 a = texelFetch(u_hud, p, l), r = texelFetch(u_hud_rest, p, l);
  uint ab = uint(a.r * 255.0 + 0.5);
  vec3 c = mix(value_color(ab & 15u), value_color(ab >> 4), a.g) + (r.rgb * 255.0 - 128.0) * (2.0 / 255.0);
  return vec4(clamp(c, 0.0, 1.0) * a.b, a.b);
}
vec4 hud_level(vec2 q, vec2 origin, vec2 size, int l)
{
  float k = float(textureSize(u_hud, l).x) / u.hud_w;
  ivec4 box = ivec4(ivec2(floor(origin * k)), ivec2(ceil((origin + size) * k)) - 1);
  vec2 p = (origin + q) * k - 0.5, f = fract(p);
  ivec2 i = ivec2(floor(p));
  return mix(mix(hud_texel(i, l, box), hud_texel(i + ivec2(1, 0), l, box), f.x),
             mix(hud_texel(i + ivec2(0, 1), l, box), hud_texel(i + ivec2(1, 1), l, box), f.x), f.y);
}
float hud_wrap(float x, float size, bool wrap, bool mirror)
{
  if (mirror) { float m = mod(x, 2.0 * size); return m < size ? m : 2.0 * size - m; }
  return wrap ? mod(x, size) : clamp(x, 0.0, size);
}

#ifdef SCENE_DRAWN
// REAL DEPTH between pieces: which way the face looks, in the view (towards the camera)
vec3 facing()
{
  vec3 n = normalize(cross(dFdx(s_view), dFdy(s_view)));
  return dot(n, s_view) > 0.0 ? -n : n;
}
#endif

void main()
{
  gl_SampleMask[0] = -1;                           // every sample the polygon covers (a shader that writes it must always write it)
#ifdef SCENE_DRAWN
  f_par = vec3(gl_FragCoord.w, s_uv * gl_FragCoord.w); f_view = s_view * gl_FragCoord.w;
  vec3 faces = facing();                           // (asked here: before anything is discarded)
#if SCENE_DRAWN == 1
  gl_FragDepth = f_key;
#elif SCENE_DRAWN == 3
  o_group = uvec4(uint(f_group), floatBitsToUint(faces));
#endif
#endif
  // HD HUD: how many texels a pixel spans, before anything is discarded
  vec2 tuv = f_par.yz / f_par.x;
  float span = max(length(vec2(dFdx(tuv.x), dFdy(tuv.x))), length(vec2(dFdx(tuv.y), dFdy(tuv.y))));
  g_dx = dFdx(tuv); g_dy = dFdy(tuv);              // TEXTURE FILTERING
  // EVEN TEXTURE: a place the same at every corner stays the corners' own (on the board's 1/256
  // of a texel), not a hair either side of it, and the lookups spread along the other way only
  if ((f_sun & U_EVEN) != 0) { tuv.x = round(tuv.x * 256.0) / 256.0; g_dx.x = 0.0; g_dy.x = 0.0; }
  if ((f_sun & V_EVEN) != 0) { tuv.y = round(tuv.y * 256.0) / 256.0; g_dx.y = 0.0; g_dy.y = 0.0; }
  // the board's pixel this fragment belongs to
  ivec2 ip = ivec2(floor(gl_FragCoord.xy / u.scale));
  if (ip.x < f_vp.x || ip.x > f_vp.y || ip.y < f_vp.z || ip.y > f_vp.w) discard;
#ifdef SCENE_DRAWN
  if (ip.x >= f_band.x && ip.x <= f_band.y) discard;
#endif
  // REAL DEPTH (rd.x 1): left out where something of the scene is clearly nearer on this pixel
  // (on it and its four neighbours, so that the edges of what is in front stay the board's)
  if (u.rd.x > 0.5 && u.rd.x < 1.5 && (f_sun & REAL) != 0)
  {
    ivec2 at = ivec2(gl_FragCoord.xy), last = textureSize(u_near, 0) - 1;
    float near = texelFetch(u_near, at, 0).r;
    near = min(near, texelFetch(u_near, clamp(at + ivec2(1, 0), ivec2(0), last), 0).r);
    near = min(near, texelFetch(u_near, clamp(at - ivec2(1, 0), ivec2(0), last), 0).r);
    near = min(near, texelFetch(u_near, clamp(at + ivec2(0, 1), ivec2(0), last), 0).r);
    near = min(near, texelFetch(u_near, clamp(at - ivec2(0, 1), ivec2(0), last), 0).r);
#if defined(SCENE_DRAWN) && SCENE_DRAWN == 1
    // (SCENE DRAWN) not what a model sets into its own face with no hole made for it: FILE 3's
    // train has its lit lights so, shallow cones a hundredth behind its front, and only their
    // rims showed. One object's, looking nearly the same way, no further behind than SET_IN: it
    // is the order that says, as on the board
    uvec4 nearest = texelFetch(u_group, at, 0);
    if (nearest.r / uint(GROUPS) == uint(f_group) / uint(GROUPS) && dot(faces, uintBitsToFloat(nearest.gba)) >= INLAID &&
        f_par.x * REAL_SCALE >= texelFetch(u_exact, at, 0).r * SET_IN) near = 0.0;
#endif
    if (f_par.x * REAL_SCALE < near) discard;
  }
#if defined(SCENE_DRAWN) && SCENE_DRAWN == 1
  // REAL DEPTH between pieces (rd.x 1, SCENE DRAWN). The test above is a lenient one: the nearest
  // depth it has is pushed back by eight of the board's pixels of its slope, and a face just
  // behind another passes it. Which of the two shows was then the board's order, one depth a
  // polygon, and that order turns over as the camera moves: a door ajar and the strip of its
  // frame behind the hinge, both sorted by the corners at the hinge, took turns over each other
  // (FILE 3's platform), and a luggage rack's mesh showed through the box it goes into (FILE 3's
  // train). Between two pieces it is the depth on the pixel that tells, as in any engine: a face
  // behind the nearest one is left out. Not when the two are of one group, what the model lays
  // on a face (a sign, a mark: one sort depth for both, and the later one on top, whatever
  // their depths), nor where they are as good as in one plane. Nor where the face lies along the
  // nearest one, looking the same way: another object's sign or mark laid on a wall, which the
  // game may put a hair inside it and count on the order (FILE 1's SALE banners on the store's
  // canopy, the blue frame of a door by FILE 2's pool; a turnstile's two side panels, a hair
  // apart, stay the board's too). Nor, in one object, where it looks nearly the same way: what
  // a model sets into its own face with no hole made for it (the lights' shallow cones in the
  // front of FILE 3's train). And it is kept on a pixel next to one where its own group is the
  // nearest (the edge of what is in front stays the board's, as above)
  if (u.rd.x > 0.5 && u.rd.x < 1.5 && (f_sun & REAL) != 0)
  {
    ivec2 at = ivec2(gl_FragCoord.xy), last = textureSize(u_exact, 0) - 1;
    if (f_par.x * REAL_SCALE < texelFetch(u_exact, at, 0).r * BEHIND)
    {
      uint mine = uint(f_group);
      uvec4 nearest = texelFetch(u_group, at, 0);
      float alike = dot(faces, uintBitsToFloat(nearest.gba));
      if (nearest.r != mine && alike < (nearest.r / uint(GROUPS) == mine / uint(GROUPS) ? INLAID : ALONG) &&
          texelFetch(u_group, clamp(at + ivec2(1, 0), ivec2(0), last), 0).r != mine &&
          texelFetch(u_group, clamp(at - ivec2(1, 0), ivec2(0), last), 0).r != mine &&
          texelFetch(u_group, clamp(at + ivec2(0, 1), ivec2(0), last), 0).r != mine &&
          texelFetch(u_group, clamp(at - ivec2(0, 1), ivec2(0), last), 0).r != mine) discard;
    }
  }
  // REAL DEPTH's ties (rd.x 1, SCENE DRAWN): the board sorts by 16 bits of one depth a polygon, and
  // of two polygons that meet at their sort corners (a ceiling's far end and the wall there) which
  // comes first changes with the last bits from one frame to the next: where the wall goes on
  // above the ceiling it was over it in some frames, a band blinking at the end of FILE 2's long
  // corridor. What lies flat has no depth test here (the board's order is counted on: a floor
  // with no hole under a stairwell drawn after it). Only in such a tie it wins, where it is in
  // front of all that stands on this pixel and its neighbours: two sort depths nearer (f_tie; a
  // dotted shadow on a floor with it. Not a glass or a sprite: what stands is pushed back a
  // little in u_near, and a frame drawn on a glass would be taken for behind it)
  if (u.rd.x > 0.5 && u.rd.x < 1.5 && f_tie != 0)
  {
    ivec2 at = ivec2(gl_FragCoord.xy), last = textureSize(u_near, 0) - 1;
    float stands = texelFetch(u_near, at, 0).r;
    stands = max(stands, texelFetch(u_near, clamp(at + ivec2(1, 0), ivec2(0), last), 0).r);
    stands = max(stands, texelFetch(u_near, clamp(at - ivec2(1, 0), ivec2(0), last), 0).r);
    stands = max(stands, texelFetch(u_near, clamp(at + ivec2(0, 1), ivec2(0), last), 0).r);
    stands = max(stands, texelFetch(u_near, clamp(at - ivec2(0, 1), ivec2(0), last), 0).r);
    if (f_par.x * REAL_SCALE > stands * TIE_NEARER) gl_FragDepth = intBitsToFloat(max(floatBitsToInt(f_key) - f_tie, 1));
  }
#endif
  th0 = f_hdr.x & 0xffff; th2 = f_hdr.y & 0xffff;
  int poly_luma = (f_hdr.x >> 16) & 0xff;
  // SUN shadows: in the shadow of a caster, this polygon's luma with none of the sun's light
  if (u.shadow != 0.0 && (f_sun & 0x100) != 0)
  {
    vec3 at_view = f_view / f_par.x;
    // looked up a little off the polygon, toward the sun (more so the more it faces across the
    // light): on a face the light only grazes (a kerb's side) the map's texels around it are
    // nearer the sun than the face itself, and its own depth shadowed it in patches that came
    // and went from one picture to the next
    vec3 n = cross(dFdx(at_view), dFdy(at_view));
    vec3 to_sun = -normalize(u.m2.xyz);
    if (dot(n, n) > 0.0)
    {
      n = normalize(n);
      if (dot(n, to_sun) < 0.0) n = -n;
      float texel_size = 2.0 * u.texel / length(u.m0.xyz);
      at_view += n * texel_size * (1.0 + 2.0 * (1.0 - dot(n, to_sun)));
    }
    vec4 p = vec4(at_view, 1.0);
    vec3 m = vec3(dot(u.m0, p), dot(u.m1, p), dot(u.m2, p));
    vec2 at = m.xy * 0.5 + 0.5;
    // soft: 4 x 4 lookups a texel apart, each between 4 texels (the sampler's own blend), a
    // tent 5 texels wide; a thin caster (a rail, a pole) shades a soft line instead of a row of
    // dots, and an edge moves smoothly from one texel to the next
    float lit = 0.0;
    for (int y = 0; y < 4; y++)
      for (int x = 0; x < 4; x++) lit += texture(u_shadow, vec3(at + (vec2(x, y) - 1.5) * u.texel, m.z));
    lit /= 16.0;
    // and fading out towards the end of the map's reach (shadow_range), not cut off there
    lit = mix(lit, 1.0, smoothstep(0.7 * u.pad, u.pad, at_view.z));
    lit = mix(1.0, lit, u.shadow_k);
    poly_luma = int(mix(float(f_sun & 0xff), float(poly_luma), lit) + 0.5);
  }
  if ((th0 & 0x8000) != 0 && ((ip.x ^ ip.y) & 1) == 0 && u.smooth_checker == 0.0) discard;   // checkerboard transparency
  translucent = (th0 & 0x2000) != 0;
  if ((th0 & 0x4000) != 0 && f_hud != 0 && u.hud_k > 0.0)
  {
    poly_luma_ = poly_luma; lumabase_ = ((f_hdr.y >> 16) & 0xff) << 7; color_ = f_hdr.z;
    vec2 size = vec2(float(32 << (th0 & 7)), float(32 << ((th0 >> 3) & 7)));
    bool mirr_x = (th0 & 0x100) != 0, mirr_y = (th0 & 0x200) != 0;
    vec2 q = vec2(hud_wrap(tuv.x, size.x, (th0 & 0x40) != 0, mirr_x), hud_wrap(tuv.y, size.y, (th0 & 0x80) != 0, mirr_y));
    uint at = texelFetch(u_hud_table, ivec2(f_hud & 255, f_hud >> 8), 0).r;
    vec2 origin = vec2(float(at & 0xffffu), float(at >> 16));
    int last = textureQueryLevels(u_hud) - 1;
    float lod = clamp(log2(max(span * u.hud_k, 1e-4)), 0.0, float(last));
    int l = int(floor(lod));
    vec4 c = hud_level(q, origin, size, l);
    if (l < last && lod > float(l)) c = mix(c, hud_level(q, origin, size, l + 1), lod - float(l));
    if (translucent)
    {
      // as the board, alpha below 50% is not drawn; with several samples a pixel, the texture's
      // alpha says how many of them are drawn instead, so its painted soft edge stays soft (the
      // lock-on ring) and still nothing is blended with what is behind
      int k = SAMPLES > 1 ? int(c.a * float(SAMPLES) + 0.5) : (c.a < 0.5 ? 0 : 1);
      if (k <= 0) discard;
      if (SAMPLES > 1 && k < SAMPLES)
      {
        int turn = (int(gl_FragCoord.x) + int(gl_FragCoord.y) * 3) & (SAMPLES - 1);         // which of them, varied a little from pixel to pixel
        int m = (1 << k) - 1;
        gl_SampleMask[0] = ((m << turn) | (m >> (SAMPLES - turn))) & ((1 << SAMPLES) - 1);
      }
    }
    finish(c.rgb / max(c.a, 1e-4), 1.0);
    return;
  }
  // HDR LIGHTING: the polygon's light past the board's 255 (only the scene's; 0: none)
  float past = u.fx.x > 0.0 && (f_sun & SCENE) != 0 ? float((f_sun >> 12) & 0xfff) / 255.0 : 0.0;
  float luma_hdr = 0.0;                              // the luma past 63, 0 below
  float alpha = 1.0;                                 // SMOOTH CUTOUTS: how much of an edge's pixel is drawn
  int luma;
  if ((th0 & 0x4000) == 0)
  {
    luma = poly_luma >> 2;
    if (past > 1.0 && float(poly_luma) * past * 0.25 > 63.0) luma_hdr = float(poly_luma) * past * 0.25;
  }
  else
  {
    float z = 1.0 / f_par.x;
    int max_level = 4 + min(th0 & 7, (th0 >> 3) & 7);
    int mml = -f_hdr.w + fast_log2(z);
    int level = clamp(mml >> 7, 0, max_level);
    uint t;
    if (u.rd.y > 0.5) t = filtered(tuv, max_level);   // TEXTURE FILTERING
    else                                               // the board's level
    {
      int u = int(f_par.y * z * 256.0), v = int(f_par.z * z * 256.0);
      if ((f_sun & U_EVEN) != 0) u = int(tuv.x * 256.0);   // EVEN TEXTURE
      if ((f_sun & V_EVEN) != 0) v = int(tuv.y * 256.0);
      t = fetch(level, u, v);
      if (mml > 0 && level < max_level) t = lerp(t, fetch(level + 1, u, v), uint((mml & 127) << 1));
      else if ((th0 & 0x1000) != 0 && mml < 0) t = lerp(t, fetch(-1, u, v), uint(min((-mml) >> ((th0 >> 10) & 3), 127)));
      float lv = float(level) + (mml > 0 && level < max_level ? float(mml & 127) / 128.0 : 0.0);
      g_texel_px = exp2(lv) / max(max(length(g_dx), length(g_dy)), 1e-6);   // SMOOTH CUTOUTS
    }
    if (translucent)
    {
      // SMOOTH CUTOUTS: the scene's see-through textures (not the checkered ones, nor when the
      // nearest depth is drawn: that keeps the board's half; vk_renderer draw_3d picks the same).
      // REAL DEPTH between pieces' depth is what the picture draws solid of them, no more: with
      // the board's half a grating's holes, its texels blended at a distance, hid what is behind
      // it, and the picture drew those holes open on nothing (FILE 1's fire escapes: their
      // landings' ends blinked pale as the camera moved)
      if (u.rd.z > 0.5 && (u.rd.x < 1.5 || EXACT) && (f_sun & SCENE) != 0 && (th0 & 0x8000) == 0 && f_hud == 0)
      {
        alpha = soft_alpha(t);
        if (u.rd.z < 1.5 ? alpha < 0.999 : alpha <= 0.001 || alpha >= 0.999) discard;
        if (u.rd.z < 1.5) alpha = 1.0;
      }
      else if (t < 0x00400000u) discard;             // alpha below 50%
      t &= 0xffu;
    }
    int at = (((f_hdr.y >> 16) & 0xff) << 7) + int(t >> 1);
    int texel_luma = int(texelFetch(u_luma, ivec2(at & 255, at >> 8), 0).r);
    luma = min(texel_luma * poly_luma / 256, 0x3f);
    if (past > 1.0 && float(texel_luma * poly_luma) * past / 256.0 > 63.0) luma_hdr = float(texel_luma * poly_luma) * past / 256.0;
  }
  // past the board's white the colour goes on in proportion (HDR LIGHTING)
  finish(lut(luma, f_hdr.z) * (luma_hdr > 63.0 ? luma_hdr / 63.0 : 1.0), alpha);
  // SMOOTH CUTOUTS: an edge's glow added in proportion (its blend keeps what is behind)
  if (u.rd.z > 1.5) o_glow = vec4(o_glow.rgb * alpha, 0.0);
}
