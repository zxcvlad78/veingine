#include "world.hpp"
#include "content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::examples::veinbash {
bool world_create(World *out, const Content *content, ecs::EcsConfig config) {
    if (!out || out->ecs || !content || !content->buildings || !content->building_count ||
        !isfinite(content->map_width) || !isfinite(content->map_depth) ||
        content->map_width <= 0 || content->map_depth <= 0)
        return false;
    World next{};
    next.content = content;
    next.ecs = ecs::ecs_create(config);
    if (!next.ecs) return false;
    if (scene::scene_register(next.ecs, &next.scene) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(Player), alignof(Player), ecs::ECS_ARCHETYPE},
                          &next.player) != ecs::ECS_OK ||
        ecs::ecs_register(next.ecs, {sizeof(Building), alignof(Building), ecs::ECS_ARCHETYPE},
                          &next.building) != ecs::ECS_OK ||
        ecs::ecs_require(next.ecs, next.building, next.scene.local) != ecs::ECS_OK) {
        ecs::ecs_destroy(next.ecs);
        return false;
    }
    *out = next;
    return true;
}
void world_destroy(World *world) {
    if (!world) return;
    ecs::ecs_destroy(world->ecs);
    *world = {};
}
ecs::EcsStatus world_add_player(World *world, uint32_t definition, ecs::EcsEntity *out) {
    if (out) *out = {};
    if (!world || !world->ecs || !out || definition >= world->content->building_count)
        return ecs::ECS_INVALID;
    ecs::EcsEntity entity{};
    auto status = ecs::ecs_spawn(world->ecs, {&world->player, 1}, &entity);
    if (status != ecs::ECS_OK) return status;
    const Player value{definition, {}};
    status = ecs::ecs_set(world->ecs, entity, world->player, &value);
    if (status != ecs::ECS_OK) {
        ecs::ecs_despawn(world->ecs, entity);
        return status;
    }
    *out = entity;
    return ecs::ECS_OK;
}
PlacementStatus world_place_headquarters(World *world, ecs::EcsEntity owner, float x, float z,
                                         ecs::EcsEntity *out) {
    if (out) *out = {};
    if (!world || !world->ecs || !out || !isfinite(x) || !isfinite(z)) return PLACEMENT_INVALID;
    const auto *player = static_cast<const Player *>(ecs::ecs_get_const(world->ecs, owner, world->player));
    if (!player || player->starting_building >= world->content->building_count) return PLACEMENT_INVALID;
    if (player->headquarters.generation) return PLACEMENT_ALREADY_PLACED;
    const uint32_t definition = player->starting_building;
    const auto &def = world->content->buildings[definition];
    // Use double for bounds and distances to avoid overflow of finite float inputs.
    const double half_width = double(def.width) * .5, half_depth = double(def.depth) * .5;
    if (fabs(double(x)) + half_width > double(world->content->map_width) * .5 ||
        fabs(double(z)) + half_depth > double(world->content->map_depth) * .5)
        return PLACEMENT_OUTSIDE_MAP;

    const ecs::EcsComponent types[] = {world->scene.local, world->building};
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(world->ecs, {types, 2}, {}, &query) != ecs::ECS_OK) return PLACEMENT_INVALID;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &batch)) == ecs::ECS_OK) {
        size_t transform_stride{}, building_stride{};
        const auto *positions = static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch, types[0], &transform_stride));
        const auto *buildings = static_cast<const Building *>(ecs::ecs_batch_column(&batch, types[1], &building_stride));
        if (!positions || !buildings || transform_stride != sizeof(scene::Transform) || building_stride != sizeof(Building))
            return PLACEMENT_INVALID;
        for (uint32_t i = 0; i < batch.count; ++i) {
            if (buildings[i].definition >= world->content->building_count) return PLACEMENT_INVALID;
            const auto &other = world->content->buildings[buildings[i].definition];
            const auto &p = positions[i].translation;
            if (fabs(double(x) - p.x) < half_width + double(other.width) * .5 &&
                fabs(double(z) - p.z) < half_depth + double(other.depth) * .5)
                return PLACEMENT_OCCUPIED;
        }
    }
    if (status != ecs::ECS_END) return PLACEMENT_INVALID;
    ecs::EcsEntity entity{};
    if (ecs::ecs_spawn(world->ecs, {&world->building, 1}, &entity) != ecs::ECS_OK)
        return PLACEMENT_LIMIT;
    const Building building{definition, owner, def.hp};
    scene::Transform transform{};
    transform.translation = {x, 0, z};
    const Player updated{definition, entity};
    if (ecs::ecs_set(world->ecs, entity, world->building, &building) != ecs::ECS_OK ||
        ecs::ecs_set(world->ecs, entity, world->scene.local, &transform) != ecs::ECS_OK ||
        ecs::ecs_set(world->ecs, owner, world->player, &updated) != ecs::ECS_OK) {
        ecs::ecs_despawn(world->ecs, entity);
        return PLACEMENT_INVALID;
    }
    *out = entity;
    return PLACEMENT_OK;
}
} // namespace veingine::examples::veinbash
