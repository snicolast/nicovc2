#version 450
// Joins the back planes, the 3D picture and the front planes
layout(location = 0) in vec2 f_uv;
layout(set = 0, binding = 0) uniform sampler2D u_back;
layout(set = 0, binding = 1) uniform sampler2D u_3d;
layout(set = 0, binding = 2) uniform sampler2D u_front;
// HD HUD (hud_pack.h): the front planes' tiles (tile_tag() in NicoEngine's model2/scene/tile_planes.h) and the frame's pens, the pack
// (per pixel: two pens, how far between them, alpha / what is left over) and where its entries are
layout(set = 0, binding = 3) uniform usampler2D u_ref;
layout(set = 0, binding = 4) uniform sampler2D u_pens;
layout(set = 0, binding = 5) uniform sampler2D u_hud;
layout(set = 0, binding = 6) uniform sampler2D u_hud_rest;
layout(set = 0, binding = 7) uniform usampler2D u_hud_table;
// BLOOM (vk_renderer.h): the glow as the polygons wrote it (its alpha: the HUD's polygons, which
// the bloom stays off), blurred a little and much; HDR LIGHTING: the exposures (exposure: which)
layout(set = 0, binding = 8) uniform sampler2D u_glow;
layout(set = 0, binding = 9) uniform sampler2D u_bloom_tight;
layout(set = 0, binding = 10) uniform sampler2D u_bloom_wide;
layout(set = 0, binding = 11) uniform sampler2D u_exposure0;
layout(set = 0, binding = 12) uniform sampler2D u_exposure1;
// saturation and inv_gamma: COLOR SATURATION and GAMMA (1: the picture as the board made it)
// across: the picture's width over the board's (wide screen: the 2D planes stay in the middle)
// sharpen: SHARPEN's strength (0: off); fxaa: ANTI-ALIASING FXAA (1: on)
// hud_k: HD HUD's pixels per board pixel (0: the board's HUD), hud_w the width of its atlas as
// dumped, screen: window pixels per board pixel, soft: FILTER SMOOTH
// sky: the smooth sky, the back planes drawn at the board's size alone and this the picture's x
// narrowed to reach them (VideoHost::back_squeeze; 0: drawn already as wide as the picture)
// sky_wide: SKY TURN, the back planes drawn over the whole of their buffer (the sky, 1 for sky);
// sky_dx, sky_dy, sky_zoom: with it, MOTION SMOOTH's pictures between frames: the sky not yet
// all the way to where this frame has it, a board pixel (x, y) of the picture shown from
// (middle + (x - middle) * sky_zoom - sky_dx, y * sky_zoom - sky_dy) of this frame's back planes
// (the camera's focus between the last frame's and this one's: the sky zooms as the 3D does)
// bloom: BLOOM's strength (0: off); hdr: HDR LIGHTING (the sky's exposure and tone)
layout(push_constant) uniform Push { float have_3d; float saturation; float inv_gamma; float across; float sharpen; float fxaa;
                                     float hud_k; float hud_w; float screen; float soft; float sky; float sky_wide;
                                     float bloom; float hdr; float exposure; float sky_dx; float sky_dy; float sky_zoom; } u;
layout(location = 0) out vec4 o_color;

// Wide screen: the 2D planes keep the board's size, in the middle, and come with sides of their
// own, MARGIN board pixels each (wide_hud.h): the back planes' maps go on there (the sky), the
// front planes have the HUD's corners moved out and the shot flash
const float W = 496.0, MARGIN = 420.0;
float across(float x) { return (x - 0.5) * u.across + 0.5; }

