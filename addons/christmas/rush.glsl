// The entire Rush front plane is pixel art. Fetch a single texel even
// when the scene uses linear filtering. Bias exact half-way ties slightly
// so interpolated UV rounding never splits a horizontal or vertical line.
vec4 rushHud(vec2 uv)
{
  ivec2 size = textureSize(u_front, 0);
  ivec2 pixel = ivec2(floor(uv * vec2(size) + 0.0002));
  return texelFetch(u_front, clamp(pixel, ivec2(0), size - 1), 0);
}

// Three spans between the corners of the buildings, with a shorter
// string further down the street. Evaluate just the nearest bulb.
vec3 garland(vec3 c, vec2 p, vec2 ends, vec2 heights, float sag,
             float count, float scale, float beat, bool party, float aa)
{
  float t=(p.x-ends.x)/(ends.y-ends.x);
  if(t<0.0 || t>1.0) return c;
  float y=mix(heights.x,heights.y,t)+4.0*sag*t*(1.0-t);
  if(abs(p.y-y)>16.0*scale) return c;
  float k=floor(t*count), at=(k+0.5)/count;
  float base=mix(heights.x,heights.y,at)+4.0*sag*at*(1.0-at);
  vec2 q=(p-vec2(mix(ends.x,ends.y,at),base))/scale;
  float cable=abs(p.y-y)-0.69*scale;
  float clip=max(abs(q.x)-1.0,abs(q.y-1.35)-1.55)*scale;
  c=mix(c,vec3(0.036,0.105,0.096),1.0-smoothstep(-aa,aa,min(cable,clip)));
  const vec3 bulbs[5]=vec3[5](vec3(1,.10,.14),vec3(1,.76,.08),
      vec3(.04,1,.55),vec3(.23,.62,1),vec3(1,.42,.14));
  vec3 tint=bulbs[int(mod(k+floor(ends.x),5.0))];
  float pulse=0.5+0.5*cos(6.2831853*(beat-0.20*k));
  float power=party ? 0.85+0.55*pulse : 0.46+0.54*pulse;
  q.y-=4.6;
  float r=length(q*vec2(1.0,0.78));
  float edge=(r-2.14)*scale;
  c+=tint*power*exp(-0.048*r*r)*0.6;
  c=mix(c,tint*power+vec3(0.26*power),1.0-smoothstep(-aa,aa,edge));
  return c+vec3(0.76*power*exp(-1.3*dot(q+vec2(0.6,0.72),q+vec2(0.6,0.72))));
}

// Christmas Rush, after the 3D picture and before the HUD and sights.
// Distances are in units of picture height / 384. A pixel-wide transition
// stays smooth at any internal render scale and in a letterboxed window.
vec3 rushPicture(vec3 scene)
{
  vec2 board = vec2(across(f_uv.x) * W, f_uv.y * 384.0);
  vec2 aspect = vec2(1.0/(dFdx(f_uv.x)*u.across*W*u.screen),1.0);
  float pixel = 1.0 / u.screen;
  bool party=u.rushHit<=-1.0;
  float beat=party ? -1.0-u.rushHit : u.rushTime*2.0;
  float aa=0.62*pixel;
  if(u.rushHit==-0.75)
  {
    // Intersect the viewing ray with the street spans in the final
    // camera's coordinates. No screen-space slide as the player turns.
    vec4 a=uintBitsToFloat(uvec4(u.rings[0],u.rings[1]));
    vec4 b=uintBitsToFloat(uvec4(u.rings[2],u.rings[3]));
    vec4 d=vec4(uintBitsToFloat(u.rings[4]),u.shot);
    vec2 lens=(board-vec2(248,192))*vec2(1,-1)/811.38;
    vec3 ray=a.xyz*lens.x+vec3(a.w,b.xy)*lens.y+vec3(b.zw,d.x);
    vec3 eye=d.yzw;
    const float reach=28.0;
    vec2 dist=(reach-sign(ray.xz)*eye.xz)/max(abs(ray.xz),vec2(0.00001));
    float t=min(dist.x,dist.y);
    vec3 hit=(eye+ray*t)*(811.38/reach);
    aa*=t/reach;
    if(dist.x<dist.y || ray.z<0.0)
    {
      // The other end of the street and the side facing the patrol car.
      bool side=dist.x<dist.y;
      vec2 p=vec2(248.0+(side ? -hit.z : -hit.x),192.0-hit.y);
      // Adjacent spans meet at the same height on each corner.
      const float width=2.0*811.38/6.0;
      float span=clamp(floor((p.x-248.0+811.38)/width),0.0,5.0);
      float left=248.0-811.38+width*span;
      vec2 heights=side ? mix(vec2(26),vec2(-45),smoothstep(1.0,6.0,span+vec2(0,1))) : vec2(-45);
      return garland(scene,p,vec2(left,left+width),heights,32,17,.93,beat,false,aa);
    }
    board=vec2(248,192)+hit.xy*vec2(1,-1);
    if(board.x>708.0)
      return garland(scene,board,vec2(708,248.0+811.38),vec2(26),44,19,1.12,beat,false,aa);
  }
  if(board.y<136.0)
  {
    float phase=party ? beat*1.5 : beat;
    scene=garland(scene,board,vec2(-223,76),vec2(24,42),38,17,1.0,phase,party,aa);
    scene=garland(scene,board,vec2(76,353),vec2(42,28),31,18,.95,phase,party,aa);
    scene=garland(scene,board,vec2(353,708),vec2(28,26),52,19,1.12,phase,party,aa);
    scene=garland(scene,board,vec2(76,257),vec2(88,82),21,16,.64,phase,party,aa);
  }
  if(u.rushHit<0.0) return scene;
  float angle = u.rushTime * 1.0799225;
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
    float ringAA=0.58*pixel;
    float stroke=1.0-smoothstep(w-ringAA,w+ringAA,d);
    float rim=1.0-smoothstep(w+0.70-ringAA,w+0.70+ringAA,d);
    float glow=exp(-0.18*d*d)*(0.28+0.5*pulse);
    scene+=ink*glow;
    scene=mix(scene,vec3(0.025,0.027,0.052),0.83*rim);
    float glint=1.0-smoothstep(0.0,0.74+ringAA,abs(r-radius+0.38*w));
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
