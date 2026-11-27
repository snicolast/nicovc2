#version 450
// SUN shadows: the polygons that cast a shadow, seen from the sun (vk_renderer.cpp, record_3d);
// the others out of the picture. How much it casts (0 to 1, coming in or going out) in bits 12-19
layout(location = 6) in vec3 a_view; layout(location = 7) in int a_sun;
layout(push_constant) uniform Push { vec4 a, b; vec4 m0, m1, m2; } u;
layout(location = 0) flat out float f_in;
void main()
{
  vec4 p = vec4(a_view, 1.0);
  f_in = float((a_sun >> 12) & 0xff) / 255.0;
  if ((a_sun & 0x200) == 0) gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
  else gl_Position = vec4(dot(u.m0, p), dot(u.m1, p), dot(u.m2, p), 1.0);
}
