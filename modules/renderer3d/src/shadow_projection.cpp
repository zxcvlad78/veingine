#include "veingine/renderer3d/shadow.hpp"
#include <float.h>
#include <math.h>

namespace veingine::renderer3d {
namespace {
bool finite(Vec3 p) { return isfinite(p.x) && isfinite(p.y) && isfinite(p.z); }
bool unit(Vec3 p, Vec3 *out) {
    const double n = hypot(hypot(double(p.x), p.y), p.z);
    if (!(n > 0) || !isfinite(n))
        return false;
    *out = {float(p.x / n), float(p.y / n), float(p.z / n)};
    return true;
}
bool positive(float v) { return isfinite(v) && v > 0; }
bool valid_view(const ShadowView &v) {
    return finite(v.center) && positive(v.width) && positive(v.height) && positive(v.depth) &&
           isfinite(v.bias) && v.bias >= 0 && v.bias <= 1;
}
double dot_row(const Matrix4 &m, unsigned row, Vec3 p) {
    return double(m.values[row]) * p.x + double(m.values[4 + row]) * p.y + double(m.values[8 + row]) * p.z;
}
} // namespace
bool shadow_ground_extent(float *out, const View3D &view, float w, float h, float top, float bottom,
                          float ground_y, Vec3 center, float margin, float max_extent) {
    if (!out || !positive(w) || !positive(h) || !isfinite(top) || !isfinite(bottom) || top < 0 ||
        bottom <= top || bottom > h || !isfinite(ground_y) || !finite(center) ||
        !isfinite(margin) || margin < 0 || !positive(max_extent))
        return false;
    const double height = double(ground_y) - view.eye.y;
    if (!isfinite(height) || (!view.orthographic_height && height == 0))
        return false;
    double radius = 0;
    const float rows[]{top, bottom}, columns[]{0.0f, w};
    for (float y : rows) {
        for (float x : columns) {
            Ray3D ray{};
            if (!camera3d_ray(&ray, view, x, y, w, h) || ray.direction.y == 0)
                return false;
            const double t = (double(ground_y) - ray.origin.y) / ray.direction.y;
            if (!(t > 0) || !isfinite(t))
                return false;
            // Relative coordinates in double precision avoid rounding the
            // large world-space intersection back to a float before fitting.
            const double dx = (double(ray.origin.x) - center.x) + t * ray.direction.x;
            const double dz = (double(ray.origin.z) - center.z) + t * ray.direction.z;
            const double dy = double(ground_y) - center.y;
            const double r = hypot(hypot(dx, dz), dy);
            if (!isfinite(r))
                return false;
            if (r > radius)
                radius = r;
        }
    }
    // With forward intersections at all the corners, the whole screen
    // rectangle maps projectively to a convex quadrilateral on the plane.
    // The maximum distance from center is therefore attained at a corner.
    const double required = 2 * (radius + margin);
    if (!(required > 0) || required > max_extent)
        return false;
    float fitted = float(required);
    if (double(fitted) < required)
        fitted = nextafterf(fitted, max_extent);
    if (!positive(fitted) || fitted > max_extent)
        return false;
    *out = fitted;
    return true;
}
bool shadow_view_projection(Matrix4 *out, Vec3 towards, const ShadowView &v, int resolution) {
    if (!out || !valid_view(v) || resolution <= 0 || !finite(towards))
        return false;
    Vec3 direction{};
    if (!unit(towards, &direction))
        return false;
    // Choose the least parallel cardinal up vector to avoid singular bases.
    const float x = fabsf(direction.x), y = fabsf(direction.y), z = fabsf(direction.z);
    const Vec3 up = x <= y && x <= z ? Vec3{1, 0, 0} : y <= z ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
    Matrix4 orientation{}, projection{};
    if (!view_look_at(&orientation, {0, 0, 0}, {-direction.x, -direction.y, -direction.z}, up) ||
        !projection_orthographic(&projection, -v.width * .5f, v.width * .5f, -v.height * .5f, v.height * .5f,
                                 -v.depth * .5f, v.depth * .5f))
        return false;
    // Build orientation around origin, then translate by a double-precision
    // projected center. No center+direction subtraction at large coordinates.
    for (unsigned row = 0; row < 3; ++row) {
        double center = dot_row(orientation, row, v.center);
        if (v.stabilize && row < 2) {
            const double texel = double(row == 0 ? v.width : v.height) / resolution;
            center = round(center / texel) * texel;
        }
        if (!isfinite(center) || fabs(center) > FLT_MAX)
            return false;
        orientation.values[12 + row] = float(-center);
    }
    const auto vp = matrix_multiply(projection, orientation);
    for (float a : vp.values)
        if (!isfinite(a))
            return false;
    *out = vp;
    return true;
}
} // namespace veingine::renderer3d
