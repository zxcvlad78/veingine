#pragma once
#include "veingine/physics/backend.hpp"

namespace veingine::physics {

struct PhysicsWorld;
enum class PhysicsStatus : uint8_t {
    ok,invalid,invalid_body,invalid_transform,capacity,backend_failed,faulted,stale,unsupported,busy,invalid_load
};
struct PhysicsResult {
    PhysicsStatus status{};
    ecs::EcsEntity entity{}; // actual offending body when there is one
};
struct PhysicsStats {
    uint32_t bodies{},capacity{};
    size_t core_allocated_bytes{}; // excludes third-party backend's internal memory
    bool faulted{};
};
struct PhysicsContact3D {
    ecs::EcsEntity a{},b{};
    scene::Vec3 point_a{},point_b{},normal_on_b{};
    float separation{},normal_impulse{};
};
using PhysicsContactVisitor=bool (*)(void *,const PhysicsContact3D &);
struct PhysicsHit3D {
    ecs::EcsEntity entity{};
    float fraction{};
    scene::Vec3 position{},normal{};
    bool hit{};
};

// Owner-thread only. World and registered components must outlive PhysicsWorld.
// One physics world per governed ECS body set. No simultaneous ECS mutations.
// Fixed tick: preflight actual ECS data, sync changed/new/removed bodies, step
// apply queued loads, step once, validate all dynamic results, and publish
// Transform/Velocity and consume loads together. Failed ticks preserve loads.
// Root/unscaled transforms only in v1; collisions have explicit authored sizes.
PhysicsWorld *physics_create(ecs::EcsWorld *,const scene::SceneComponents &,const PhysicsComponents &,
                             const PhysicsConfig &,const Backend3D &);
PhysicsStatus physics_destroy(PhysicsWorld *); // busy while a visitor/step is active
PhysicsResult physics_step(PhysicsWorld *);
PhysicsResult physics_raycast(PhysicsWorld *,const Ray3D &,PhysicsHit3D *);
// Read-only synchronous visitor of actual penetrating/touching contacts from
// last fixed tick. No ECS/backend mutations or reentry inside the visitor.
PhysicsResult physics_visit_contacts(PhysicsWorld *,PhysicsContactVisitor,void *);
uint32_t physics_capabilities(const PhysicsWorld *);
PhysicsStats physics_stats(const PhysicsWorld *);
const char *physics_status_text(PhysicsStatus);

} // namespace veingine::physics
