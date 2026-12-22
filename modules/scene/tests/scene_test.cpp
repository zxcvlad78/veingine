#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/scene/visibility.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

using namespace veingine::ecs;
using namespace veingine::scene;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Scene: %s\n", label);
        exit(1);
    }
}
static EcsEntity spawn(EcsWorld *w, const SceneComponents &ids, Transform t, EcsEntity parent = {}) {
    EcsEntity e{};
    Parent p{parent};
    check(ecs_spawn(w, {&ids.local, 1}, &e) == ECS_OK && ecs_set(w, e, ids.local, &t) == ECS_OK &&
              ecs_set(w, e, ids.parent, &p) == ECS_OK,
          "spawn required transforms");
    return e;
}
static Matrix4 matrix(EcsWorld *w, const SceneComponents &ids, EcsEntity e) {
    auto *g = static_cast<const GlobalTransform *>(ecs_get_const(w, e, ids.global));
    check(g, "global exists");
    return g->matrix;
}
static bool near(float a, float b) { return fabsf(a - b) < .001f; }
int main() {
    auto *w = ecs_create({32, 8, 8});
    SceneComponents ids{};
    check(w && scene_register(w, &ids) == ECS_OK && scene_components_valid(w, ids), "register");
    auto *h = hierarchy_create(32);
    check(h, "create");
    Transform root{};
    root.translation = {5, 0, 0};
    root.rotation = {0, 0, 1, 1};
    root.scale = {2, 2, 2};
    auto p = spawn(w, ids, root);
    Transform local{};
    local.translation = {1, 0, 0};
    auto e = spawn(w, ids, local, p);
    auto child = spawn(w, ids, local, e);
    check(scene_visible(w, p, ids) && scene_visible(w, e, ids), "absent visibility on live entity");
    Visibility hidden{false};
    check(ecs_add(w, e, ids.visibility, &hidden) == ECS_OK && !scene_visible(w, e, ids) &&
              ecs_remove(w, e, ids.visibility) == ECS_OK && scene_visible(w, e, ids),
          "visibility toggles");
    check(hierarchy_update(h, w, ids) == HIERARCHY_OK, "hierarchy update");
    const auto c = matrix(w, ids, child);
    check(near(c.values[12], 5) && near(c.values[13], 4), "rotation/scale inherited");
    EcsComponent oversized{};
    check(ecs_register(w, {sizeof(Transform) + 32, alignof(Transform), ECS_ARCHETYPE}, &oversized) == ECS_OK,
          "register malformed mapping descriptor");
    auto forged = ids;
    forged.local = oversized;
    check(!scene_components_valid(w, forged) && hierarchy_update(h, w, forged) == HIERARCHY_INVALID &&
              near(matrix(w, ids, child).values[13], 4),
          "oversized local descriptor rejected before traversal");
    forged = ids;
    forged.visibility = ids.parent;
    check(!scene_components_valid(w, forged) && !scene_visible(w, p, forged),
          "forged visibility mapping rejected");
    auto bytes = hierarchy_stats(h).allocated_bytes;
    Parent cycle{child};
    check(ecs_set(w, p, ids.parent, &cycle) == ECS_OK && hierarchy_update(h, w, ids) == HIERARCHY_CYCLE &&
              near(matrix(w, ids, child).values[13], 4),
          "cycle does not publish");
    Parent no_parent{};
    check(ecs_set(w, p, ids.parent, &no_parent) == ECS_OK && ecs_despawn(w, p) == ECS_OK &&
              hierarchy_update(h, w, ids) == HIERARCHY_INVALID,
          "stale parent rejected");
    check(!scene_visible(w, p, ids) && !scene_visible(w, {}, ids), "invalid and stale entities invisible");
    auto reused = spawn(w, ids, Transform{});
    check(!scene_visible(w, p, ids) && scene_visible(w, reused, ids) && reused.index == p.index &&
              reused.generation != p.generation && hierarchy_update(h, w, ids) == HIERARCHY_INVALID,
          "generation validated");
    check(ecs_set(w, e, ids.parent, &no_parent) == ECS_OK && hierarchy_update(h, w, ids) == HIERARCHY_OK &&
              near(matrix(w, ids, child).values[12], 2) && hierarchy_stats(h).allocated_bytes == bytes,
          "reparent updates matrix without allocations");
    check(ecs_remove(w, e, ids.global) == ECS_OK && hierarchy_update(h, w, ids) == HIERARCHY_INVALID,
          "missing computed dependency rejected");
    hierarchy_destroy(h);
    ecs_destroy(w);
    puts("Scene transform/hierarchy passed");
}
