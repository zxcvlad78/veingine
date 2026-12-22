#version 330 core
in vec2 uv;
in vec4 tint;
uniform sampler2D atlas;
out vec4 fragment;
void main(){fragment=vec4(tint.rgb,tint.a*texture(atlas,uv).r);}
