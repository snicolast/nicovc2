#version 450
// The main menu's background, moving under the menu (vk_renderer.h, set_backdrop): the picture
// covering the window with a slow breathing zoom and drift, a smoke of blue haze rolling over
// it, the siren stripes (blue at the top left, red at the bottom right) flashing in turn, a radar
// ping going out from the sight in the picture with its red dot blinking, and a glint of light
// sweeping across every 7 s. Behind the options it is the blurred picture, darker, drifting.
// After Sega Rally 2's backdrop.frag.
layout(location = 0) in vec2 f_uv;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D u_pic;
layout(set = 0, binding = 1) uniform sampler2D u_small;   // an eighth of its size, box-filtered (also where the sirens light)
layout(push_constant) uniform Params {
  float t;               // seconds
  float screen_aspect;   // width / height of the window
  float pic_aspect;      // ... of the picture
  float blurred;         // 1: behind the options
  float height;          // window height in pixels
} pc;

const float TAU = 6.2831853;
const vec2 SIGHT = vec2(0.492, 0.172);   // the sight in the picture (its fractions)
const float ANCHOR_X = 0.15;             // a narrower window keeps this much of the cut on the left

// window fractions to picture fractions: the picture covers the window, cut at the sides or at
// the top and bottom
vec2 cover(vec2 s)
{
  float sa = pc.screen_aspect, pa = pc.pic_aspect;
  if (sa > pa) return vec2(s.x, 0.5 + (s.y - 0.5) * pa / sa);
  return vec2(ANCHOR_X * (1.0 - sa / pa) + s.x * sa / pa, s.y);
}

// smooth (B-spline) filtering from four bilinear taps, for the small blurred picture
vec4 cubic(float v)
{
  vec4 n = vec4(1.0, 2.0, 3.0, 4.0) - v;
  vec4 s = n * n * n;
  float x = s.x, y = s.y - 4.0 * s.x, z = s.z - 4.0 * s.y + 6.0 * s.x;
  return vec4(x, y, z, 6.0 - x - y - z) / 6.0;
}
vec3 smooth_sample(vec2 p)
{
  vec2 size = vec2(textureSize(u_small, 0));
  p = p * size - 0.5;
  vec2 f = fract(p);
  p -= f;
  vec4 xc = cubic(f.x), yc = cubic(f.y);
  vec4 c = p.xxyy + vec2(-0.5, 1.5).xyxy;
  vec4 s = vec4(xc.xz + xc.yw, yc.xz + yc.yw);
  vec4 o = (c + vec4(xc.yw, yc.yw) / s) / size.xxyy;
  vec3 s0 = texture(u_small, o.xz).rgb, s1 = texture(u_small, o.yz).rgb;
  vec3 s2 = texture(u_small, o.xw).rgb, s3 = texture(u_small, o.yw).rgb;
  float sx = s.x / (s.x + s.y), sy = s.z / (s.z + s.w);
  return mix(mix(s3, s2, sx), mix(s1, s0, sx), sy);
}

