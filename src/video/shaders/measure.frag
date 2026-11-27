#version 450
// HDR LIGHTING: the exposure, eased towards what the picture just drawn asks for. The mean
// brightness (of its logarithm) of the 3D picture, the exposure it was drawn with taken out,
// opens or closes the next pictures' exposure gently and within a narrow range: dark places a
// little brighter, bright ones a little darker, never far from the board's own picture
layout(location = 0) in vec2 f_uv;
layout(set = 0, binding = 0) uniform sampler2D u_3d;
layout(set = 0, binding = 1) uniform sampler2D u_exposure0;
layout(set = 0, binding = 2) uniform sampler2D u_exposure1;
// from: the exposure the picture was drawn with (0, 1); rate: how far to go each picture; on: a
// scene to measure (0: back to 1); key: the mean brightness the exposure aims at
layout(push_constant) uniform Push { float from; float rate; float on; float key; float least; float most; } u;
layout(location = 0) out vec4 o_color;

void main()
{
  float was = u.from > 0.5 ? texelFetch(u_exposure1, ivec2(0), 0).r : texelFetch(u_exposure0, ivec2(0), 0).r;
  if (was <= 0.0) was = 1.0;                       // (never measured)
  float want = 1.0;
  if (u.on > 0.0)
  {
    // 48 x 36 points over the picture, those where the 3D drew something
    float sum = 0.0, n = 0.0;
    for (int y = 0; y < 36; y++)
      for (int x = 0; x < 48; x++)
      {
        vec4 c = texture(u_3d, (vec2(x, y) + 0.5) / vec2(48.0, 36.0));
        if (c.a < 0.5) continue;
        sum += log(max(dot(c.rgb / c.a, vec3(0.2126, 0.7152, 0.0722)), 1e-3));
        n += 1.0;
      }
    if (n > 48.0 * 36.0 * 0.05)
    {
      float average = exp(sum / n) / was;
      want = clamp(pow(u.key / max(average, 1e-3), 0.35), u.least, u.most);
    }
  }
  o_color = vec4(mix(was, want, u.rate), 0.0, 0.0, 1.0);
}
