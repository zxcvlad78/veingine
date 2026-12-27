#pragma once
#include "veingine/scene/transform.hpp"
#include "veingine/physics/body.hpp"
#include "veingine/physics/components2d.hpp"
#include "veingine/assets/types.hpp"

namespace veingine::physics {

enum class Shape3D : uint32_t { invalid, box, sphere, capsule_y, convex_mesh, triangle_mesh, compound };

inline constexpr bool mesh_shape(Shape3D s){return s==Shape3D::convex_mesh||s==Shape3D::triangle_mesh;}

// All lengths in metres, mass in kilograms, velocities in m/s and rad/s.
// A box uses xyz half extents. A sphere uses x radius (y=z=0).
// A Y-axis capsule uses x radius and y half cylinder height (z=0).
// Compound dimensions and margin are zero; actual marked child colliders define it.
// Zero is deliberately an invalid shape, not an implicit gameplay shape.
struct Collider3D {
    Shape3D shape{};
    scene::Vec3 dimensions{};
    float convex_margin{}; // explicit box/hull/triangle contact margin; sphere/capsule radius is intrinsic
};
// Sparse source for mesh shapes. Positions are local metres, dimensions
// must be zero. The portable path/variant is reflected; the caller resolves
// the handle in the configured AssetServer. Physics takes no strong reference.
// The caller keeps a strong reference until the source is removed or replaced.
// Shared portable collider asset path budget.
inline constexpr size_t mesh_collider_path_capacity=256;
struct MeshColliderSource3D {
    char path[mesh_collider_path_capacity]{};
    uint64_t variant{};
    assets::AssetHandle handle{};
};
// Root-only chain asset. Caller resolves/retains the exact handle as above.
struct ChainColliderSource2D {
    char path[mesh_collider_path_capacity]{};uint64_t variant{};assets::AssetHandle handle{};
};
struct Velocity3D {
    scene::Vec3 linear{},angular{};
};
// Optional native dynamic-body translational CCD using an authored swept
// sphere proxy. Absence disables this policy. Both fields are metres.
struct Ccd3D {float motion_threshold{},swept_radius{};};
// Separately registered zero-size ccd_linear_cast tag: full actual shape
// translation under the authored world policy. Mutually exclusive with Ccd3D.
// World-space load for exactly one successful fixed step. Force (N) and
// torque (N*m) act for that step; impulses (N*s, N*m*s) act once at its start.
// Applied about the centre of mass; for off-centre loads supply r × force
// or r × impulse. Zero means no queued work. Sparse, never auto-added.
struct Load3D {
    scene::Vec3 force{},torque{},impulse{},angular_impulse{};
};
enum class ConstraintKind3D : uint32_t { invalid,point,fixed };
// Authored local, unscaled anchors/frames. Point aligns anchor positions
// but leaves relative rotation free; fixed aligns both frames. For point
// constraints the rotations must be identity (not ignored authoring data).
struct Constraint3D {
    ConstraintKind3D kind{};
    bool collide_connected{};
    scene::Vec3 anchor_a{},anchor_b{};
    scene::Quaternion rotation_a{0,0,0,1},rotation_b{0,0,0,1};
};
// Native world-local relationship, not a reflected portable property.
// A constraint is an independent ECS entity, never a body or scene requirement.
struct ConstraintBodies {ecs::EcsEntity a{},b{};};
using ConstraintBodies3D=ConstraintBodies; // existing 3D source name, same owning component
// compound_child is a zero-byte sparse tag. Existing Collider3D + scene
// Transform are its authored shape and local pose, existing scene::Parent
// is the exact native root-body relation. No RigidBody3D on a child.
struct PhysicsComponents {ecs::EcsComponent body,collider,velocity,load,constraint,constraint_bodies,mesh_source,compound_child;
    ecs::EcsComponent body2d,collider2d,velocity2d,load2d,sensor2d,sensor,ccd,ccd2d,constraint2d,compound_child2d,polygon2d,chain_source2d,ccd_linear_cast;
};

// ID-only mapping; the registration implementation checks its descriptor count.
inline constexpr uint32_t physics_component_count=uint32_t(sizeof(PhysicsComponents)/sizeof(ecs::EcsComponent));
// Register once per ECS scene; both dimensions share this mapping.
// A 3D/2D body requires its own collider/velocity and the scene Transform.
// The body/collider must be explicitly configured before the next fixed tick.
ecs::EcsStatus physics_register(ecs::EcsWorld *,const scene::SceneComponents &,PhysicsComponents *);
bool physics_components_valid(const ecs::EcsWorld *,const scene::SceneComponents &,const PhysicsComponents &);
bool collider_valid(const Collider3D &);
bool velocity_valid(const Velocity3D &);
bool load_valid(const Load3D &);
bool ccd_valid(const Ccd3D &);
bool constraint_valid(const Constraint3D &);
bool physics_body_valid(const RigidBody3D &,const Collider3D &);

} // namespace veingine::physics
