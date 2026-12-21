#version 450
layout(location=0) in vec3 world_normal;
layout(location=1) in vec2 texcoord;
layout(set=0,binding=0) uniform sampler2D albedo_emission;
layout(location=0) out vec4 color;
void main() {
    vec3 n=normalize(world_normal);
    // Orthographic gameplay camera faces positive Z; mirrored hull poses are valid.
    if(n.z<0.0) n=-n;
    vec3 key=normalize(vec3(-0.48,0.68,0.55));
    vec3 fill=normalize(vec3(0.8,-0.4,0.5));
    vec3 halfdir=normalize(key+vec3(0,0,1));
    vec4 surface=texture(albedo_emission,texcoord);
    float diffuse=max(dot(n,key),0.0);
    float spec=pow(max(dot(n,halfdir),0.0),20.0);
    float rim=pow(1.0-clamp(n.z,0.0,1.0),3.0);
    vec3 lit=surface.rgb*(0.24+1.15*diffuse+0.25*max(dot(n,fill),0.0));
    lit+=vec3(0.85,0.91,1.0)*spec*0.38+surface.rgb*rim*0.22;
    lit+=surface.rgb*surface.a*3.5;
    color=vec4(lit,1.0);
}
