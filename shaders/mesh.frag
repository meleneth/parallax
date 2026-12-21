#version 450
layout(location=0) in vec3 world_normal;
layout(location=1) in vec2 texcoord;
layout(location=3) in vec4 vertex_tint;
layout(set=0,binding=0) uniform sampler2D albedo;
layout(location=0) out vec4 color;
void main() {
    vec3 n=normalize(world_normal);
    vec3 light=normalize(vec3(-0.5,0.85,0.65));
    vec3 fill=normalize(vec3(0.65,-0.3,-0.7));
    float diffuse=max(dot(n,light),0.0);
    float bounce=max(dot(n,fill),0.0);
    vec3 base=texture(albedo,texcoord).rgb*vertex_tint.rgb;
    // sRGB image reads decode to linear; the sRGB attachment encodes writes.
    vec3 lit=base*(0.18+0.95*diffuse+0.28*bounce);
    color=vec4(lit,1.0);
}
