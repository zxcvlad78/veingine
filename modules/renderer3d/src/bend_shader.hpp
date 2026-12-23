#pragma once
#include "veingine/renderer3d/material.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include <math.h>

// One GLSL implementation for both passes. Position and the analytic normal
// shear use the same local displacement; the depth compiler drops normal work.
#define VEIN_BEND_GLSL \
"uniform vec4 bend_params;\n" \
"uniform vec3 bend_wave;\n" \
"vec3 bend_offset(mat4 transform, float y, out vec2 gradient){\n" \
"    gradient=vec2(0);\n" \
"    if(bend_params.x<=0.0) return vec3(0);\n" \
"    vec3 dir=vec3(bend_wave.x,0,bend_wave.y);\n" \
"    vec2 local_dir=vec2(dot(normalize(transform[0].xyz),dir),dot(normalize(transform[2].xyz),dir));\n" \
"    float len=length(local_dir);\n" \
"    if(len<=1e-6) return vec3(0);\n" \
"    local_dir/=len;\n" \
"    float cycle=fract(dot(transform[3].xz,bend_wave.xy)*bend_params.w-bend_wave.z);\n" \
"    float phase=6.28318530718*cycle;\n" \
"    float gust=bend_params.x*(0.72*sin(phase)+0.28*sin(2.0*phase+1.17));\n" \
"    float t=clamp((y-bend_params.y)*bend_params.z,0.0,1.0);\n" \
"    gradient=local_dir*(gust*6.0*t*(1.0-t)*bend_params.z);\n" \
"    vec2 shift=local_dir*(gust*t*t*(3.0-2.0*t));\n" \
"    return vec3(shift.x,0,shift.y);\n" \
"}\n"

namespace veingine::renderer3d::detail {
inline void bend_uniforms(int params,int wave,const PbrBend *bend,double seconds,const PbrWind *wind){
    if(!bend||bend->amplitude==0||(wind&&wind->strength==0)){glUniform4f(params,0,0,0,0);glUniform3f(wave,0,0,0);return;}
    const float *direction=wind&&(wind->direction[0]!=0||wind->direction[1]!=0)?wind->direction:bend->direction;
    const double n=hypot(double(direction[0]),double(direction[1]));
    const float phase=bend->rate!=0?float(fmod(seconds,1./fabs(double(bend->rate)))*bend->rate):0;
    glUniform4f(params,bend->amplitude*(wind?wind->strength:1.f),bend->base_height,1.f/bend->height,bend->frequency);
    glUniform3f(wave,float(direction[0]/n),float(direction[1]/n),phase);
}
}
