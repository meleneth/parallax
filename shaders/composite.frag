#version 450
layout(set=0,binding=0) uniform sampler2D scene;
layout(set=0,binding=1) uniform sampler2D bloom;
layout(constant_id=0) const uint encode_srgb=0u;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 out_color;
void main() {
  vec3 c=max(texture(scene,uv).rgb,vec3(0));
  c+=max(texture(bloom,uv).rgb,vec3(0))*0.55;
  float peak=max(c.r,max(c.g,c.b));
  float mapped=peak<=0.65?peak:0.65+0.35*(1.0-exp(-(peak-0.65)/0.35));
  c*=mapped/max(peak,0.00001);
  if(encode_srgb!=0u) c=mix(c*12.92,1.055*pow(c,vec3(1.0/2.4))-0.055,greaterThan(c,vec3(0.0031308)));
  out_color=vec4(c,1);
}
