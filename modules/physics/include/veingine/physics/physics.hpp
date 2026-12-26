#pragma once
#include "veingine/physics/backend.hpp"
#include "veingine/physics/result.hpp"
#include "veingine/physics/pair_events.hpp"

namespace veingine::physics {

struct PhysicsWorld;
struct PhysicsStats {
    uint32_t bodies{},capacity{};
    size_t core_allocated_bytes{}; // excludes third-party backend's internal memory
    bool faulted{};
    uint32_t contact_pairs{},contact_capacity{};
    uint64_t contact_step{}; // monotonically increasing committed lifecycle snapshot, zero before first
    uint32_t constraints{},constraint_capacity{},orphaned_constraints{};
    uint32_t mesh_shapes{},mesh_shape_capacity{},convex_shapes{},triangle_shapes{};
    uint32_t compounds{},compound_children{},compound_capacity{},compound_child_capacity{},orphaned_compound_children{};
    uint32_t sensors{},overlap_pairs{},overlap_capacity{};uint64_t overlap_step{};
    uint32_t ccd_bodies{};
    uint32_t query_capacity{};
};
struct PhysicsContact3D {
    ecs::EcsEntity a{},b{};
    scene::Vec3 point_a{},point_b{},normal_on_b{};
    float separation{},normal_impulse{};
};
using PhysicsContactVisitor=bool (*)(void *,const PhysicsContact3D &);
using PhysicsVolumeHit3D=PhysicsVolumeHit;
struct PhysicsHit3D {
    ecs::EcsEntity entity{};
    float fraction{};
    scene::Vec3 position{},normal{};
    bool hit{},sensor{};
};

// Owner-thread only. World and registered components must outlive PhysicsWorld.
// One physics world per governed ECS body set. No simultaneous ECS mutations.
// Fixed tick: preflight actual ECS data, retire affected joints before bodies,
// sync bodies/joints, apply queued loads, step once, validate outputs, publish
// Transform/Velocity and consume loads together. Failed ticks preserve loads.
// Root/unscaled transforms only currently; collisions have explicit authored sizes.
PhysicsWorld *physics_create(ecs::EcsWorld *,const scene::SceneComponents &,const PhysicsComponents &,
                             const PhysicsConfig &,const Backend3D &);
PhysicsStatus physics_destroy(PhysicsWorld *); // busy while a visitor/step is active
PhysicsResult physics_step(PhysicsWorld *);
PhysicsResult physics_raycast(PhysicsWorld *,const Ray3D &,PhysicsHit3D *);
// Read-only translated primitive sweep at committed native poses. Optional
// exact live body exclusion; stale/unsynchronized exclusions fail closed.
PhysicsResult physics_sweep(PhysicsWorld *,const Sweep3D &,PhysicsHit3D *,ecs::EcsEntity ignore={});
// Fixed-pose volume, unique live roots in entity-index order. Caller output
// and count remain unchanged on error (including configured/caller capacity).
PhysicsResult physics_query_overlap(PhysicsWorld *,const OverlapQuery3D &,PhysicsVolumeHit3D *out,uint32_t capacity,uint32_t *count,ecs::EcsEntity ignore={});
// Read-only synchronous visitor of actual penetrating/touching contacts from
// last fixed tick. No ECS/backend mutations or reentry inside the visitor.
PhysicsResult physics_visit_contacts(PhysicsWorld *,PhysicsContactVisitor,void *);
PhysicsResult physics_visit_overlaps(PhysicsWorld *,PhysicsOverlapVisitor,void *);
// Optional last committed fixed-step pair diff; stable order, repeatable read.
// Compare PhysicsStats.contact_step with your last consumed step. No mutation
// or reentry from the visitor. A rejected preflight keeps the previous snapshot.
// If unique pairs exceed the authored budget after solve, the world faults;
// ECS transforms/velocities/loads are not published and no partial events escape.
PhysicsResult physics_visit_contact_events(PhysicsWorld *,PhysicsContactEventVisitor,void *);
PhysicsResult physics_visit_overlap_events(PhysicsWorld *,PhysicsContactEventVisitor,void *);
uint32_t physics_capabilities(const PhysicsWorld *);
PhysicsStats physics_stats(const PhysicsWorld *);

} // namespace veingine::physics
