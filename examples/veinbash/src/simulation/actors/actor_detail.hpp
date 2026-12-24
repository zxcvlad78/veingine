#pragma once
#include "simulation/actors/actors.hpp"
#include "simulation/actors/navigation.hpp"
#include "veingine/spatial/grid.hpp"

namespace veingine::examples::veinbash {
struct ActorRow {
    ecs::EcsEntity entity;
    scene::Transform *transform;
    MoveOrder *order;
    ecs::EcsEntity owner;
    float radius,speed;uint64_t priority;
};
struct RouteSlot {
    FlowField *field;
    uint32_t goal, generation;
    float radius; // exemplar for rebuilding the identical clearance graph
    uint64_t clearance_key,revision;
    bool active, valid, replanned, tree, selected_only;
};
struct FormationMember {
    ecs::EcsEntity entity;
    uint64_t distance,priority;
    double lateral;
};
struct FormationCell {
    uint32_t cell;
    double forward,lateral;
};
// Technical upper bound on per-worker stack scratch, not a balance value.
constexpr uint32_t detour_ring_limit=16;
struct Actors {
    World *world;
    ActorRuntimeConfig config;
    uint32_t detour_near_ring, detour_max_ring;
    double egress_metres;
    spatial::Grid *grid;
    ActorRow *rows;
    spatial::Point *old_positions, *proposed;
    MoveState *states;
    uint8_t *accepted;
    RouteSlot *routes;
    ecs::EcsEntity *spawned;
    FormationMember *formation_members; // command-only reusable allocation
    FormationCell *formation_cells;
    uint32_t formation_capacity;
    uint32_t *access_claims; // lazily allocated cell->active destination counts
    bool access_batch,access_ready;
    uint32_t count;
    float max_radius, max_step;
    uint64_t last_map_revision,appearance_serial;
    bool has_route;
    ActorRuntimeStats stats;
};
namespace detail {
bool collect(Actors *);
bool rebuild(Actors *, const spatial::Point *, uint32_t);
bool candidate_overlaps(const Actors *, uint32_t index, uint32_t count);
float conservative_radius(double);
} // namespace detail
} // namespace veingine::examples::veinbash
