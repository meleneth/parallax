#version 450
layout(location=0) in vec3 world_normal;
layout(location=1) in vec2 texcoord;
layout(location=2) in vec3 world_position;
layout(location=3) in vec4 vertex_tint;
layout(set=0,binding=0) uniform sampler2D albedo_emission;
layout(set=0,binding=1) uniform sampler2D surface_map;
layout(set=0,binding=2) uniform sampler2D normal_map;
layout(set=1,binding=0,std140) uniform Scene {
    vec4 key_direction,key_color,ambient,eye,view_direction;
    vec4 positions[16],colors[16];
} scene;
layout(location=0) out vec4 color;
const float PI=3.14159265359;
vec3 unit(vec3 v) {return v*inversesqrt(max(dot(v,v),1e-10));}
vec3 fresnel(float cosine,vec3 f0) {
    return f0+(1.0-f0)*pow(1.0-clamp(cosine,0.0,1.0),5.0);
}
vec3 brdf(vec3 n,vec3 v,vec3 l,vec3 base,float roughness,float metal,vec3 f0) {
    vec3 h=unit(v+l);
    float nv=max(dot(n,v),0.001),nl=max(dot(n,l),0.0);
    float nh=max(dot(n,h),0.0),vh=max(dot(v,h),0.0);
    float a=roughness*roughness,a2=a*a;
    float d=nh*nh*(a2-1.0)+1.0;
    float distribution=a2/max(PI*d*d,1e-6);
    float k=(roughness+1.0)*(roughness+1.0)/8.0;
    float visibility=(nv/(nv*(1.0-k)+k))*(nl/(nl*(1.0-k)+k));
    vec3 f=fresnel(vh,f0);
    vec3 specular=distribution*visibility*f/max(4.0*nv*nl,0.001);
    vec3 diffuse=(1.0-f)*(1.0-metal)*base/PI;
    return (diffuse+specular)*nl;
}
// Analytic studio environment: broad key, strip highlights and cool floor.
// This is an inexpensive reflection approximation, not a measured HDRI.
vec3 environment(vec3 r,float roughness) {
    float sharp=mix(80.0,3.0,roughness);
    vec3 key=unit(vec3(-.65,.65,.55)),fill=unit(vec3(.75,.18,.55));
    float panel=pow(max(dot(r,key),0.0),sharp);
    float strip=pow(max(dot(r,fill),0.0),sharp*.5);
    float floor_light=smoothstep(.1,.9,-r.y);
    return vec3(.10,.16,.24)+vec3(2.8,2.2,1.7)*panel+
           vec3(.45,1.25,2.4)*strip+vec3(.22,.12,.06)*floor_light;
}
void main() {
    vec4 base_sample=texture(albedo_emission,texcoord)*vertex_tint;
    vec3 surface=texture(surface_map,texcoord).rgb;
    vec3 tangent_normal=texture(normal_map,texcoord).xyz*2.0-1.0;
    vec3 v=unit(scene.eye.w>0.5?scene.view_direction.xyz:scene.eye.xyz-world_position);
    vec3 n=unit(world_normal);
    if(dot(n,v)<0.0) n=-n;
    // Derivative tangent frame supports existing indexed meshes without changing
    // vertex format, including mirrored UV islands and nonuniform model scales.
    vec3 dpdx=dFdx(world_position),dpdy=dFdy(world_position);
    vec2 duvdx=dFdx(texcoord),duvdy=dFdy(texcoord);
    float det=duvdx.x*duvdy.y-duvdx.y*duvdy.x;
    if(abs(det)>1e-12) {
        vec3 t=(dpdx*duvdy.y-dpdy*duvdx.y)/det;
        vec3 b=(dpdy*duvdx.x-dpdx*duvdy.x)/det;
        t-=n*dot(t,n);b-=n*dot(b,n);
        if(dot(t,t)>1e-10 && dot(b,b)>1e-10) {
            t=unit(t);
            b=unit(cross(n,t))*sign(dot(cross(n,t),b));
            n=unit(mat3(t,b,n)*tangent_normal);
        }
    }
    float roughness=clamp(surface.r,.12,1.0),metal=clamp(surface.g,0.0,1.0),ao=surface.b;
    vec3 base=base_sample.rgb,f0=mix(vec3(.04),base,metal);
    vec3 lighting=brdf(n,v,unit(scene.key_direction.xyz),base,roughness,metal,f0)*scene.key_color.rgb*scene.key_color.w;
    for(int i=0;i<int(scene.view_direction.w);++i) {
        vec3 delta=scene.positions[i].xyz-world_position;
        float distance_to_light=length(delta),radius=scene.positions[i].w;
        float edge=max(1.0-pow(distance_to_light/radius,2.0),0.0);
        float attenuation=edge*edge/(1.0+distance_to_light*distance_to_light);
        lighting+=brdf(n,v,unit(delta),base,roughness,metal,f0)*scene.colors[i].rgb*scene.colors[i].w*attenuation;
    }
    vec3 r=reflect(-v,n);
    float nv=max(dot(n,v),0.0);
    vec3 reflected=environment(r,roughness)*fresnel(nv,f0);
    vec3 diffuse_ambient=base*(1.0-metal)*scene.ambient.rgb*scene.ambient.w;
    lighting+=(diffuse_ambient+reflected)*ao;
    lighting+=base*base_sample.a*3.5;
    color=vec4(max(lighting,vec3(0)),1.0);
}
