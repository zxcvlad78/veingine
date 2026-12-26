#pragma once
#include "veingine/physics/components2d.hpp"
#include "veingine/physics/limits.hpp"
namespace veingine::physics {
struct PhysicsConfig2D {
    uint32_t max_bodies{};
    uint64_t fixed_step_ns{};
    Vec2 gravity{};
    uint32_t velocity_iterations{},position_iterations{};
    PhysicsLimits2D limits{};
    // Distinct generation-qualified pairs per snapshot; zero disables history.
    uint32_t max_contact_pairs{},max_overlap_pairs{};
};
struct Pose2D {Vec2 position{};float angle{};}; // radians about +Z
struct BodyState2D {Pose2D pose{};Velocity2D velocity{};};
enum class SensorRayMode2D : uint8_t { exclude,include,only };
struct Ray2D {Vec2 from{},to{};uint32_t group{},mask{};SensorRayMode2D sensors{};};
inline constexpr bool sensor_ray_valid(SensorRayMode2D mode){
    return mode==SensorRayMode2D::exclude||mode==SensorRayMode2D::include||mode==SensorRayMode2D::only;
}
inline constexpr bool sensor_ray_matches(SensorRayMode2D mode,bool sensor){
    return mode==SensorRayMode2D::include||(sensor?mode==SensorRayMode2D::only:mode==SensorRayMode2D::exclude);
}
struct BackendHit2D {uint32_t slot{};float fraction{};Vec2 position{},normal{};bool hit{};};
struct BackendContact2D {
    uint32_t a{},b{};
    Vec2 point{},normal_a_to_b{};
    float separation{},normal_impulse{};
};
using BackendContactVisitor2D=bool (*)(void *,const BackendContact2D &);
// A real sensor pair, no fictitious manifold, normal, or impulse.
struct BackendOverlap2D {uint32_t a{},b{};};
using BackendOverlapVisitor2D=bool (*)(void *,const BackendOverlap2D &);
inline constexpr uint32_t physics2d_rays=1u,physics2d_contacts=2u,physics2d_loads=4u,physics2d_sensors=8u;
// Exact authored field changes: unselected fields remain native-owned.
// Velocity-only edits never reset an unwrapped native rotation.
inline constexpr uint32_t physics2d_write_position=1u,physics2d_write_rotation=2u,physics2d_write_velocity=4u;
inline constexpr uint32_t physics_backend2d_abi=2;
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
};
bool physics2d_backend_valid(const Backend2D &);
} // namespace veingine::physics
