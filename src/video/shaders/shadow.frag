#version 450
// SUN shadows: a caster coming in or going out (shadow.vert) casts on that share of the map's
// texels, spread evenly (a 4 x 4 ordered pattern, fixed on the map as its texels are); the
// receivers' soft lookups (poly.frag, 4 x 4 texels) turn that into a lighter shadow
#ifdef SCENE_DRAWN
layout(location = 6) flat in float f_in;           // (scene.vert, its casters' pass)
#else
layout(location = 0) flat in float f_in;
#endif
void main()
{
  if (f_in >= 1.0) return;
  const float order[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
  ivec2 p = ivec2(gl_FragCoord.xy) & 3;
  if ((order[p.y * 4 + p.x] + 0.5) / 16.0 >= f_in) discard;
}
