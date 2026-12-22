#pragma once
#include "veingine/scene/transform.hpp"
#include <math.h>

namespace veingine::editor {
// Euler XYZ fields use Z-Y-X composition, degrees in the inspector only.
constexpr double editor_pi = 3.14159265358979323846;
inline void quaternion_euler(scene::Quaternion q, float out[3]) {
    const double n = sqrt(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w);
    if (!(n > 0) || !isfinite(n)) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    const double x = q.x / n, y = q.y / n, z = q.z / n, w = q.w / n;
    constexpr double rad_to_deg = 180.0 / editor_pi;
    out[0] = float(atan2(2 * (w * x + y * z), 1 - 2 * (x * x + y * y)) * rad_to_deg);
    out[1] = float(asin(fmin(1.0, fmax(-1.0, 2 * (w * y - z * x)))) * rad_to_deg);
    out[2] = float(atan2(2 * (w * z + x * y), 1 - 2 * (y * y + z * z)) * rad_to_deg);
}
inline scene::Quaternion euler_quaternion(const float degrees[3]) {
    const double a = double(degrees[0]) * editor_pi / 360.0, b = double(degrees[1]) * editor_pi / 360.0,
                 c = double(degrees[2]) * editor_pi / 360.0;
    const double sx = sin(a), cx = cos(a), sy = sin(b), cy = cos(b), sz = sin(c), cz = cos(c);
    return {float(sx * cy * cz - cx * sy * sz), float(cx * sy * cz + sx * cy * sz),
            float(cx * cy * sz - sx * sy * cz), float(cx * cy * cz + sx * sy * sz)};
}
} // namespace veingine::editor
