#pragma once
#include <stdio.h>
namespace veingine::renderer2d::detail {
// Both paths use the same affine/UV/tint math. The optional integer slot
// is flat per instance, not inferred from UVs or packed into color data.
inline constexpr char sprite_vertex_format[]=R"(#version 330 core
%s
layout(location=0) in vec2 origin;layout(location=1) in vec2 axis_x;
layout(location=2) in vec2 axis_y;layout(location=3) in vec2 uv_min;
layout(location=4) in vec2 uv_max;layout(location=5) in vec4 color;
#ifdef SPRITE_TEXTURE_SLOTS
layout(location=6) in uint texture_slot;
flat out uint slot;
#endif
uniform vec2 viewport;out vec2 uv;out vec4 tint;
const vec2 corners[6]=vec2[](vec2(0,0),vec2(1,0),vec2(1,1),vec2(0,0),vec2(1,1),vec2(0,1));
void main(){vec2 c=corners[gl_VertexID];vec2 p=origin+axis_x*c.x+axis_y*c.y;
gl_Position=vec4(p.x/viewport.x*2-1,1-p.y/viewport.y*2,0,1);uv=mix(uv_min,uv_max,c);tint=color;
#ifdef SPRITE_TEXTURE_SLOTS
slot=texture_slot;
#endif
})";
inline constexpr size_t sprite_vertex_capacity=sizeof(sprite_vertex_format)+64;
inline void sprite_vertex_source(char (&out)[sprite_vertex_capacity],bool slots){
    snprintf(out,sizeof(out),sprite_vertex_format,slots?"#define SPRITE_TEXTURE_SLOTS 1":"");
}
}
