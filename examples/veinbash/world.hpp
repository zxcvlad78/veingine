#pragma once

#include "veingine/ecs/world.hpp"
#include "veingine/scene/transform.hpp"

namespace veingine::examples::veinbash {
struct Content;

// A world borrows immutable validated content until world_destroy.
// An AssetServer view is only valid if the entire lifetime is a read-only phase,
// with no mutations/pump/reload/release before world destruction.
// The caller
// owns all command authorization and the order in which commands are applied.
struct World {
    ecs::EcsWorld *ecs{};
    const Content *content{};
    scene::SceneComponents scene{};
    ecs::EcsComponent player{}, building{};
};
struct Player {
    uint32_t starting_building;
    ecs::EcsEntity headquarters; // nonzero even if its owner later loses the building
};
struct Building {
    uint32_t definition;
    ecs::EcsEntity owner;
    float hp;
};
enum PlacementStatus {
    PLACEMENT_OK,
    PLACEMENT_INVALID,
    PLACEMENT_ALREADY_PLACED,
    PLACEMENT_OUTSIDE_MAP,
    PLACEMENT_OCCUPIED,
    PLACEMENT_LIMIT
};

bool world_create(World *, const Content *, ecs::EcsConfig);
void world_destroy(World *);
ecs::EcsStatus world_add_player(World *, uint32_t starting_building, ecs::EcsEntity *);
// Position is the footprint center in map coordinates. For the initial flat
// map, placement can use any point whose entire footprint fits inside the map.
// Occupied footprints reject the command; touching boundaries are allowed.
PlacementStatus world_place_headquarters(World *, ecs::EcsEntity player, float x, float z,
                                         ecs::EcsEntity *out);
} // namespace veingine::examples::veinbash
