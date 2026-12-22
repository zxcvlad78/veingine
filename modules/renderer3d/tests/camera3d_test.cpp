#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/material.hpp"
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
    // Logical viewport may be large: don't overflow intermediary 2*x or 2*w.
    CHECK(camera3d_ray(&ray, camera, FLT_MAX, FLT_MAX * .5f, FLT_MAX, FLT_MAX));
    CHECK(near(ray.direction.x, 2 / sqrtf(5)) && near(ray.direction.z, -1 / sqrtf(5)));
    const Matrix4 identity{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    CHECK(project3d(&p, identity, {1, -1, 0}, FLT_MAX, FLT_MAX) && p.x == FLT_MAX && p.y == FLT_MAX);
    // Direction can be normalized even if subtracting finite endpoints would overflow float.
    CHECK(view_look_at(&m, {-FLT_MAX, 0, 0}, {FLT_MAX, 0, 0}, {0, 1, 0}));
    CHECK(m.values[2] == -1 && m.values[14] == -FLT_MAX);
    // Two individually overflowing float products cancel exactly. Matrix
    // multiplication must not manufacture NaN when the result is representable.
    Matrix4 a = identity, b = identity;
    a.values[0] = a.values[4] = FLT_MAX;
    b.values[0] = 2;
    b.values[1] = -2;
    const auto product = matrix_multiply(a, b);
    CHECK(product.values[0] == 0 && product.values[1] == -2);
    b.values[1] = 0;
    CHECK(isinf(matrix_multiply(a, b).values[0]));
    veingine::graphics::RenderError error{};
    Mesh3D incomplete{};
    incomplete.vertices = 1;
    CHECK(!mesh_create(&incomplete, &error) && incomplete.vertices == 1);
    Mesh3D mesh{};
    mesh.vao = 1;
    mesh.layout_valid = true;
    Instance3D projective{{1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    CHECK(!mesh_upload_instances(&mesh, &projective, 1, veingine::graphics::BufferUsage::stream, &error));
    LitProgram program{};
    program.id = 1;
    const Material3D material{nullptr, {1, 1, 1, 1}};
    const DirectionalLightParams light{{0, 1, 0}, {1, 1, 1}, {0, 0, 0}};
    Matrix4 singular = identity;
    singular.values[0] = 0;
    CHECK(!lit_draw(program, mesh, material, light, nullptr, identity.values, singular.values, 0, false,
                    &error));
    puts("Perspective, orthographic, look-at, project and camera ray passed");
}
