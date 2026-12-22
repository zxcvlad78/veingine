#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 color;
uniform mat4 view_projection;
out vec3 tint;
void main() { gl_Position=view_projection*vec4(position,1.0); tint=color; }
