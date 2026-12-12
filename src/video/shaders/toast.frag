#version 450
// The achievement notice (ui/toast_motion.h): its picture, premultiplied, faded in; the accent
// bar at the panel's left edge towards white as it lands, and a soft slanted band of light
// sweeping across the panel once
layout(location = 0) in vec2 f_uv;
layout(set = 0, binding = 0) uniform sampler2D u_toast;
layout(push_constant) uniform Push {
  vec4 panel;   // the panel inside the picture, pixels: x0, y0, x1, y1
  vec4 look;    // alpha, flash, shine (0..1, < 0 none), bar width (pixels)
  vec2 size;    // the picture, pixels
} pc;
layout(location = 0) out vec4 o_color;
void main()
{
  vec4 c = texture(u_toast, f_uv);
  vec2 p = f_uv * pc.size;
  bool inside = p.x >= pc.panel.x && p.x < pc.panel.z && p.y >= pc.panel.y && p.y < pc.panel.w;
  if (inside && p.x < pc.panel.x + pc.look.w)          // the bar: towards white
    c.rgb = mix(c.rgb, vec3(c.a), pc.look.y);
  if (inside && pc.look.z >= 0.0)                       // the light
  {
    float h = pc.panel.w - pc.panel.y, band = max(8.0, h * 0.5), slant = h * 0.5;
    float centre = pc.panel.x - band - slant + pc.look.z * (pc.panel.z - pc.panel.x + 2.0 * band + 2.0 * slant);
    centre += (pc.panel.w - p.y) * slant / h;
    float d = 1.0 - abs(p.x - centre) / band;
    if (d > 0.0)
    {
      float a = d * d * 0.28;
      c = vec4(mix(c.rgb, vec3(0.92, 0.95, 1.0) * c.a, a), c.a);
    }
  }
  o_color = c * pc.look.x;
}
