#pragma once
#include "veingine/physics/backend2d.hpp"
#include "veingine/physics/components.hpp"
#include "veingine/physics/result.hpp"
#include "veingine/physics/pair_events.hpp"
namespace veingine::physics {
struct PhysicsWorld2D;
struct PhysicsStats2D {
    uint32_t bodies{},capacity{};size_t core_allocated_bytes{};bool faulted{};
    uint32_t sensors{},contact_pairs{},contact_capacity{},overlap_pairs{},overlap_capacity{};
    uint64_t contact_step{},overlap_step{};
    uint32_t ccd_bodies{},constraints{},constraint_capacity{},orphaned_constraints{};
    uint32_t compounds{},compound_children{},orphaned_compound_children{},compound_capacity{},compound_child_capacity{};
    uint32_t polygons{},polygon_capacity{};
    uint32_t chains{},chain_capacity{},chain_segments{},chain_segment_capacity{};
    uint32_t query_capacity{};
};
struct PhysicsHit2D {ecs::EcsEntity entity{};float fraction{};Vec2 position{},normal{};bool hit{},sensor{};};
struct PhysicsVolumeHit2D {ecs::EcsEntity entity{};bool sensor{};};
struct PhysicsContact2D {
    ecs::EcsEntity a{},b{};
    Vec2 point{},normal_a_to_b{};
    float separation{},normal_impulse{};
};
using PhysicsContactVisitor2D=bool (*)(void *,const PhysicsContact2D &);
using PhysicsOverlap2D=PhysicsOverlap;
using PhysicsOverlapVisitor2D=PhysicsOverlapVisitor;
// Own one world per 2D ECS body set, using the same physics_register mapping
// as 3D. XY metres, Z is an untouched render layer, +Z rotation only.
// Static pose authored; dynamic/kinematic pose and velocity native output.
// Root unit scale. 3D body or compound child on a 2D body fails preflight.
// All inputs preflighted; backend failure faults world, no partial ECS write.
PhysicsWorld2D *physics2d_create(ecs::EcsWorld *,const scene::SceneComponents &,const PhysicsComponents &,const PhysicsConfig2D &,const Backend2D &);
PhysicsStatus physics2d_destroy(PhysicsWorld2D *);
PhysicsResult physics2d_step(PhysicsWorld2D *);
PhysicsResult physics2d_raycast(PhysicsWorld2D *,const Ray2D &,PhysicsHit2D *);
// Read-only translation at committed native poses. Ignores initially
// overlapping fixture children; returns native geometric TOI (two-sided
// edge/chain query, not one-sided solid collision response).
PhysicsResult physics2d_sweep(PhysicsWorld2D *,const Sweep2D &,PhysicsHit2D *,ecs::EcsEntity ignore={});
// True fixed-pose convex overlap, one hit per root, ascending entity ID.
// Caller owns aligned disjoint output storage. On any failure both count
// and result bytes are unchanged; capacity=min(caller, configured budget).
PhysicsResult physics2d_query_overlap(PhysicsWorld2D *,const OverlapQuery2D &,PhysicsVolumeHit2D *out,uint32_t capacity,uint32_t *count,ecs::EcsEntity ignore={});
PhysicsResult physics2d_visit_contacts(PhysicsWorld2D *,PhysicsContactVisitor2D,void *);
PhysicsResult physics2d_visit_overlaps(PhysicsWorld2D *,PhysicsOverlapVisitor2D,void *);
// Optional last committed fixed-step pair diff, repeatable and stable.
// End can refer to removed generations; no callback reentry or mutations.
PhysicsResult physics2d_visit_contact_events(PhysicsWorld2D *,PhysicsContactEventVisitor2D,void *);
PhysicsResult physics2d_visit_overlap_events(PhysicsWorld2D *,PhysicsOverlapEventVisitor2D,void *);
PhysicsStats2D physics2d_stats(const PhysicsWorld2D *);
uint32_t physics2d_capabilities(const PhysicsWorld2D *);
} // namespace veingine::physics