// The 3D picture at `p` (in its texels), always blended between the four nearest: the edge
// smoothing below needs it whatever FILTER the sampler has
vec4 tap(vec2 p)
{
  vec2 q = p - 0.5, f = fract(q);
  ivec2 i = ivec2(floor(q)), m = textureSize(u_3d, 0) - 1;
  vec4 a = texelFetch(u_3d, clamp(i, ivec2(0), m), 0), b = texelFetch(u_3d, clamp(i + ivec2(1, 0), ivec2(0), m), 0);
  vec4 c = texelFetch(u_3d, clamp(i + ivec2(0, 1), ivec2(0), m), 0), d = texelFetch(u_3d, clamp(i + ivec2(1, 1), ivec2(0), m), 0);
  return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
// How bright a texel looks for finding edges; the empty ones (the planes behind show) count too
float edge_luma(vec4 c) { return dot(c.rgb, vec3(0.299, 0.587, 0.114)) * 0.75 + c.a * 0.25; }

// FXAA (fast approximate anti-aliasing, after Timothy Lottes' idea): where the brightness
// changes sharply, the edge's direction is taken from the four diagonal neighbours and the
// picture is blended along it, never across, so edges soften and detail stays
vec4 fxaa(vec2 uv)
{
  vec2 p = uv * vec2(textureSize(u_3d, 0));
  vec4 m = tap(p);
  float lm = edge_luma(m);
  float nw = edge_luma(tap(p + vec2(-1.0, -1.0))), ne = edge_luma(tap(p + vec2(1.0, -1.0)));
  float sw = edge_luma(tap(p + vec2(-1.0, 1.0))), se = edge_luma(tap(p + vec2(1.0, 1.0)));
  float lo = min(lm, min(min(nw, ne), min(sw, se))), hi = max(lm, max(max(nw, ne), max(sw, se)));
  if (hi - lo < max(0.0312, hi * 0.125)) return m;   // no edge here
  vec2 dir = vec2((sw + se) - (nw + ne), (nw + sw) - (ne + se));
  float reduce = max((nw + ne + sw + se) * (0.25 / 8.0), 1.0 / 128.0);
  dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + reduce), vec2(-8.0), vec2(8.0));
  vec4 near = 0.5 * (tap(p + dir * (1.0 / 3.0 - 0.5)) + tap(p + dir * (2.0 / 3.0 - 0.5)));
  vec4 far = near * 0.5 + 0.25 * (tap(p - dir * 0.5) + tap(p + dir * 0.5));
  float lf = edge_luma(far);
  return lf < lo || lf > hi ? near : far;            // the long blend when it stays within the edge
}

// ---- The smooth sky ----
// The sky is a photograph of clouds cut in tiles of 16 colours each, a board pixel being 3 or 4 of
// the window's: drawn as it is it shows square steps and bands. Here it is stretched straight
// from the board's 496 columns over the whole picture (not with the board's pixels repeated
// column by column for the wide sides first) with a cubic B-spline: each window pixel a weighted
// mean of the 4 x 4 board pixels around it, smooth to its second derivative, so no pixel edges
// and no flat bands are left, and the clouds keep their shapes
vec4 bspline(float t)
{
  float s = 1.0 - t, t2 = t * t, t3 = t2 * t;
  return vec4(s * s * s, 3.0 * t3 - 6.0 * t2 + 4.0, -3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0, t3) * (1.0 / 6.0);
}
// SKY TURN with MOTION SMOOTH: where the back planes' board pixel b (in the buffer, its sides
// too) of a picture between frames is in this frame's
vec2 sky_moved(vec2 b)
{
  return vec2(MARGIN + W * 0.5 + (b.x - MARGIN - W * 0.5) * u.sky_zoom - u.sky_dx, b.y * u.sky_zoom - u.sky_dy);
}
vec3 sky(float x, float y)
{
  // x: the picture's x, 0..1 over the board's 4:3 picture (less or more at the wide sides)
  vec2 p = sky_moved(vec2(MARGIN + W * 0.5 + (x - 0.5) * W * u.sky, y * float(textureSize(u_back, 0).y))) - 0.5;
  vec2 f = fract(p);
  ivec2 i = ivec2(floor(p)) - 1;
  vec4 wx = bspline(f.x), wy = bspline(f.y);
  int x0 = int(MARGIN), x1 = int(MARGIN + W) - 1, y1 = textureSize(u_back, 0).y - 1;
  if (u.sky_wide > 0.0) { x0 = 0; x1 = textureSize(u_back, 0).x - 1; }
  vec3 c = vec3(0.0);
  for (int b = 0; b < 4; b++)
  {
    int yy = clamp(i.y + b, 0, y1);
    vec3 row = vec3(0.0);
    for (int a = 0; a < 4; a++) row += wx[a] * texelFetch(u_back, ivec2(clamp(i.x + a, x0, x1), yy), 0).rgb;
    c += wy[b] * row;
  }
  return c;
}

// ---- HD HUD ----
const uint UNDER = 1u << 30, WHOLE = 1u << 31;
vec3 pen(uint bank, uint i) { uint n = (bank << 4 | i) & 0xfffu; return texelFetch(u_pens, ivec2(n & 63u, n >> 6), 0).rgb; }

