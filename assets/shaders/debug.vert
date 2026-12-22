#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 color;
layout(location=2) in vec3 normal;
layout(location=3) in vec3 next_position;
layout(location=4) in vec3 next_normal;
layout(location=5) in mat4 instance_transform;
uniform int instanced;
uniform mat4 view_projection;
uniform mat4 model;
uniform mat4 light_view_projection;
uniform float frame_mix;
out vec3 tint;
out vec3 surface_normal;
out vec3 world_position;
out vec4 light_position;
void main() {
    mat4 transform=instanced!=0?instance_transform:model;
    vec4 world=transform*vec4(mix(position,next_position,frame_mix),1.0);
    gl_Position=view_projection*world;
    tint=color;
    surface_normal=mat3(transpose(inverse(transform)))*mix(normal,next_normal,frame_mix);
    world_position=world.xyz;
    light_position=light_view_projection*world;
}
