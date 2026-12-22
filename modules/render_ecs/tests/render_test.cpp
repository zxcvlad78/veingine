#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/render_ecs/render.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>

using namespace veingine::render_ecs;
using namespace veingine::scene;
using namespace veingine::ecs;
using namespace veingine::graphics;
using namespace veingine::platform;
namespace renderer2d = veingine::renderer2d;
namespace renderer3d = veingine::renderer3d;
static RenderError error{};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Render ECS: %s (%s)\n", label, error.message);
        exit(1);
    }
}
static EcsEntity spawn(EcsWorld *w, const RenderComponents &ids, EcsComponent type, const void *data,
                       Vec3 pos) {
    EcsEntity e{};
    check(ecs_spawn(w, {&type, 1}, &e) == ECS_OK && ecs_set(w, e, type, data) == ECS_OK,
          "spawn component with required transform");
    auto *t = static_cast<Transform *>(ecs_get(w, e, ids.scene.local));
    check(t && t->scale.x == 1 && t->rotation.w == 1, "default transform");
    t->translation = pos;
    return e;
}
static void pixel(int x, int y, int red, int green, int blue) {
    unsigned char rgba[4]{};
    check(read_rgba({x, y, 1, 1}, rgba, 4, &error), "read pixel");
    check(abs(int(rgba[0]) - red) <= 1 && abs(int(rgba[1]) - green) <= 1 && abs(int(rgba[2]) - blue) <= 1,
          "pixel color");
}
int main() {
    Window window{};
    WindowError we{};
    check(window_open(&window, {"ECS renderer test", 64, 64, 3, 3, 0, true, false}, &we), we.message);
    RenderTarget target{};
    check(target_create(&target, 64, 64, true, true, TextureFilter::nearest, &error), "target");
    auto *world = ecs_create({32, 32, 32});
    SceneComponents scene{};
    RenderComponents ids{};
    auto *hierarchy = hierarchy_create(32);
    auto *render = render_create({32, 32});
    check(world && hierarchy && render && scene_register(world, &scene) == ECS_OK &&
              render_register(world, scene, &ids) == ECS_OK,
          "register");
    auto bytes = render_stats(render).allocated_bytes;
    Camera3D c3{1.0f, 1, .1f, 50};
    DirectionalLight light{{1, 1, 1}, {0, 0, 0}};
    auto camera3 = spawn(world, ids, ids.camera3d, &c3, {0, 0, 3});
    auto sun = spawn(world, ids, ids.light, &light, {0, 0, 0});
    renderer3d::Mesh3D mesh{};
    renderer3d::LitProgram lit{};
    const renderer3d::Vertex3D verts[]{{{-.3f, -.3f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},
                                       {{.3f, -.3f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},
                                       {{0, .3f, 0}, {.1f, .2f, .9f}, {0, 0, 1}}};
    check(renderer3d::mesh_create(&mesh, &error) &&
              renderer3d::mesh_upload(&mesh, verts, 3, 1, nullptr, 0, BufferUsage::immutable, &error) &&
              renderer3d::lit_program_create(&lit, &error),
          "mesh and shader");
    MeshRenderer m{};
    m.mesh = &mesh;
    m.material = {nullptr, {1, 1, 1, 1}};
    check(renderer3d::bounds_create(&m.bounds, verts, 3), "bounds");
    m.has_bounds = true;
    auto left = spawn(world, ids, ids.mesh, &m, {-.7f, 0, 0});
    auto right = spawn(world, ids, ids.mesh, &m, {.7f, 0, 0});
    spawn(world, ids, ids.mesh, &m, {100, 0, 0});
    check(hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK, "transform scene");
    target_bind(&target);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(render_3d(render, world, ids, camera3, sun, lit, nullptr, &error), "render 3d");
    auto stats = render_stats(render);
    check(stats.submitted == 2 && stats.culled == 1 && stats.draw_calls == 1, "3d culling and instancing");
    pixel(18, 31, 26, 51, 230);
    pixel(46, 31, 26, 51, 230);
    pixel(32, 31, 0, 0, 0);
    check(ecs_remove(world, right, ids.mesh) == ECS_OK && ecs_despawn(world, left) == ECS_OK &&
              hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK,
          "remove entities");
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    check(render_3d(render, world, ids, camera3, sun, lit, nullptr, &error) &&
              render_stats(render).submitted == 0,
          "removed draws disappear");
    pixel(18, 31, 0, 0, 0);
    pixel(46, 31, 0, 0, 0);

    const unsigned char white[]{255, 255, 255, 255};
    Texture tex{};
    renderer2d::SpriteInstanceBatch batch{};
    check(texture_create(&tex, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, white, &error) &&
              renderer2d::sprite_instance_batch_create(&batch, &error),
          "sprite backend");
    Camera2D c2{{0, 0}, 1};
    auto camera2 = spawn(world, ids, ids.camera2d, &c2, {0, 0, 0});
    Sprite2D s{};
    s.texture = tex.id;
    s.size = {16, 16};
    s.tint[1] = s.tint[2] = 0;
    spawn(world, ids, ids.sprite, &s, {8, 8, 0});
    s.tint[0] = 0;
    s.tint[1] = 1;
    s.order = 1;
    auto front = spawn(world, ids, ids.sprite, &s, {12, 12, 0});
    spawn(world, ids, ids.sprite, &s, {100, 100, 0});
    check(hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK, "2d transforms");
    glClear(GL_COLOR_BUFFER_BIT);
    // Previous 3D enabled culling; the 2D system must still draw.
    check(render_2d(render, world, ids, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error), "render 2d");
    stats = render_stats(render);
    check(stats.submitted == 2 && stats.culled == 1 && stats.draw_calls == 1 &&
              stats.allocated_bytes == bytes,
          "2d painter-order batching");
    pixel(9, 54, 255, 0, 0);
    pixel(16, 47, 0, 255, 0);
    Visibility hidden{false};
    check(ecs_add(world, front, ids.visibility, &hidden) == ECS_OK &&
              hierarchy_update(hierarchy, world, scene) == HIERARCHY_OK,
          "hide sprite");
    glClear(GL_COLOR_BUFFER_BIT);
    check(render_2d(render, world, ids, camera2, &batch, 64, 64, {0, 0, 64, 64}, &error),
          "visibility update");
    pixel(16, 47, 255, 0, 0);
    renderer2d::sprite_instance_batch_destroy(&batch);
    texture_destroy(&tex);
    renderer3d::lit_program_destroy(&lit);
    renderer3d::mesh_destroy(&mesh);
    render_destroy(render);
    hierarchy_destroy(hierarchy);
    ecs_destroy(world);
    target_destroy(&target);
    window_close(&window);
    puts("ECS GPU: camera, transform, culling, 2D order and 3D instancing, removal/visibility passed");
}
