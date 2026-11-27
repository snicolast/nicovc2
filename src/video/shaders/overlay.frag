#version 450
// The menu's picture over the window: premultiplied by its alpha, clear where the game shows
layout(location = 0) in vec2 f_uv;
layout(set = 0, binding = 0) uniform sampler2D u_menu;
layout(location = 0) out vec4 o_color;
void main()
{
  o_color = texture(u_menu, f_uv);
}
