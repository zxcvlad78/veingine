#pragma once
#include "veingine/physics/components.hpp"

namespace veingine::physics {

// Author supplied operating bounds, in the same SI units as components.
// Validate inputs/outputs before the solver and before ECS publication.
struct PhysicsLimits3D {
    float max_position{},min_extent{},max_extent{},min_mass{},max_mass{};
    float max_linear_speed{},max_angular_speed{},max_acceleration{},max_friction{};
    // Explicit magnitude budgets (0 disables that load channel).
    float max_force{},max_torque{},max_impulse{},max_angular_impulse{};
};
struct PhysicsConfig {
    uint32_t max_bodies{};
    uint64_t fixed_step_ns{};
    scene::Vec3 gravity{};
    uint32_t solver_iterations{};
    PhysicsLimits3D limits{};
    // Optional bounded distinct touching body pairs; zero disables lifecycle tracking.
    uint32_t max_contact_pairs{};
    // Explicit exit hysteresis in metres for existing touching pairs only.
    // Zero = exact touching; cannot generate Begin from a speculative point.
    float contact_release_distance{};
};
struct Pose3D {scene::Vec3 translation{};scene::Quaternion rotation{};};
struct BodyState3D {Pose3D pose{};Velocity3D velocity{};};
struct Ray3D {
    scene::Vec3 from{},to{};
    uint32_t group{},mask{};
};
struct BackendHit3D {
    uint32_t slot{};
    float fraction{};
    scene::Vec3 position{},normal{};
    bool hit{};
};

struct BackendContact3D {
    uint32_t a{},b{};
    scene::Vec3 point_a{},point_b{},normal_on_b{}; // B toward A
    float separation{},normal_impulse{}; // signed metres, N*s
};
using BackendContactVisitor=bool (*)(void *,const BackendContact3D &);
// A capability bit is present iff its callback is provided.
inline constexpr uint32_t physics_rays=1u,physics_contacts=2u,physics_loads=4u;
inline constexpr uint32_t physics_capabilities_v3=physics_rays|physics_contacts|physics_loads;

// Trusted, in-process backend contract. The core assigns bounded slot indices;
// no ECS pointers or persistent IDs cross this boundary. Table is copied at
// creation; all callbacks execute serially on the physics owner thread.
// Callbacks must not throw or reenter the owner world.
// Backend failure makes that physics world unusable until recreated. A
// failing operation must leave the context destroyable, never publish ECS.
inline constexpr uint32_t physics_backend_abi=3;
struct Backend3D {
    uint32_t version{},size{},capabilities{};
    void *(*create)(const PhysicsConfig &){};
    void (*destroy)(void *){};
    bool (*add)(void *,uint32_t slot,const RigidBody3D &,const Collider3D &,const BodyState3D &){};
    void (*remove)(void *,uint32_t slot){};
    bool (*write)(void *,uint32_t slot,const BodyState3D &){};
    bool (*read)(void *,uint32_t slot,BodyState3D *){};
    bool (*step)(void *,float seconds){};
    bool (*raycast)(void *,const Ray3D &,BackendHit3D *){};
    // Visit actual manifold points from last solver step with separation <=
    // supplied maximum (metres, >=0). 0 gives strictly touching/penetrating
    // points; a positive limit can keep an already touching pair alive.
    // False visitor return stops normally; backend false means an error.
    bool (*contacts)(void *,float max_separation,BackendContactVisitor,void *){};
    // Only nonzero, validated loads for dynamic bodies, just before step.
    bool (*apply_load)(void *,uint32_t slot,const Load3D &){};
};
bool physics_backend_valid(const Backend3D &);

} // namespace veingine::physics
