#pragma once
#include "veingine/physics/components.hpp"
#include <math.h>
#include <float.h>

namespace veingine::physics::detail {
// Shared authored and decoded triangle validation. A real face must have
// the configured minimum altitude AND a representable native float normal.
inline bool triangle_geometry_valid(scene::Vec3 a,scene::Vec3 b,scene::Vec3 c,double min_extent,double vertex_error=0){
    const double ax=double(b.x)-a.x,ay=double(b.y)-a.y,az=double(b.z)-a.z;
    const double bx=double(c.x)-a.x,by=double(c.y)-a.y,bz=double(c.z)-a.z;
    const double cx=ay*bz-az*by,cy=az*bx-ax*bz,cz=ax*by-ay*bx;
    const double dx=bx-ax,dy=by-ay,dz=bz-az,min_squared=min_extent*min_extent;
    const double area=cx*cx+cy*cy+cz*cz;
    const double longest=fmax(ax*ax+ay*ay+az*az,fmax(bx*bx+by*by+bz*bz,dx*dx+dy*dy+dz*dz));
    if(!isfinite(area)||longest<min_squared||area<longest*min_squared||area<double(FLT_EPSILON)*FLT_EPSILON||area>FLT_MAX)return false;
    // A vertex displacement bounded by e changes either edge by <=2e.
    // |delta cross| <=4e*longest_edge +4e^2. A smaller perturbation
    // than the source normal cannot reverse or collapse its winding.
    if(vertex_error>0){
        const double normal_error=4*vertex_error*(sqrt(longest)+vertex_error);
        if(area<=normal_error*normal_error)return false;
    }
    const scene::Vec3 ab{b.x-a.x,b.y-a.y,b.z-a.z},ac{c.x-a.x,c.y-a.y,c.z-a.z};
    const scene::Vec3 normal{ab.y*ac.z-ab.z*ac.y,ab.z*ac.x-ab.x*ac.z,ab.x*ac.y-ab.y*ac.x};
    const float squared=normal.x*normal.x+normal.y*normal.y+normal.z*normal.z;
    return isfinite(squared)&&squared>=FLT_EPSILON*FLT_EPSILON;
}
}
