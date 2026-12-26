#pragma once
#include "veingine/physics/backend2d.hpp"
namespace veingine::physics::detail {
// Same numeric transformation for authored preflight and native creation.
// Does not repair or reorder input. Output zeroes inactive vertices.
bool polygon_local2(const Polygon2D &source,const Pose2D &local,Polygon2D *out);
bool polygon_bounds2(const Polygon2D &polygon,float min_extent,float max_extent,double *radius);
bool polygon_same2(const Polygon2D &,const Polygon2D &);
} // namespace veingine::physics::detail
