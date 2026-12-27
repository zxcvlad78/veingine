#pragma once

#include "veingine/ecs/world.hpp"
#include "veingine/scene/transform.hpp"
#include "content/prefab.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecsdb/database.hpp"

namespace veingine::examples::veinbash {
struct Content;
struct PrefabDefinition;
struct TerrainMap;
struct WorldIdentityIndex;
struct Anatomy;
struct Mobility;
struct WorldConfig { ecs::EcsConfig ecs; size_t terrain_bytes; size_t identity_bytes{}; }; // includes optional placement bitset
struct PlacementPreviewStats {uint64_t actor_visits{},snapshot_builds{};size_t snapshot_bytes{};};

// A world borrows immutable validated content until world_destroy.
// An AssetServer view is only valid if the entire lifetime is a read-only phase,
// with no mutations/pump/reload/release before world destruction.
// The caller
// owns all command authorization and the order in which commands are applied.
struct World {
    ecs::EcsWorld *ecs{};
    const Content *content{};
    scene::SceneComponents scene{};
    ecs::EcsComponent player{}, owner{}, prefab{}, appearance{}, construction_state{}, movement{};
    ecs::EcsComponent health{}, motion{}, vision{}, attack{}, footprint{},inventory_capacity{},interaction_access{};
    ecs::EcsComponent map_object{}, occupancy{},corpse{};
    ecs::EcsComponent item_mass{UINT32_MAX},instance_item{UINT32_MAX},durability{UINT32_MAX};
    ecs::EcsComponent physical_inventory{UINT32_MAX},body_lift{UINT32_MAX},storage_grid{UINT32_MAX};
    ecs::EcsEntity *map_objects{}; // derived authored index to actual ECS entity
    ecsdb::Database *prefab_database{};
    ecsdb::Draft *prefab_draft{};
    ecs::EcsComponent *spawn_extras{};uint32_t spawn_extra_capacity{};
    TerrainMap *map{};
    uint32_t max_entities{};
    WorldIdentityIndex *identities{};
    Anatomy *anatomy{}; // immutable resolved definitions; regional condition lives only in ECS
    Mobility *mobility{}; // optional resolved profile/dirty work; effective speed is native derived ECS
    ecs::EcsComponent effective_motion{UINT32_MAX};
    ecs::EcsComponent network_identity{};
    uint64_t *placement_bits{};size_t placement_words{};
    bool placement_batch_active{},placement_snapshot_ready{},placement_actors_valid{};
    mutable PlacementPreviewStats placement_stats{};
};
struct Player {
    uint32_t starting_building;
    ecs::EcsEntity headquarters; // currently existing HQ; zero after loss
    bool headquarters_placed{}; // permanent single-placement authority, independent of live link
};
struct Owner { ecs::EcsEntity owner; };
struct PrefabRef { const PrefabDefinition *definition; }; // borrowed local content, never serialized
struct IndividualAppearance { uint64_t appearance_seed{},appearance_code{UINT64_MAX}; };
struct ConstructionState { bool finished{true}; };
// Pending retirement means residual native motion fields are inert.
struct Corpse {uint64_t death_tick;bool retirement_pending{};};
const Corpse *world_corpse(const World &,ecs::EcsEntity);
// Map placement identity and installed occupancy are runtime-only; native
// geometry/Transform are the authoritative data. Never recalculate removal
// from a possibly changed position or serialize the runtime raster.
struct MapObjectRef { uint32_t index; };
struct PlacedFootprint { TerrainCellRect cells; bool active; };
ecs::EcsEntity world_map_object(const World &,uint32_t authored_index);
const PlacedFootprint *world_placed_footprint(const World &,ecs::EcsEntity);
bool world_prepare_occupancy_release(const World &,ecs::EcsEntity,MapOccupancyChange *);
bool world_commit_occupancy_release(World &,ecs::EcsEntity,const MapOccupancyChange &);
// Read-only temporary projections for legacy catalog-index consumers. These
// are never registered, stored in ECS, or used by the hot movement/fog queries.
struct ActorView {uint32_t definition{UINT32_MAX};ecs::EcsEntity owner{};float body_scale{1};uint64_t appearance_seed{},appearance_code{UINT64_MAX};};
struct BuildingView {uint32_t definition{UINT32_MAX};ecs::EcsEntity owner{};bool finished{};};
const ActorView *world_body_view(const World &,ecs::EcsEntity,ActorView *);
const ActorView *world_actor_view(const World &,ecs::EcsEntity,ActorView *);
const BuildingView *world_building_view(const World &,ecs::EcsEntity,BuildingView *);
ecs::EcsEntity world_owner(const World &,ecs::EcsEntity);
const PrefabDefinition *world_prefab(const World &,ecs::EcsEntity);
bool world_alive(const World &,ecs::EcsEntity); // health absent is not a corpse
bool world_finished(const World &,ecs::EcsEntity);
float actor_collision_radius(const PrefabDefinition &,float body_scale);
float actor_collision_radius(const World &,ecs::EcsEntity);
float world_health(const World &,ecs::EcsEntity);
const InventoryCapacity *world_inventory_capacity(const World &,ecs::EcsEntity);
bool world_physical_inventory(const World &,ecs::EcsEntity);
const BodyLift *world_body_lift(const World &,ecs::EcsEntity);
const InteractionAccess *world_interaction_access(const World &,ecs::EcsEntity);
const Motion *world_motion(const World &,ecs::EcsEntity);
// Motion on a live, non-corpse entity; Health may be absent.
const Motion *world_live_motion(const World &,ecs::EcsEntity);
const Attack *world_attack(const World &,ecs::EcsEntity);
// Spawn actual authored native payloads and native-only runtime metadata in one archetype.
ecs::EcsStatus world_spawn_prefab(World &,const PrefabDefinition &,ecs::EcsTypes extras,uint32_t count,ecs::EcsEntity *out);
// Cold exact prefab composition admission; no handles or portable IDs.
ecs::EcsStatus world_reserve_prefab(World &,const PrefabDefinition &,ecs::EcsTypes extras,uint32_t capacity);
float actor_max_collision_radius(const PrefabDefinition &);
struct RouteHandle { uint32_t index, generation; };
constexpr bool operator==(RouteHandle lhs, RouteHandle rhs) {
    return lhs.index == rhs.index && lhs.generation == rhs.generation;
}
enum MoveState : uint8_t { MOVE_IDLE, MOVE_TRAVELLING, MOVE_ARRIVED, MOVE_BLOCKED, MOVE_NO_PATH, MOVE_STALE };
struct MoveOrder {
    RouteHandle route;
    uint32_t waypoint;
    MoveState state;
    uint32_t detour_goal{UINT32_MAX}; // local repair target; invalidated with shared route
    uint32_t destination{UINT32_MAX}; // reserved formation cell; otherwise shared route goal
    uint32_t detour_steps{}; // actual remaining swept BFS edges to retained detour goal
    ecs::EcsEntity authorized_owner{}; // actual player who authorized this route
    bool direct_checked{}; // full static LOS probe already performed for this route/revision
};
enum PlacementStatus {
    PLACEMENT_OK,
    PLACEMENT_INVALID,
    PLACEMENT_ALREADY_PLACED,
    PLACEMENT_OUTSIDE_MAP,
    PLACEMENT_OCCUPIED,
    PLACEMENT_BLOCKED,
    PLACEMENT_LIMIT,
    PLACEMENT_UNSEEN,
    PLACEMENT_INTERNAL // rollback of an unpublished entity failed
};

bool world_create(World *, const Content *, WorldConfig);
void world_destroy(World *);
ecs::EcsStatus world_add_player(World *, uint32_t starting_building, ecs::EcsEntity *);
// Position is the footprint center in map coordinates. For the initial flat
// map, placement can use any point whose entire footprint fits inside the map.
// Occupied footprints and blocked terrain reject the command; touching geometric
// boundaries are allowed if the conservative terrain-cell overlay permits it.
// Read-only authoritative geometry/ownership/capacity preflight. The actual
// operation revalidates the same checks before committing ECS and terrain.
// Synchronous read-only preview batch; callback must not mutate world/map or
// call a placement commit. No snapshot token escapes the scope. A missing
// bitset budget/allocation falls back to the same live evaluator.
using PlacementBatchRead=void (*)(void *);
bool world_placement_batch(World *,PlacementBatchRead,void *);
PlacementPreviewStats world_placement_stats(const World &);
PlacementStatus world_check_headquarters_placement(const World *,ecs::EcsEntity player,float x,float z);
PlacementStatus world_check_building_placement(const World *,ecs::EcsEntity player,uint32_t definition,float x,float z);
PlacementStatus world_place_headquarters(World *, ecs::EcsEntity player, float x, float z,
                                         ecs::EcsEntity *out);
// Low-level authoritative site placement: requires a live owned HQ, and
// always creates an unfinished site. Construction owns economy/stock checks.
PlacementStatus world_place_building(World *, ecs::EcsEntity player, uint32_t definition,
                                     float x, float z, ecs::EcsEntity *out);
// Optional authoritative setup is performed on the unpublished, initialized
// entity before adding its footprint or consuming the player's HQ slot. The
// rollback callback must remove any partial setup, including after a failed
// prepare. Both callbacks execute synchronously on the owner thread; neither
// may publish commands, alter the map or acquire presentation resources.
struct WorldPlacementSetup {
    void *context{};
    PlacementStatus (*prepare)(void *,ecs::EcsEntity){};
    bool (*rollback)(void *,ecs::EcsEntity){};
};
PlacementStatus world_place_headquarters_with(World *,ecs::EcsEntity,float x,float z,WorldPlacementSetup,ecs::EcsEntity *out);
PlacementStatus world_place_building_with(World *,ecs::EcsEntity,uint32_t definition,float x,float z,WorldPlacementSetup,ecs::EcsEntity *out);
// Removal must restore the terrain overlay. Do not despawn buildings directly.
bool world_remove_building(World *, ecs::EcsEntity);
} // namespace veingine::examples::veinbash
