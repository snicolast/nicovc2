#version 450
// The 3D layer: one vertex of the list Model2Video exports (vk_renderer.h)
layout(location = 0) in vec2 a_pos; layout(location = 1) in vec3 a_par; layout(location = 2) in float a_order;
layout(location = 3) in ivec4 a_hdr; layout(location = 4) in ivec4 a_vp; layout(location = 5) in int a_hud;
layout(location = 6) in vec3 a_view; layout(location = 7) in int a_sun;
layout(push_constant) uniform Push { float scale; float hud_k; float hud_w; float smooth_checker;
                                     float shadow; float shadow_k; float texel; float pad; vec4 m0, m1, m2; vec4 fx; vec4 rd; } u;
layout(location = 0) flat out ivec4 f_hdr; layout(location = 1) flat out ivec4 f_vp; layout(location = 2) noperspective out vec3 f_par;
layout(location = 3) flat out int f_hud;
layout(location = 4) noperspective out vec3 f_view; layout(location = 5) flat out int f_sun;   // SUN shadows: the corner / its z
const float REAL_SCALE = 1.0 / 1048576.0;   // (poly.frag's too)
void main()
{
  f_hdr = a_hdr; f_vp = a_vp; f_par = a_par; f_hud = a_hud;
  f_view = a_view * a_par.x; f_sun = a_sun;
  // the draw order is the depth: the first polygon drawn on a pixel keeps it. REAL DEPTH's
  // nearest (rd.x 2): 1/z instead, linear across the screen as the depth is, scaled down to fit
  // (a float keeps its precision however small), the greater the nearer
  float depth = u.rd.x > 1.5 ? min(a_par.x * REAL_SCALE, 1.0) : a_order;
  gl_Position = vec4(a_pos.x / 496.0 * 2.0 - 1.0, a_pos.y / 384.0 * 2.0 - 1.0, depth, 1.0);
}
