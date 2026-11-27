#version 450
// BLOOM: the glow the polygons wrote (poly.frag's o_glow) reduced to half the board's size, then
// blurred across and down, a little (the tight halo round a flame) and much (the wide glow)
layout(location = 0) in vec2 f_uv;
layout(set = 0, binding = 0) uniform sampler2D u_glow;   // the 3D picture's size
layout(set = 0, binding = 1) uniform sampler2D u_a;      // the half size ones
layout(set = 0, binding = 2) uniform sampler2D u_b;
layout(set = 0, binding = 3) uniform sampler2D u_c;
// source: which of them is read; mode: 0 reduce, 1 blur across, 2 blur down; spread: of the blur
// taps; taps: reducing, how many a side (each the mean of 2 x 2 texels)
layout(push_constant) uniform Push { float source; float mode; float spread; float taps; } u;
layout(location = 0) out vec4 o_color;

vec4 at(vec2 uv)
{
  return u.source < 0.5 ? texture(u_glow, uv) : u.source < 1.5 ? texture(u_a, uv) : u.source < 2.5 ? texture(u_b, uv) : texture(u_c, uv);
}
vec2 texel()
{
  return 1.0 / vec2(u.source < 0.5 ? textureSize(u_glow, 0) : u.source < 1.5 ? textureSize(u_a, 0) : u.source < 2.5 ? textureSize(u_b, 0) : textureSize(u_c, 0));
}

void main()
{
  vec2 t = texel();
  if (u.mode < 0.5)
  {
    // the mean of the block of the 3D picture under this pixel: taps x taps lookups 2 texels
    // apart, each between 4 texels
    int n = int(u.taps);
    vec3 sum = vec3(0.0);
    for (int y = 0; y < n; y++)
      for (int x = 0; x < n; x++) sum += at(f_uv + (vec2(x, y) - 0.5 * float(n - 1)) * 2.0 * t).rgb;
    o_color = vec4(sum / float(n * n), 1.0);
    return;
  }
  // a Gaussian over 17 texels in 9 lookups (each between two), `spread` times as wide
  vec2 d = (u.mode < 1.5 ? vec2(t.x, 0.0) : vec2(0.0, t.y)) * u.spread;
  const float offset[5] = float[](0.0, 1.4117647, 3.2941176, 5.1764706, 7.0588235);
  const float weight[5] = float[](0.1964825, 0.2969069, 0.0944703, 0.0103813, 0.0003740);
  vec3 sum = at(f_uv).rgb * weight[0];
  for (int i = 1; i < 5; i++) sum += (at(f_uv + d * offset[i]).rgb + at(f_uv - d * offset[i]).rgb) * weight[i];
  o_color = vec4(sum, 1.0);
}
