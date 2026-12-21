#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
layout(location=0) out vec3 world_normal;
layout(location=1) out vec2 texcoord;
layout(location=2) out vec3 world_position;
layout(push_constant) uniform Transform { mat4 mvp; mat4 model; } transform;
void main() {
    gl_Position=transform.mvp*vec4(position,1.0);
    world_normal=transpose(inverse(mat3(transform.model)))*normal;
    texcoord=uv;
    world_position=(transform.model*vec4(position,1.0)).xyz;
}
