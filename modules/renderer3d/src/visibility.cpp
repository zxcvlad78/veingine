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
// Products of binary32 inputs are exact in binary64. For each interval
// sum, two-sum detects the sign of discarded rounding error; expand only
// when rounded inward. This avoids rejecting ordinary exactly representable boxes.
static double directed_add(double a, double b, bool upper) {
    const double sum = a + b;
    const double rounded_b = sum - a;
    const double error = (a - (sum - rounded_b)) + (b - rounded_b);
    if (upper ? error > 0 : error < 0)
        return nextafter(sum, upper ? INFINITY : -INFINITY);
    return sum;
}
bool bounds_transform(Bounds3D *out, const Bounds3D &bounds, const float m[16]) {
    if (!out || !m || m[3] != 0 || m[7] != 0 || m[11] != 0 || m[15] != 1)
        return false;
    for (unsigned i = 0; i < 16; ++i)
        if (!isfinite(m[i]))
            return false;
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(bounds.min[i]) || !isfinite(bounds.max[i]) || bounds.min[i] > bounds.max[i])
            return false;
    Bounds3D result{};
    for (unsigned row = 0; row < 3; ++row) {
        double lo = m[12 + row], hi = lo;
        for (unsigned axis = 0; axis < 3; ++axis) {
            const double scale = m[axis * 4 + row];
            lo = directed_add(lo, scale * (scale >= 0 ? bounds.min[axis] : bounds.max[axis]), false);
            hi = directed_add(hi, scale * (scale >= 0 ? bounds.max[axis] : bounds.min[axis]), true);
        }
        if (!isfinite(lo) || !isfinite(hi) || lo < -FLT_MAX || hi > FLT_MAX || lo > hi)
            return false;
        result.min[row] = float(lo);
        result.max[row] = float(hi);
        if (result.min[row] > lo)
            result.min[row] = nextafterf(result.min[row], -INFINITY);
        if (result.max[row] < hi)
            result.max[row] = nextafterf(result.max[row], INFINITY);
    }
    *out = result;
    return true;
}
bool ray_bounds_intersect(const Ray3D &ray,const Bounds3D &bounds,double min_t,double max_t,double *distance){
    const float origin[]{ray.origin.x,ray.origin.y,ray.origin.z};
    const float direction[]{ray.direction.x,ray.direction.y,ray.direction.z};
    if(!distance||!isfinite(min_t)||min_t<0||isnan(max_t)||max_t<min_t||
       (!direction[0]&&!direction[1]&&!direction[2]))return false;
    for(unsigned i=0;i<3;++i){
        if(!isfinite(origin[i])||!isfinite(direction[i])||!isfinite(bounds.min[i])||
           !isfinite(bounds.max[i])||bounds.min[i]>bounds.max[i])return false;
        if(direction[i]==0){
            if(origin[i]<bounds.min[i]||origin[i]>bounds.max[i])return false;
            continue;
        }
        // Binary32 input differences and nonzero subnormal direction ratios
        // are representable in binary64, even at opposing float extremes.
        const double a=(double(bounds.min[i])-origin[i])/direction[i];
        const double b=(double(bounds.max[i])-origin[i])/direction[i];
        min_t=fmax(min_t,fmin(a,b));max_t=fmin(max_t,fmax(a,b));
        if(min_t>max_t)return false;
    }
    *distance=min_t;return true;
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
