#pragma once
#include <math.h>
#include <float.h>
namespace veingine::physics::detail {
// Sufficient (not necessary) strict interior evidence. Source dimensions are
// the actual native inscribed geometry, never its outer bounding box.
// Both points must be known primitive centers; otherwise use narrow phase.
// The guard bounds float-native basis and support rounding conservatively.
inline bool interior_sphere(double x,double y,double z,double radius){
    const double span=fabs(x)+fabs(y)+fabs(z);
    const double inner=radius-32*double(FLT_EPSILON)*(span+radius);
    return inner>0&&x*x+y*y+z*z<inner*inner;
}
inline bool interior_box(double lx,double ly,double lz,double span,double hx,double hy,double hz){
    const double guard=32*double(FLT_EPSILON)*(span+hx+hy+hz);
    return fabs(lx)+guard<hx&&fabs(ly)+guard<hy&&fabs(lz)+guard<hz;
}
inline bool interior_capsule(double lx,double ly,double lz,double span,double radius,double half){
    const double dy=fmax(0.,fabs(ly)-half);
    const double inner=radius-32*double(FLT_EPSILON)*(span+radius+half);
    return inner>0&&lx*lx+dy*dy+lz*lz<inner*inner;
}
}
