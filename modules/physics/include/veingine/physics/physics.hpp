#pragma once
#include "veingine/physics/backend.hpp"

namespace veingine::physics {

struct PhysicsWorld;
enum class PhysicsStatus : uint8_t {
    ok,invalid,invalid_body,invalid_transform,capacity,backend_failed,faulted,stale,unsupported,busy,invalid_load,contact_capacity,invalid_constraint,constraint_capacity,invalid_mesh,mesh_capacity,invalid_compound,compound_capacity
};
struct PhysicsResult {
    PhysicsStatus status{};
    ecs::EcsEntity entity{}; // actual offending body when there is one
};
struct PhysicsStats {
    uint32_t bodies{},capacity{};
    size_t core_allocated_bytes{}; // excludes third-party backend's internal memory
    bool faulted{};
    uint32_t contact_pairs{},contact_capacity{};
    uint64_t contact_step{}; // monotonically increasing committed lifecycle snapshot, zero before first
    uint32_t constraints{},constraint_capacity{},orphaned_constraints{};
    uint32_t mesh_shapes{},mesh_shape_capacity{},convex_shapes{},triangle_shapes{};
    uint32_t compounds{},compound_children{},compound_capacity{},compound_child_capacity{},orphaned_compound_children{};
};
struct PhysicsContact3D {
    ecs::EcsEntity a{},b{};
    scene::Vec3 point_a{},point_b{},normal_on_b{};
    float separation{},normal_impulse{};
};
using PhysicsContactVisitor=bool (*)(void *,const PhysicsContact3D &);
// One event per generation-qualified unordered body pair, not per manifold
// point. Canonical order (index, generation); end can refer to removed entities.
enum class ContactPhase : uint8_t { begin,persist,end };
struct PhysicsContactEvent3D {
    ecs::EcsEntity a{},b{};
    ContactPhase phase{};
};
using PhysicsContactEventVisitor=bool (*)(void *,const PhysicsContactEvent3D &);
struct PhysicsHit3D {
    ecs::EcsEntity entity{};
    float fraction{};
    scene::Vec3 position{},normal{};
    bool hit{};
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
// Read-only synchronous visitor of actual penetrating/touching contacts from
// last fixed tick. No ECS/backend mutations or reentry inside the visitor.
PhysicsResult physics_visit_contacts(PhysicsWorld *,PhysicsContactVisitor,void *);
// Optional last committed fixed-step pair diff; stable order, repeatable read.
// Compare PhysicsStats.contact_step with your last consumed step. No mutation
// or reentry from the visitor. A rejected preflight keeps the previous snapshot.
// If unique pairs exceed the authored budget after solve, the world faults;
// ECS transforms/velocities/loads are not published and no partial events escape.
PhysicsResult physics_visit_contact_events(PhysicsWorld *,PhysicsContactEventVisitor,void *);
uint32_t physics_capabilities(const PhysicsWorld *);
PhysicsStats physics_stats(const PhysicsWorld *);
const char *physics_status_text(PhysicsStatus);

} // namespace veingine::physics