vec3 hash3(vec2 p)
{
  vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
  q += dot(q, q.yxz + 33.33);
  return fract((q.xxy + q.yzz) * q.zyx);
}
float vnoise(vec2 p)
{
  vec2 i = floor(p), f = fract(p);
  f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
  float a = hash3(i).x, b = hash3(i + vec2(1, 0)).x, c = hash3(i + vec2(0, 1)).x, d = hash3(i + vec2(1, 1)).x;
  return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float fbm(vec2 p)
{
  const mat2 turn = mat2(0.8, -0.6, 0.6, 0.8);
  float v = 0.0, a = 0.5;
  for (int i = 0; i < 4; i++) { v += a * vnoise(p); p = turn * p * 2.03 + 11.7; a *= 0.5; }
  return v / 0.9375;
}

void main()
{
  float t = pc.t;
  vec2 uv = f_uv;
  if (pc.blurred > 0.5)
  {
    float zoom = 1.08 + 0.04 * sin(TAU * t / 15.0);
    float room = (1.0 - 1.0 / zoom) * 0.45;
    vec2 drift = room * vec2(sin(TAU * t / 22.5), sin(TAU * t / 18.5 + 1.3));
    vec3 col = smooth_sample(cover((uv - 0.5) / zoom + 0.5 + drift)) * 0.6;
    col += (hash3(gl_FragCoord.xy + fract(t) * 91.0).x - 0.5) / 255.0;
    o_color = vec4(col, 1.0);
    return;
  }

  // 1. The picture, zoomed a little about the three cops and breathing every 19 s, drifting
  float zoom = 1.05 + 0.02 * sin(TAU * t / 19.0);
  vec2 centre = vec2(0.3, 0.3);         // (high: the heads stay in)
  vec2 pan = vec2(0.010 * sin(TAU * t / 23.5), 0.006 * sin(TAU * t / 20.5 + 0.7));
  vec2 p = cover(centre + (uv - centre) / zoom + pan);   // where in the picture
  vec3 pic = texture(u_pic, p).rgb;
  vec3 col = pic;
  vec2 q = vec2(p.x * pc.pic_aspect, p.y);                 // picture height = 1, follows the zoom

  // 2. Blue haze rolling slowly to the left over the dark of the picture (not over the cops)
  float dark = 1.0 - smoothstep(0.10, 0.45, dot(pic, vec3(0.3, 0.5, 0.2)));
  float smoke = fbm(vec2(q.x * 1.6 + t * 0.03, q.y * 2.2 - t * 0.01)) * fbm(vec2(q.x * 0.8 + t * 0.05, q.y * 1.4) + 4.1);
  col += vec3(0.10, 0.22, 0.55) * smoothstep(0.15, 0.55, smoke) * dark * 0.35;

  // 3. The siren: the blue stripes at the top left and the red ones at the bottom right glow
  // in turn, about 1.3 times a second, each with a soft light around it
  float beat = t * 1.3;
  float blue_on = pow(0.5 + 0.5 * sin(TAU * beat), 3.0), red_on = pow(0.5 + 0.5 * sin(TAU * beat + 3.14159), 3.0);
  // Where the light falls comes from the colour of the small blurred picture, not from each
  // pixel: the picture is a JPEG (colour kept at half size in 8x8 blocks) with fine dark lines
  // across it, and its per-pixel colour turned those into dark speckles along the stripes when
  // they lit up. How much each pixel takes comes from its brightness against the blur around it
  // (the JPEG keeps brightness clean), so the stripes keep their sharp edges and the dark gaps.
  vec3 near = smooth_sample(p);
  const vec3 LUMA = vec3(0.299, 0.587, 0.114);
  float lit = min(dot(pic, LUMA) / max(dot(near, LUMA), 0.03), 1.5);
  float blue_px = smoothstep(0.05, 0.35, near.b - max(near.r, near.g)) * lit * (1.0 - smoothstep(0.15, 0.40, length((p - vec2(0.05, 0.12)) * vec2(1.6, 1.0))));
  float red_px = smoothstep(0.05, 0.35, near.r - max(near.g, near.b)) * lit * (1.0 - smoothstep(0.12, 0.40, length((p - vec2(0.92, 0.82)) * vec2(1.6, 1.0))));
  float blue_air = exp(-pow(length((p - vec2(0.04, 0.08)) * vec2(pc.pic_aspect, 1.0)) / 0.45, 2.0));
  float red_air = exp(-pow(length((p - vec2(0.95, 0.88)) * vec2(pc.pic_aspect, 1.0)) / 0.45, 2.0));
  col += vec3(0.25, 0.55, 1.0) * blue_on * (blue_px * 0.9 + blue_air * 0.22);
  col += vec3(1.0, 0.18, 0.12) * red_on * (red_px * 0.9 + red_air * 0.22);

  // 4. The sight: a ring going out from it every 3.5 s, and its red dot blinking
  vec2 d = (p - SIGHT) * vec2(pc.pic_aspect, 1.0);
  float r = length(d);
  float ping = fract(t / 3.5);
  float radius = 0.02 + 0.30 * ping;
  float ring = exp(-pow((r - radius) / 0.006, 2.0)) * (1.0 - ping) * smoothstep(0.0, 0.05, ping);
  col += vec3(0.35, 0.65, 1.0) * ring * 0.8;
  float blink = 0.5 + 0.5 * sin(TAU * t / 1.1);
  col += vec3(1.0, 0.12, 0.10) * exp(-pow(r / 0.012, 2.0)) * blink * 0.9;
  col += vec3(1.0, 0.15, 0.10) * exp(-pow(r / 0.05, 2.0)) * blink * 0.12;

  // 5. A glint of light sweeping across from the left every 7 s, brighter on what is bright
  vec2 dir = normalize(vec2(0.35, 1.0));
  float across = q.x * dir.y - q.y * dir.x;
  float phase = fract(t / 7.0);
  float sweep = exp(-pow((across - mix(-0.6, pc.pic_aspect + 0.2, phase)) / 0.05, 2.0)) * smoothstep(0.0, 0.1, phase) * smoothstep(1.0, 0.85, phase);
  col += vec3(0.85, 0.92, 1.0) * sweep * (0.08 + 0.45 * smoothstep(0.35, 0.9, max(pic.r, max(pic.g, pic.b))));

  // a little noise so the slow gradients do not band
  col += (hash3(gl_FragCoord.xy + fract(t) * 91.0).x - 0.5) / 255.0;
  o_color = vec4(col, 1.0);
}