// one pixel of the pack at level l: its colour from the pens of the moment, times its alpha
vec4 hud_texel(ivec2 p, int l, uint bank)
{
  p = clamp(p, ivec2(0), textureSize(u_hud, l) - 1);
  vec4 a = texelFetch(u_hud, p, l), r = texelFetch(u_hud_rest, p, l);
  uint ab = uint(a.r * 255.0 + 0.5);
  vec3 c = mix(pen(bank, ab & 15u), pen(bank, ab >> 4), a.g) + (r.rgb * 255.0 - 128.0) * (2.0 / 255.0);
  return vec4(clamp(c, 0.0, 1.0) * a.b, a.b);
}
uint ref_at(ivec2 p) { return texelFetch(u_ref, clamp(p, ivec2(0), textureSize(u_ref, 0) - 1), 0).r; }
// the pack's pixel g of level l laid over the front planes (k of them a board pixel): it is the
// pixel of the tile under it, wherever that tile sits in the atlas, so neighbours on the screen
// blend as on the screen; nothing where no tile is replaced
// how far (board pixels) a picture may be painted past its tiles' edge, where nothing else is drawn
const int SPILL = 3;
vec4 hud_tap(ivec2 g, float k, int l)
{
  vec2 c = (vec2(g) + 0.5) / k;
  ivec2 bp = ivec2(floor(c));
  uint r = ref_at(bp);
  ivec2 off = ivec2(0);
  if ((r & 0xffffu) == 0u)
  {
    // just outside a replaced tile of a whole piece, over nothing of the front planes: the
    // nearest such tile's picture, carried on past its edge (into what was painted around the
    // piece in the atlas; a tile's copy alone may sit next to another picture there)
    if (texelFetch(u_front, clamp(bp, ivec2(0), textureSize(u_front, 0) - 1), 0).a > 0.0) return vec4(0.0);
    for (int d = 1; d <= SPILL && (r & 0xffffu) == 0u; d++)
      for (int n = 0; n < 8 && (r & 0xffffu) == 0u; n++)
      {
        ivec2 dir = ivec2(n < 4 ? ivec4(1, -1, 0, 0)[n] : ivec4(1, -1, 1, -1)[n - 4], n < 4 ? ivec4(0, 0, 1, -1)[n] : ivec4(1, 1, -1, -1)[n - 4]);
        uint rr = ref_at(bp + dir * d);
        if ((rr & 0xffffu) != 0u && (rr & (UNDER | WHOLE)) == WHOLE) { r = rr; off = dir * d; }
      }
  }
  uint entry = r & 0xffffu;
  if (entry == 0u) return vec4(0.0);
  uint at = texelFetch(u_hud_table, ivec2(entry & 255u, entry >> 8), 0).r;
  vec2 q = vec2(float(at & 0xffffu), float(at >> 16)) + vec2(float((r >> 16) & 7u), float((r >> 19) & 7u)) - vec2(off) + fract(c);
  ivec2 p = ivec2(floor(q * k));
  // past the edge, only what was painted around this tile's column (or row, or both at a corner:
  // the pens' top byte says whose pixel it is, Pack::load), not the next tile's picture (one heart
  // of the sheet's three, where the second is painted on)
  if (off != ivec2(0))
  {
    uint whose = uint(texelFetch(u_hud, clamp(p, ivec2(0), textureSize(u_hud, l) - 1), l).a * 255.0 + 0.5);
    uvec2 cell = (uvec2(at & 0xffffu, at >> 16) >> 3u) & 7u, near = uvec2((whose - 1u) & 7u, (whose - 1u) >> 3u);
    if (whose != 0u && (whose == 255u || (off.x != 0 && near.x != cell.x) || (off.y != 0 && near.y != cell.y))) return vec4(0.0);
  }
  return hud_texel(p, l, (r >> 22) & 0xffu);
}
vec4 hud_level(vec2 b, int l)
{
  float k = float(textureSize(u_hud, l).x) / u.hud_w;
  vec2 p = b * k - 0.5, f = fract(p);
  ivec2 i = ivec2(floor(p));
  return mix(mix(hud_tap(i, k, l), hud_tap(i + ivec2(1, 0), k, l), f.x), mix(hud_tap(i + ivec2(0, 1), k, l), hud_tap(i + ivec2(1, 1), k, l), f.x), f.y);
}
// the pack at b (pixels of the front planes), at the window's level of detail
vec4 hud_sample(vec2 b)
{
  int last = textureQueryLevels(u_hud) - 1;
  float lod = clamp(log2(max(u.hud_k / u.screen, 1e-4)), 0.0, float(last));
  int l = int(floor(lod));
  vec4 c = hud_level(b, l);
  return l < last && lod > float(l) ? mix(c, hud_level(b, l + 1), lod - float(l)) : c;
}
// the front planes at p, the replaced tiles' own pixels left out (a transparent pixel of one keeps
// what the plane below shows there)
vec4 front_tap(ivec2 p)
{
  p = clamp(p, ivec2(0), textureSize(u_front, 0) - 1);
  uint r = texelFetch(u_ref, p, 0).r;
  return (r & 0xffffu) != 0u && (r & UNDER) == 0u ? vec4(0.0) : texelFetch(u_front, p, 0);
}
vec4 front_hd(vec2 uv)
{
  vec2 b = uv * vec2(textureSize(u_front, 0));
  ivec2 ip = ivec2(floor(b));
  vec4 f;
  if (u.soft > 0.0)
  {
    vec2 p = b - 0.5, t = fract(p);
    ivec2 i = ivec2(floor(p));
    f = mix(mix(front_tap(i), front_tap(i + ivec2(1, 0)), t.x), mix(front_tap(i + ivec2(0, 1)), front_tap(i + ivec2(1, 1)), t.x), t.y);
  }
  else f = front_tap(ip);
  bool near = false;
  for (int y = -1 - SPILL; y <= 1 + SPILL; y++)
    for (int x = -1 - SPILL; x <= 1 + SPILL; x++) near = near || (ref_at(ip + ivec2(x, y)) & 0xffffu) != 0u;
  if (!near) return f;
  vec4 h = hud_sample(b);
  return h + f * (1.0 - h.a);
}

