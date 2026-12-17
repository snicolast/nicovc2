// The entire Rush front plane is pixel art. Fetch a single texel even
// when the scene uses linear filtering. Bias exact half-way ties slightly
// so interpolated UV rounding never splits a horizontal or vertical line.
vec4 rushHud(vec2 uv)
{
  ivec2 size = textureSize(u_front, 0);
  ivec2 pixel = ivec2(floor(uv * vec2(size) + 0.0002));
  return texelFetch(u_front, clamp(pixel, ivec2(0), size - 1), 0);
}

// Christmas Rush, after the 3D picture and before the HUD and sights.
// Distances are in units of picture height / 384. A pixel-wide transition
// stays smooth at any internal render scale and in a letterboxed window.
vec3 rushPicture(vec3 scene)
{
  vec2 board = vec2(across(f_uv.x) * W, f_uv.y * 384.0);
  vec2 aspect = vec2(1.0/(dFdx(f_uv.x)*u.across*W*u.screen),1.0);
  float pixel = 1.0 / u.screen;
  float angle = u.rushTime * 1.08;
  vec2 axis = vec2(cos(angle), sin(angle));
  for (int i=0; i<5; ++i)
  {
    uvec2 data = u.rings[i];
    if (data.y==0u) continue;
    vec2 pos = vec2(data.x & 65535u, data.x >> 16) / 16.0 - vec2(512.0,0.0);
    float size = float(data.y & 1023u) / 8.0;
    vec2 p = (board-pos)*aspect;
    if (abs(p.x)>size*0.61+5.0) continue;
    float foot = float((data.y>>10)&1023u)*0.5;
    vec2 q = vec2(p.x,board.y-foot)/vec2(size*0.52,max(1.6,size*0.074));
    scene *= 1.0-0.48*(1.0-smoothstep(0.18,1.15,dot(q,q)));
    uint progress=data.y>>20;
    if (progress==0u || abs(p.y)>size*0.61+5.0) continue;

    float t=float(progress-1u)/4094.0;
    float danger=smoothstep(0.78,0.84,t);
    float pulse=danger*(0.5+0.5*cos(u.rushTime*19.0));
    float radius=max(10.0,size*(0.50-0.18*t));
    float r=length(p);
    float edge=abs(r-radius);
    if (edge>6.0) continue;
    vec3 ink=mix(vec3(0.17,1.0,0.51),vec3(1.0,0.84,0.10),smoothstep(0.535,0.565,t));
    ink=mix(ink,vec3(1.0,0.105,0.09),danger);
    // Four rotating arcs with rounded tips, a dark keyline, and a narrow
    // inner highlight. Keep the centre clear even on distant targets.
    vec2 local=abs(vec2(dot(p,axis),dot(p,vec2(-axis.y,axis.x))));
    float gap=0.145*max(local.x,local.y)-min(local.x,local.y);
    float d=length(vec2(edge,max(0.0,gap)));
    float w=clamp(0.032*radius,0.89,1.28)+0.32*pulse;
    float aa=0.58*pixel;
    float stroke=1.0-smoothstep(w-aa,w+aa,d);
    float rim=1.0-smoothstep(w+0.70-aa,w+0.70+aa,d);
    float glow=exp(-0.18*d*d)*(0.28+0.5*pulse);
    scene+=ink*glow;
    scene=mix(scene,vec3(0.025,0.027,0.052),0.83*rim);
    float glint=1.0-smoothstep(0.0,0.74+aa,abs(r-radius+0.38*w));
    scene=mix(scene,mix(ink,vec3(1.0),glint*0.46+0.12*pulse),stroke);
  }

  if (u.rushHit>0.0)
  {
    // One short edge pulse, strongest on the side the shot came from.
    vec2 border=min(f_uv,1.0-f_uv)*vec2(512.0*u.across,384.0);
    float edge=min(border.x,border.y);
    float side=clamp(0.76+(f_uv.x-0.5)*sign(u.shot.x-248.0)*0.52,0.0,1.0);
    float hit=u.rushHit;
    float mask=(0.70*exp(-edge*0.030)+0.26*exp(-edge*0.24))*side;
    scene=mix(scene,vec3(1.0,0.018,0.032),mask*hit);
    vec2 p=abs((board-u.shot)*aspect);
    float burst=smoothstep(0.55,1.0,hit);
    float spark=exp(-0.014*dot(p,p))+exp(-0.10*min(p.x,p.y)*min(p.x,p.y)-0.002*dot(p,p));
    scene+=vec3(1.0,0.65,0.23)*burst*spark;
  }
  return scene;
}
