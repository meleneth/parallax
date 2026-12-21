#version 450
layout(set=0,binding=0) uniform sampler2D source_image;
layout(push_constant) uniform BloomPass { int mode; } pass;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 out_color;
vec3 bright(vec2 p) {
  vec3 c=max(texture(source_image,p).rgb,vec3(0));
  float peak=max(c.r,max(c.g,c.b));
  // Continuous soft knee avoids flickering as pixels cross the threshold.
  float knee=clamp(peak-0.65,0.0,0.5);
  float contribution=max(peak-0.9,knee*knee);
  return c*contribution/max(peak,0.001);
}
void main() {
  vec2 pixel=1.0/vec2(textureSize(source_image,0));
  vec3 color=vec3(0);
  if(pass.mode==0) {
    // Cover the entire 4x4 source footprint before filtering, not sparse rings.
    for(int y=-2;y<2;++y) for(int x=-2;x<2;++x)
      color+=bright(uv+(vec2(x,y)+0.5)*pixel)/16.0;
  } else {
    vec2 axis=pass.mode==1?vec2(pixel.x,0):vec2(0,pixel.y);
    // Contiguous normalized Gaussian kernel, sigma 2.6 quarter-res texels.
    float sum=0.0;
    for(int i=-8;i<=8;++i) {
      float w=exp(-0.5*float(i*i)/(2.6*2.6));
      color+=texture(source_image,uv+axis*float(i)).rgb*w;
      sum+=w;
    }
    color/=sum;
  }
  out_color=vec4(color,1);
}
