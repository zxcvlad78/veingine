#pragma once
#include "veingine/renderer3d/mesh.hpp"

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
} // namespace veingine::renderer3d
