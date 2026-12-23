#pragma once
#include "veingine/renderer3d/mesh.hpp"
#include "veingine/renderer3d/camera.hpp"

namespace veingine::renderer3d {
struct Frustum {
    double planes[6][4]; // Avoid rounding extracted clip planes back to float.
};
// OpenGL clip coordinates: -w <= x,y,z <= w, column-major matrices.
bool frustum_create(Frustum *, const float view_projection[16]);
// Conservative visibility of local bounds transformed by an affine matrix.
// A null transform means identity. No allocations and no plane normalization.
bool frustum_visible(const Frustum &, const Bounds3D &, const float transform[16]);
bool bounds_create(Bounds3D *, const Vertex3D *, size_t count);
// Conservative world AABB for a finite column-major affine transform.
// Null, non-affine, malformed bounds or unrepresentable result are rejected;
// on failure output is unchanged.
bool bounds_transform(Bounds3D *, const Bounds3D &, const float transform[16]);
// Ray parameter interval is inclusive. Nonzero direction need not be unit;
// distance is its parameter (metres for normalized directions). Finite origin,
// direction, ordered finite bounds, 0<=min_t<=max_t; max_t may be +infinity.
// A ray starting inside returns min_t if the clipped interval still intersects.
// Invalid input or a miss leaves distance unchanged.
bool ray_bounds_intersect(const Ray3D &,const Bounds3D &,double min_t,double max_t,double *distance);
} // namespace veingine::renderer3d
