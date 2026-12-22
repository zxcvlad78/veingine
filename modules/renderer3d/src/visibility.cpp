#include "veingine/renderer3d/visibility.hpp"
#include <float.h>
#include <math.h>

namespace veingine::renderer3d {

bool bounds_create(Bounds3D *out, const Vertex3D *v, size_t count) {
    if (!out || !v || !count || count > size_t(PTRDIFF_MAX) / sizeof(Vertex3D))
        return false;
    Bounds3D b{};
    for (unsigned axis = 0; axis < 3; ++axis)
        b.min[axis] = b.max[axis] = v[0].position[axis];
    for (size_t i = 0; i < count; ++i)
        for (unsigned axis = 0; axis < 3; ++axis) {
            const float p = v[i].position[axis];
            if (!isfinite(p))
                return false;
            if (p < b.min[axis])
                b.min[axis] = p;
            if (p > b.max[axis])
                b.max[axis] = p;
        }
    *out = b;
    return true;
}
bool frustum_create(Frustum *out, const float m[16]) {
    if (!out || !m)
        return false;
    Frustum f{};
    for (unsigned axis = 0; axis < 3; ++axis)
        for (unsigned side = 0; side < 2; ++side)
            for (unsigned column = 0; column < 4; ++column) {
                const double p = double(m[column * 4 + 3]) + (side ? -1.0 : 1.0) * m[column * 4 + axis];
                if (!isfinite(p))
                    return false;
                f.planes[axis * 2 + side][column] = p;
            }
    *out = f;
    return true;
}
bool frustum_visible(const Frustum &f, const Bounds3D &b, const float m[16]) {
    for (const auto &p : f.planes) {
        double local[4];
        for (unsigned j = 0; j < 4; ++j)
            local[j] =
                m ? p[0] * m[j * 4] + p[1] * m[j * 4 + 1] + p[2] * m[j * 4 + 2] + p[3] * m[j * 4 + 3] : p[j];
        // Positive supporting vertex gives the maximum signed plane distance.
        double distance = local[3];
        for (unsigned axis = 0; axis < 3; ++axis)
            distance += local[axis] * (local[axis] >= 0 ? b.max[axis] : b.min[axis]);
        if (distance < 0) {
            // Bound cancellation in the local-plane transform as well as the
            // support-point sum. Only possible rejections need this calculation.
            double magnitude = 0;
            for (unsigned j = 0; j < 4; ++j) {
                double terms = fabs(p[j]);
                if (m) {
                    terms = 0;
                    for (unsigned k = 0; k < 4; ++k)
                        terms += fabs(p[k] * m[j * 4 + k]);
                }
                const double extent = j < 3 ? fmax(fabs(b.min[j]), fabs(b.max[j])) : 1;
                magnitude += terms * extent;
            }
            // Each term passes through at most two products and a short sum;
            // 16 epsilons conservatively cover these rounding operations.
            if (distance < -16 * DBL_EPSILON * magnitude)
                return false;
        }
    }
    return true;
}
} // namespace veingine::renderer3d
