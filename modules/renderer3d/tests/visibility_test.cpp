#include "veingine/renderer3d/visibility.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::renderer3d;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                          \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main() {
    const Vertex3D vertices[] = {{{-1, -2, -3}, {}, {}}, {{4, 5, 6}, {}, {}}};
    Bounds3D bounds{};
    CHECK(bounds_create(&bounds, vertices, 2));
    CHECK(bounds.min[0] == -1 && bounds.min[1] == -2 && bounds.min[2] == -3);
    CHECK(bounds.max[0] == 4 && bounds.max[1] == 5 && bounds.max[2] == 6);
    CHECK(!bounds_create(&bounds, nullptr, 0));
    const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Frustum f{};
    CHECK(frustum_create(&f, identity));
    const Bounds3D unit{{-.1f, -.2f, -.3f}, {.1f, .2f, .3f}};
    CHECK(frustum_visible(f, unit, nullptr));
    float transform[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 2, 0, 0, 1};
    CHECK(!frustum_visible(f, unit, transform));
    transform[12] = 1.05f;
    CHECK(frustum_visible(f, unit, transform));
    transform[0] = 0;
    transform[1] = 1;
    transform[4] = -1;
    transform[5] = 0;
    transform[12] = 1.19f;
    CHECK(frustum_visible(f, unit, transform));
    transform[12] = 1.21f;
    CHECK(!frustum_visible(f, unit, transform));
    // Perspective matrix with near=1, far=10, aspect=1, 90-degree vertical FOV.
    const float perspective[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -11.f / 9, -1, 0, 0, -20.f / 9, 0};
    CHECK(frustum_create(&f, perspective));
    transform[12] = 0;
    transform[14] = -3;
    CHECK(frustum_visible(f, unit, transform));
    transform[14] = 3;
    CHECK(!frustum_visible(f, unit, transform));
    transform[14] = -11;
    CHECK(!frustum_visible(f, unit, transform));
    transform[14] = -.9f;
    CHECK(frustum_visible(f, unit, transform));
    puts("AABB bounds and affine frustum visibility passed");
}
