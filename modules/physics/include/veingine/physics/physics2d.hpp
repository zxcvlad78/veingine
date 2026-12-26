#pragma once
#include "veingine/physics/backend2d.hpp"
#include "veingine/physics/components.hpp"
#include "veingine/physics/result.hpp"
namespace veingine::physics {
struct PhysicsWorld2D;
struct PhysicsStats2D {uint32_t bodies{},capacity{};size_t core_allocated_bytes{};bool faulted{};};
struct PhysicsHit2D {ecs::EcsEntity entity{};float fraction{};Vec2 position{},normal{};bool hit{};};
struct PhysicsContact2D {
    ecs::EcsEntity a{},b{};
    Vec2 point{},normal_a_to_b{};
    float separation{},normal_impulse{};
};
using PhysicsContactVisitor2D=bool (*)(void *,const PhysicsContact2D &);
// Own one world per 2D ECS body set, using the same physics_register mapping
// as 3D. XY metres, Z is an untouched render layer, +Z rotation only.
// Static pose authored; dynamic/kinematic pose and velocity native output.
// Root unit scale. 3D body or compound child on a 2D body fails preflight.
// All inputs preflighted; backend failure faults world, no partial ECS write.
PhysicsWorld2D *physics2d_create(ecs::EcsWorld *,const scene::SceneComponents &,const PhysicsComponents &,const PhysicsConfig2D &,const Backend2D &);
PhysicsStatus physics2d_destroy(PhysicsWorld2D *);
PhysicsResult physics2d_step(PhysicsWorld2D *);
PhysicsResult physics2d_raycast(PhysicsWorld2D *,const Ray2D &,PhysicsHit2D *);
PhysicsResult physics2d_visit_contacts(PhysicsWorld2D *,PhysicsContactVisitor2D,void *);
PhysicsStats2D physics2d_stats(const PhysicsWorld2D *);
uint32_t physics2d_capabilities(const PhysicsWorld2D *);
} // namespace veingine::physics
