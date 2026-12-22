#include "world.hpp"
#include "asset_wait.hpp"
#include "content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace v = veingine::examples::veinbash;
namespace e = veingine::ecs;
namespace s = veingine::scene;
namespace as = veingine::assets;
static void check(bool valid, const char *description) {
    if (!valid) { fprintf(stderr, "Veinbash placement: %s\n", description); exit(1); }
}
static bool same(e::EcsEntity lhs, e::EcsEntity rhs) {
    return lhs.index == rhs.index && lhs.generation == rhs.generation;
}
int main(int argc, char **argv) {
    check(argc == 3, "scenario root and key required");
    // These are test input budgets, not game defaults or definition count limits.
    v::ContentLimits limits{10000, 16 * 1024 * 1024, 16 * 1024 * 1024, 1024 * 1024, 1000000};
    auto *assets = as::asset_server_create({argv[1], 2, 1, 2, 1, 1024,
                                           limits.max_source_bytes, limits.max_host_bytes, 4096});
    as::AssetTypeId type{};
    as::AssetHandle handle{};
    as::AssetInfo info{};
    check(assets && as::asset_register(assets, v::content_asset_loader(&limits), &type) == as::ASSET_OK &&
          as::asset_request(assets, type, argv[2], 0, &handle) == as::ASSET_OK &&
          veinbash_test::wait_asset(assets, handle, &info, 5000) && info.state == as::ASSET_READY,
          "load validated scenario through AssetServer");
    const auto *loaded = static_cast<const v::Content *>(as::asset_get(assets, handle, type));
    check(loaded, "resident content");
    // Read-only phase: no mutation/pump/release on the server until world teardown.
    const auto &content = *loaded;
    check(content.building_count && content.start_count, "fixture defines a building and start sites");
    // Both players use the same definition; scenario data determines the footprint.
    const uint32_t definition = content.starts[0].building;
    const auto &def = content.buildings[definition];
    const float start_x = content.starts[0].x, start_z = content.starts[0].z;
    check(content.map_width > def.width * 4 && content.map_depth > def.depth * 4,
          "fixture map has room for separated starts");
    v::World world{};
    check(v::world_create(&world, &content, {{4, 16, 16}, limits.max_host_bytes}), "world create");
    e::EcsEntity a{}, b{}, first{}, second{}, invalid{1,1};
    check(v::world_add_player(&world, definition, &a) == e::ECS_OK &&
          v::world_add_player(&world, definition, &b) == e::ECS_OK, "create two players");
    check(v::world_place_headquarters(&world, {}, 0, 0, &invalid) == v::PLACEMENT_INVALID && !invalid.generation,
          "stale player/clear output");
    check(v::world_place_headquarters(&world, a, content.map_width, 0, &invalid) == v::PLACEMENT_OUTSIDE_MAP,
          "reject footprint outside map");
    check(v::world_place_headquarters(&world, a, NAN, 0, &invalid) == v::PLACEMENT_INVALID,
          "reject nonfinite coordinate");
    check(e::ecs_stats(world.ecs).entities == 2, "failures create no entity");
    check(v::world_place_headquarters(&world, a, start_x, start_z, &first) == v::PLACEMENT_OK, "free position accepted");
    check(v::world_place_headquarters(&world, a, start_x + def.width*2, start_z, &invalid) == v::PLACEMENT_ALREADY_PLACED,
          "one initial headquarters per player");
    check(v::world_place_headquarters(&world, b, start_x + def.width*.5f, start_z, &invalid) == v::PLACEMENT_OCCUPIED,
          "overlapping footprints rejected");
    check(v::world_place_headquarters(&world, b, start_x + def.width*1.5f, start_z, &second) == v::PLACEMENT_OK,
          "different location accepted");
    const auto *p = static_cast<const v::Player *>(e::ecs_get_const(world.ecs, b, world.player));
    const auto *building = static_cast<const v::Building *>(e::ecs_get_const(world.ecs, second, world.building));
    check(p && building && same(p->headquarters, second) && same(building->owner, b) &&
          building->definition == definition && building->hp == def.hp, "authoritative instance state");
    auto *hierarchy = s::hierarchy_create(4);
    check(hierarchy && s::hierarchy_update(hierarchy, world.ecs, world.scene) == s::HIERARCHY_OK,
          "real spatial scene hierarchy");
    const auto *global = static_cast<const s::GlobalTransform *>(e::ecs_get_const(world.ecs, second, world.scene.global));
    check(global && global->matrix.values[12] == start_x + def.width*1.5f, "derived world position");
    check(e::ecs_stats(world.ecs).entities == 4, "exactly two players and two buildings");
    check(v::world_add_player(&world, definition, &invalid) == e::ECS_LIMIT && !invalid.generation,
          "capacity refusal preserves state");
    check(v::world_remove_building(&world, first) &&
          v::world_place_headquarters(&world, a, start_x, start_z, &invalid) == v::PLACEMENT_ALREADY_PLACED,
          "destruction does not restore free initial headquarters");
    s::hierarchy_destroy(hierarchy);
    v::world_destroy(&world);
    check(as::asset_release(assets, handle) == as::ASSET_OK, "release resident scenario");
    as::asset_server_destroy(assets);
    puts("Veinbash: data-driven initial placement, ownership, spatial state and rejection checks passed.");
}
