#include "veingine/renderer2d/instances.hpp"
#include "veingine/renderer2d/components.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/renderer2d/sprite.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
using namespace veingine::renderer2d;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                          \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
static bool near(float a, float b) { return fabsf(a - b) < .0001f; }
int main() {
    namespace ecs=veingine::ecs;namespace scene=veingine::scene;
    auto *small=ecs::ecs_create({2,5,4});scene::SceneComponents scene_ids{};
    CHECK(small&&scene::scene_register(small,&scene_ids)==ecs::ECS_OK);
    const auto before=ecs::ecs_stats(small);RenderComponents unchanged{};unchanged.sprite=77;
    CHECK(render_register(small,scene_ids,&unchanged)==ecs::ECS_LIMIT&&unchanged.sprite==77&&
          ecs::ecs_stats(small).components==before.components&&ecs::ecs_stats(small).allocated_bytes==before.allocated_bytes);
    ecs::ecs_destroy(small);
    veingine::graphics::RenderError error{};
    Batch2D incomplete_batch{};
    incomplete_batch.vbo = 1;
    CHECK(!batch2d_create(&incomplete_batch, 1, &error) && incomplete_batch.vbo == 1);
    SpriteInstanceBatch incomplete_instances{};
    incomplete_instances.vbo = 1;
    CHECK(!sprite_instance_batch_create(&incomplete_instances, &error) && incomplete_instances.vbo == 1);
    Vertex2D buffer[6]{};
    SpriteBuffer batch{buffer, 0, 6};
    Sprite s{{10, 20}, {3, 5}, {0, 0}, 0, {.2f, .3f}, {.4f, .7f}, {.2f, .4f, .6f, 1}};
    CHECK(sprite_push(&batch, s, nullptr) && batch.count == 6);
    CHECK(!sprite_push(&batch, s, nullptr) && batch.count == 6);
    CHECK(near(buffer[0].position[0], 10) && near(buffer[2].position[1], 25) && near(buffer[2].uv[1], .7f) &&
          near(buffer[2].color[2], .6f));
    sprite_reset(&batch);
    s.pivot = {.5f, .5f};
    s.rotation = 3.14159265358979323846f / 2;
    CHECK(sprite_push(&batch, s, nullptr));
    CHECK(near(buffer[0].position[0], 14) && near(buffer[0].position[1], 21));
    View2D camera{{1, 2}, {640, 360}, 2, .3f};
    const auto projected = camera2d_project(camera, {10, 9});
    const auto unprojected = camera2d_unproject(camera, projected);
    CHECK(near(unprojected.x, 10) && near(unprojected.y, 9));
    Vertex2D expanded[6]{};
    SpriteInstance instance{};
    CHECK(sprite_emit(s, &camera, expanded));
    CHECK(sprite_instance_emit(s, &camera, &instance));
    CHECK(near(instance.origin.x, expanded[0].position[0]) &&
          near(instance.origin.y, expanded[0].position[1]));
    CHECK(near(instance.origin.x + instance.axis_x.x + instance.axis_y.x, expanded[2].position[0]));
    CHECK(near(instance.origin.y + instance.axis_x.y + instance.axis_y.y, expanded[2].position[1]));
    CHECK(near(instance.uv_min.x, s.uv_min.x) && near(instance.uv_max.y, s.uv_max.y));
    sprite_reset(&batch);
    s.rotation = NAN;
    CHECK(!sprite_push(&batch, s, &camera) && batch.count == 0);
    CHECK(!sprite_instance_emit(s, &camera, &instance));
    s.rotation = 0;
    // One corner may overflow even though origin, both axes and opposite corner are finite.
    const Sprite huge{{3e38f, 0}, {1.5e38f, 1.5e38f}, {0, 0}, 3.92699081699f, {0, 0}, {1, 1}, {1, 1, 1, 1}};
    CHECK(!sprite_emit(huge, nullptr, expanded) && !sprite_instance_emit(huge, nullptr, &instance));
    SpriteBuffer impossible{buffer, size_t(PTRDIFF_MAX) / sizeof(Vertex2D), SIZE_MAX};
    CHECK(!sprite_push(&impossible, s, nullptr));
    constexpr size_t sprites = 10000;
    auto *storage = static_cast<Vertex2D *>(malloc(sprites * 6 * sizeof(Vertex2D)));
    CHECK(storage);
    SpriteBuffer large{storage, 0, sprites * 6};
    timespec a{}, b{};
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int frame = 0; frame < 100; ++frame) {
        sprite_reset(&large);
        for (size_t i = 0; i < sprites; ++i) {
            s.origin = {static_cast<float>(i % 100), static_cast<float>(i / 100)};
            CHECK(sprite_push(&large, s, &camera));
        }
        CHECK(large.count == sprites * 6);
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    double ms = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
    printf("2D: transforms, UV, bounds, 100 x %zu sprites in %.3f ms (%.3f ms/batch)\n", sprites, ms,
           ms / 100);
    free(storage);
}
