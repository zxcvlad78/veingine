#pragma once
#include "veingine/physics/components2d.hpp"
#include "veingine/physics/compound.hpp"
#include "veingine/physics/limits.hpp"
#include "veingine/physics/sensor.hpp"
#include "veingine/physics/result.hpp"
#include "veingine/assets/chain2d.hpp"
namespace veingine::assets {struct AssetServer;}
namespace veingine::jobs {struct JobPool;}
namespace veingine::physics {
// Optional real terrain chains, aggregate native broad-phase edge budget.
struct ChainConfig2D {assets::AssetServer *server{};assets::AssetTypeId type{};uint32_t max_chains{},max_vertices{},max_segments{};};
struct PhysicsConfig2D {
    uint32_t max_bodies{};
    uint64_t fixed_step_ns{};
    Vec2 gravity{};
    uint32_t velocity_iterations{},position_iterations{};
    PhysicsLimits2D limits{};
    // Distinct generation-qualified pairs per snapshot; zero disables history.
    uint32_t max_contact_pairs{},max_overlap_pairs{};
    uint32_t max_constraints{};
    float max_constraint_anchor{},max_constraint_length{},max_constraint_angle{}; // m, m, rad
    CompoundConfig compounds{};
    uint32_t max_polygons{}; // actual body/marked child authored polygon records, zero disables
    ChainConfig2D chains{};
    uint32_t max_query_hits{}; // bounded transactional overlap result scratch; zero disables
    uint32_t native_substeps{}; // explicit substep solver; legacy iteration counts must both be zero
    // Optional borrowed shared pool, kept alive and externally synchronized
    // throughout the world lifetime. Opt-in only on a supporting backend.
    jobs::JobPool *job_pool{};
};
struct Pose2D {Vec2 position{};float angle{};}; // radians about +Z
struct BodyState2D {Pose2D pose{};Velocity2D velocity{};};
// Validated fixture geometry and local pose relative to the authored body origin.
// The native solver computes the actual center of mass from all area fixtures.
struct BackendCompoundChild2D {Collider2D collider{};Pose2D local{};const Polygon2D *polygon{};}; // borrowed only during add
using SensorRayMode2D=SensorRayMode;
struct Ray2D {Vec2 from{},to{};uint32_t group{},mask{};SensorRayMode sensors{};};
// Fixed-orientation translation of actual box/circle/convex polygon.
// polygon is borrowed only for this synchronous query, null for primitives.
struct Sweep2D {Collider2D shape{};Vec2 from{},to{};float angle{};uint32_t group{},mask{};SensorRayMode sensors{};const Polygon2D *polygon{};};
// Actual fixed-pose convex volume; source polygon borrowed for this call.
struct OverlapQuery2D {Collider2D shape{};Pose2D pose{};uint32_t group{},mask{};SensorRayMode sensors{};const Polygon2D *polygon{};};
// Native root slot only, emitted once; false stops traversal successfully.
using BackendVolumeVisitor2D=BackendVolumeVisitor;
struct BackendHit2D {uint32_t slot{};float fraction{};Vec2 position{},normal{};bool hit{};};
struct BackendContact2D {
    uint32_t a{},b{};
    Vec2 point{},normal_a_to_b{};
    float separation{},normal_impulse{};
};
using BackendContactVisitor2D=bool (*)(void *,const BackendContact2D &);
// A real sensor pair, no fictitious manifold, normal, or impulse.
using BackendOverlap2D=BackendOverlap;
using BackendOverlapVisitor2D=BackendOverlapVisitor;
inline constexpr uint32_t physics2d_rays=1u,physics2d_contacts=2u,physics2d_loads=4u,physics2d_sensors=8u,physics2d_ccd=16u,physics2d_constraints=32u,physics2d_edges=64u,physics2d_compound=128u,physics2d_polygons=256u,physics2d_chains=512u,physics2d_sweeps=1024u,physics2d_volume_queries=2048u,physics2d_substep_solver=4096u,physics2d_contact_pairs=8192u,physics2d_shared_jobs=16384u;
// Exact authored field changes: unselected fields remain native-owned.
// Velocity-only edits never reset an unwrapped native rotation.
inline constexpr uint32_t physics2d_write_position=1u,physics2d_write_rotation=2u,physics2d_write_velocity=4u;
inline constexpr uint32_t physics_backend2d_abi=11;
// Trusted synchronous in-process native solver. No ECS handles cross the ABI.
// Failure must leave a destroyable context. No callbacks may reenter ECS.
struct Backend2D {
    uint32_t version{},size{},capabilities{};
    void *(*create)(const PhysicsConfig2D &){};
    void (*destroy)(void *){};
    bool (*add)(void *,uint32_t,const RigidBody2D &,const Collider2D &,const BodyState2D &,bool sensor){};
    bool (*remove)(void *,uint32_t){};
    bool (*write)(void *,uint32_t,const BodyState2D &,uint32_t changes){};
    bool (*read)(void *,uint32_t,BodyState2D *){};
    bool (*step)(void *,float){};
    bool (*raycast)(void *,const Ray2D &,BackendHit2D *){};
    bool (*contacts)(void *,BackendContactVisitor2D,void *){};
    bool (*apply_load)(void *,uint32_t,const Load2D &){};
    // Actual touching sensor pairs at native post-step poses.
    bool (*overlaps)(void *,BackendOverlapVisitor2D,void *){};
    // Native dynamic-dynamic continuous flag; static CCD remains native default.
    bool (*configure_ccd)(void *,uint32_t slot,bool enabled){};
    // Validated local authored joint and independently bounded joint slot.
    bool (*add_constraint)(void *,uint32_t slot,uint32_t body_a,uint32_t body_b,const Constraint2D &){};
    bool (*remove_constraint)(void *,uint32_t slot){};
    bool (*add_compound)(void *,uint32_t,const RigidBody2D &,const BodyState2D &,const BackendCompoundChild2D *,uint32_t,bool sensor){};
    bool (*add_polygon)(void *,uint32_t,const RigidBody2D &,const BodyState2D &,const Polygon2D &,bool sensor){};
    bool (*add_chain)(void *,uint32_t,const RigidBody2D &,const BodyState2D &,const assets::ChainData2D &){};
    bool (*sweep)(void *,const Sweep2D &,uint32_t ignored_slot,BackendHit2D *){};
    bool (*query_overlap)(void *,const OverlapQuery2D &,uint32_t ignored_slot,BackendVolumeVisitor2D,void *){};
    // Optional one actual solved witness per root pair; raw contacts remain complete.
    bool (*contact_pairs)(void *,BackendContactVisitor2D,void *){};
    // Optional admission before *any* step mutation; a rejected admission
    // is recoverable. End consumes a successful admission on every path.
    PhysicsStatus (*begin_step)(void *){};
    void (*end_step)(void *){};
};
bool physics2d_backend_valid(const Backend2D &);
} // namespace veingine::physics
