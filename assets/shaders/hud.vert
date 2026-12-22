#version 330 core
layout(location=0) in vec2 point;
layout(location=1) in vec2 texcoord;
layout(location=2) in vec4 color;
uniform vec2 viewport;
out vec2 uv;
out vec4 tint;
void main(){
    gl_Position=vec4(point.x/viewport.x*2.0-1.0,1.0-point.y/viewport.y*2.0,0.0,1.0);
    uv=texcoord;tint=color;
}
