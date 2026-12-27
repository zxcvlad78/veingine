#pragma once
#include "veingine/renderer3d/particle.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include <float.h>
#include <math.h>

namespace veingine::renderer3d::detail {
// Lateral clip planes always apply, including when the caller uses depth
// clamp or a different clip-depth convention. Never CPU-reject a Z plane.
struct ParticleVisibility {
    Frustum frustum{};
    double extent[4]{};
    double matrix_norm{};
    double axis_norm{};
};
inline bool particle_visibility_create(ParticleVisibility *out,const Matrix4 &vp,const Matrix4 &orientation){
    ParticleVisibility result{};
    if(!frustum_create(&result.frustum,vp.values))return false;
    for(unsigned row=0;row<4;++row){
        double norm=0;
        for(unsigned j=0;j<4;++j)norm+=fabs(double(vp.values[j*4+row]));
        if(norm>result.matrix_norm)result.matrix_norm=norm;
    }
    for(unsigned i=0;i<3;++i){
        const double norm=fabs(double(orientation.values[i*4]))+fabs(double(orientation.values[i*4+1]));
        if(norm>result.axis_norm)result.axis_norm=norm;
    }
    for(unsigned i=0;i<4;++i){
        const auto &p=result.frustum.planes[i];
        double right=0,up=0;
        for(unsigned j=0;j<3;++j){
            right+=p[j]*orientation.values[j*4];
            up+=p[j]*orientation.values[j*4+1];
        }
        result.extent[i]=fabs(right)+fabs(up);
    }
    *out=result;return true;
}
inline bool particle_visible(const ParticleVisibility &v,const ParticleSprite &s){
    // Vertex shader rotates half-extents then maps through camera right/up.
    // Use twice the mathematical maximum rotated-axis extent, independent of
    // angle and trig implementation. With finite inputs this contains every
    // generated vertex; a larger bound is conservative, not exact culling.
    const double span=double(s.width)+s.height;
    const double x=s.center.x,y=s.center.y,z=s.center.z;
    double largest=fabs(x);
    if(fabs(y)>largest)largest=fabs(y);
    if(fabs(z)>largest)largest=fabs(z);
    const double world=largest+span*v.axis_norm;
    const double clip=v.matrix_norm*(world+1);
    // Retain uncertain or extreme inputs rather than assuming that native
    // float shader expressions cannot overflow. The margin covers GPU
    // binary32 multiply/add cancellation, including row extraction, and
    // possible subnormal flushing (absolute minimum terms).
    if(span>FLT_MAX/4.0||world>FLT_MAX/4.0||clip>FLT_MAX/4.0)return true;
    const double margin=32.0*FLT_EPSILON*clip+32.0*FLT_MIN*(v.matrix_norm+world+1);
    for(unsigned i=0;i<4;++i){
        const auto &p=v.frustum.planes[i];
        const double support=p[0]*x+p[1]*y+p[2]*z+p[3]+span*v.extent[i];
        if(support < -margin)return false;
    }
    return true;
}
} // namespace veingine::renderer3d::detail