// HDR LIGHTING: poly.frag's tone curve
const float KNEE = 0.9;
vec3 tone(vec3 x)
{
  vec3 over = max(x - KNEE, 0.0);
  return min(x, vec3(KNEE)) + (1.0 - KNEE) * (1.0 - exp(-over / (1.0 - KNEE)));
}

void main()
{
  // empty texels are (0,0,0,0), so filtered colours come out premultiplied by their alpha
  float x = across(f_uv.x);
  float side = (x * W + MARGIN) / (W + 2.0 * MARGIN);
  vec3 c = u.sky > 0.0 ? sky(x, f_uv.y)
                       : texture(u_back, sky_moved(vec2(side, f_uv.y) * vec2(textureSize(u_back, 0))) / vec2(textureSize(u_back, 0))).rgb;
  if (u.hdr > 0.0) c = tone(c * (u.exposure > 0.5 ? texelFetch(u_exposure1, ivec2(0), 0).r : texelFetch(u_exposure0, ivec2(0), 0).r));
  vec4 d = (u.fxaa > 0.0 && u.have_3d > 0.0 ? fxaa(f_uv) : texture(u_3d, f_uv)) * u.have_3d;
  // SHARPEN, contrast adaptive like AMD's CAS (Sega Rally 2's): detail comes back after the
  // anti-aliasing and the stretching, flat areas and strong edges are left alone (no halos)
  if (u.sharpen > 0.0 && d.a > 0.0)
  {
    vec2 t = 1.0 / vec2(textureSize(u_3d, 0));
    vec3 a = texture(u_3d, f_uv - vec2(0.0, t.y)).rgb, b = texture(u_3d, f_uv - vec2(t.x, 0.0)).rgb;
    vec3 e = texture(u_3d, f_uv + vec2(t.x, 0.0)).rgb, g = texture(u_3d, f_uv + vec2(0.0, t.y)).rgb;
    vec3 lo = min(d.rgb, min(min(a, b), min(e, g))), hi = max(d.rgb, max(max(a, b), max(e, g)));
    vec3 amp = sqrt(clamp(min(lo, 1.0 - hi) / max(hi, vec3(1e-4)), 0.0, 1.0));
    vec3 w = -amp * mix(0.125, 0.2, u.sharpen);
    d.rgb = max((a + b + e + g) * w + d.rgb, 0.0) / (1.0 + 4.0 * w);
  }
  c = c * (1.0 - d.a) + d.rgb;
  // BLOOM: the glow over the scene and the sky (light spills over both), the more the darker
  // what it falls on (a bright wall needs little), not over the HUD's polygons
  if (u.bloom > 0.0)
  {
    vec3 glow = texture(u_bloom_tight, f_uv).rgb * 0.6 + texture(u_bloom_wide, f_uv).rgb * 0.8;
    float hud = texture(u_glow, f_uv).a;
    c += glow * u.bloom * (1.0 - hud) * (1.0 - 0.5 * clamp(c, 0.0, 1.0));
  }
  vec4 f = u.hud_k > 0.0 ? front_hd(vec2(side, f_uv.y)) : texture(u_front, vec2(side, f_uv.y));
  c = c * (1.0 - f.a) + f.rgb;
  c = mix(vec3(dot(c, vec3(0.299, 0.587, 0.114))), c, u.saturation);
  if (u.inv_gamma != 1.0) c = pow(max(c, vec3(0.0)), vec3(u.inv_gamma));
  o_color = vec4(c, 1.0);
}
