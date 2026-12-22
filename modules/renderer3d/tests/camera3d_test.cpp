#include "veingine/renderer3d/camera.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
using namespace veingine::renderer3d;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                          \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
static bool near(float a, float b) { return fabsf(a - b) < .0001f; }
int main() {
    const View3D camera{{1, 2, 3}, {1, 2, 2}, {0, 1, 0}, 1.57079632679f, 2, 1, 10};
    Matrix4 m{};
    CHECK(camera3d_matrix(&m, camera));
    ScreenPoint3D p{};
    CHECK(project3d(&p, m, {1, 2, 2}, 800, 400));
    CHECK(near(p.x, 400) && near(p.y, 200) && near(p.depth, -1));
    CHECK(project3d(&p, m, {1, 2, -7}, 800, 400) && near(p.depth, 1));
    CHECK(!project3d(&p, m, {1, 2, 4}, 800, 400));
    CHECK(project3d(&p, m, {3, 3, 2}, 800, 400) && near(p.x, 800) && near(p.y, 0));
    Ray3D ray{};
    CHECK(camera3d_ray(&ray, camera, 800, 0, 800, 400));
    CHECK(near(ray.direction.x, 2 / sqrtf(6)) && near(ray.direction.y, 1 / sqrtf(6)) &&
          near(ray.direction.z, -1 / sqrtf(6)));
    CHECK(camera3d_ray(&ray, camera, 400, 200, 800, 400) && near(ray.direction.z, -1));
    CHECK(!view_look_at(&m, {0, 0, 0}, {0, 0, 0}, {0, 1, 0}));
    CHECK(!view_look_at(&m, {0, 0, 0}, {0, 0, 1}, {0, 0, 1}));
    CHECK(!projection_perspective(&m, 1, 0, 1, 2));
    CHECK(projection_orthographic(&m, -2, 2, -1, 1, 1, 3));
    CHECK(project3d(&p, m, {2, 1, -1}, 800, 400) && near(p.x, 800) && near(p.y, 0) && near(p.depth, -1));
    CHECK(projection_orthographic(&m, -FLT_MAX, FLT_MAX, -1, 1, 1, 3));
    CHECK(m.values[0] > 0 && fabs(double(m.values[0]) * FLT_MAX - 1) < .00001);
    CHECK(projection_perspective(&m, 1, 1, 1e20f, 2e20f));
    CHECK(fabs(double(m.values[14]) / -4e20 - 1) < .00001);
    // The FOV/aspect pair has a nonzero mathematical scale, but that scale
    // rounds to zero in float. Reject without overwriting the caller output.
    const float previous = m.values[0];
    CHECK(!projection_perspective(&m, nextafterf(3.14159265358979323846f, 0), FLT_MAX, 1, 2));
    CHECK(m.values[0] == previous);
    puts("Perspective, orthographic, look-at, project and camera ray passed");
}
