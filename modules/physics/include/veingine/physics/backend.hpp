#pragma once
#include "veingine/physics/compound.hpp"
#include "veingine/physics/components.hpp"
#include "veingine/physics/limits.hpp"
#include "veingine/physics/sensor.hpp"
#include "veingine/physics/result.hpp"
namespace veingine::assets {struct AssetServer;struct MeshData;}
namespace veingine::jobs {struct JobPool;}

namespace veingine::physics {

// Backend-default preserves normal island/sleep policy. Optional single batch
// while at least one joint is active avoids quadratic island joint scans in
// supported solvers, at the cost of different scheduling/sleep behavior.
enum class SolverPartition3D : uint8_t { backend_default,single_batch_with_constraints };
// Native one-sided CCW surfaces differ from the legacy two-sided mesh contract.
enum class TriangleSurface3D : uint8_t { two_sided,front_faces };
struct MeshColliderConfig3D {
    assets::AssetServer *server{}; // outlives PhysicsWorld; owner-thread only
    assets::AssetTypeId type{}; // native CPU MeshData, not GPU renderer payload
    uint32_t max_shapes{},max_vertices{}; // distinct (kind, asset revision, margin), points per source
    uint32_t max_triangles{}; // per triangle mesh; zero disables concave collision
    // Optional native internal-edge adjustment: both zero = raw triangles.
    // Metres, explicitly authored; no smoothing across arbitrary gaps.
    float triangle_edge_distance{},triangle_weld_distance{};
    TriangleSurface3D triangle_surface{};
};
// Explicit native-solver working-set capacities for backends that require
// them. Scratch reserves reusable bytes; the backend documents fallback
// allocation semantics. Zero-initialized preserves existing Bullet config.
struct SolverResources3D {
    uint32_t max_body_pairs{},max_contact_constraints{},scratch_bytes{};
};
// Full-shape translational CCD. Fractions of the native shape's inner
// radius; both zero disables authoring. Penetration is additionally capped by
// the native solver's ordinary penetration slop (not the Bullet metre field).
struct LinearCastConfig3D {float threshold_fraction{},max_penetration_fraction{};};
bool linear_cast_config_valid(const LinearCastConfig3D &);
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
    // Optional bounded active constraints; zero disables solver joints.
    uint32_t max_constraints{};
    float max_constraint_anchor{}; // explicit local-anchor magnitude limit (metres)
    SolverPartition3D solver_partition{};
    MeshColliderConfig3D mesh_colliders{};
    CompoundConfig3D compounds{};
    uint32_t max_overlap_pairs{}; // zero disables bounded sensor pair history
    float ccd_allowed_penetration{}; // explicit swept-sphere proxy CCD tolerance (metres)
    uint32_t max_query_hits{}; // bounded transactional overlap result scratch; zero disables
    SolverResources3D solver_resources{}; // required by physics_solver_resources capability
    LinearCastConfig3D linear_cast{};
    // Optional borrowed pool, kept alive and externally synchronized
    // throughout the world lifetime. Opt-in only on a supporting backend.
    jobs::JobPool *job_pool{};
};
struct Pose3D {scene::Vec3 translation{};scene::Quaternion rotation{};};
// Borrowed validated child descriptor during compound preparation/add only. Local pose
// is relative to the root COM. Mesh children use the same shared slot pool.
struct BackendCompoundChild3D {
    Collider3D collider{};
    Pose3D local{};
    uint32_t mesh_slot{UINT32_MAX};
    const assets::MeshData *mesh{};
};
struct BodyState3D {Pose3D pose{};Velocity3D velocity{};};
struct Ray3D {
    scene::Vec3 from{},to{};
    uint32_t group{},mask{};
    SensorRayMode sensors{};
};
// Fixed-orientation translation of actual primitive convex geometry.
// No mesh/compound cast source or implicit bounding proxy.
struct Sweep3D {
    Collider3D shape{};
    scene::Vec3 from{},to{};
    scene::Quaternion rotation{0,0,0,1};
    uint32_t group{},mask{};
    SensorRayMode sensors{};
};
// Actual fixed-pose primitive volume, using the same geometry as sweep.
struct OverlapQuery3D {
    Collider3D shape{};
    Pose3D pose{{},{0,0,0,1}};
    uint32_t group{},mask{};
    SensorRayMode sensors{};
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
// Callback capabilities match their tables; single-batch solving
// and triangle edge adjustment are create-time policies implemented internally
// by a backend, not extra callbacks.
inline constexpr uint32_t physics_rays=1u,physics_contacts=2u,physics_loads=4u,physics_constraints=8u,physics_single_batch=16u,physics_convex_mesh=32u,physics_triangle_mesh=64u,physics_triangle_edges=128u,physics_compound=256u,physics_sensors=512u,physics_sweeps=1024u,physics_ccd=2048u,physics_volume_queries=4096u;
inline constexpr uint32_t physics_capabilities_v10=physics_rays|physics_contacts|physics_loads|physics_constraints|physics_single_batch|physics_convex_mesh|physics_triangle_mesh|physics_triangle_edges|physics_compound|physics_sensors|physics_sweeps|physics_ccd|physics_volume_queries;
// ABI 11 extends PhysicsConfig with explicit solver working-set capacities.
inline constexpr uint32_t physics_solver_resources=8192u;
inline constexpr uint32_t physics_capabilities_v11=physics_capabilities_v10|physics_solver_resources;
// Some native solvers cannot implement outward rounded hull margins. This
// is a separate capability: zero-margin real hulls, not an approximation.
inline constexpr uint32_t physics_convex_mesh_zero_margin=16384u;
inline constexpr uint32_t physics_convex_mesh_any=physics_convex_mesh|physics_convex_mesh_zero_margin;
inline constexpr uint32_t physics_capabilities_v12=physics_capabilities_v11|physics_convex_mesh_zero_margin;

// ABI 13 adds explicit zero-margin front-face triangle support.
inline constexpr uint32_t physics_triangle_front_faces=32768u;
inline constexpr uint32_t physics_triangle_mesh_any=physics_triangle_mesh|physics_triangle_front_faces;
inline constexpr uint32_t triangle_mesh_capability(TriangleSurface3D surface){
    return surface==TriangleSurface3D::front_faces?physics_triangle_front_faces:surface==TriangleSurface3D::two_sided?physics_triangle_mesh:0;
}
inline constexpr uint32_t physics_capabilities_v13=physics_capabilities_v12|physics_triangle_front_faces;

// Trusted, in-process backend contract. The core assigns bounded slot indices;
// no ECS pointers or persistent IDs cross this boundary. Table is copied at
// creation; all callbacks execute serially on the physics owner thread.
// Callbacks must not throw or reenter the owner world.
// Backend failure makes that physics world unusable until recreated. A
// failing operation must leave the context destroyable, never publish ECS.
// ABI15: separate native full-shape translation, not a swept sphere proxy.
inline constexpr uint32_t physics_ccd_linear_cast=65536u;
inline constexpr uint32_t physics_capabilities_v15=physics_capabilities_v13|physics_ccd_linear_cast;
// ABI16: shared physical worker admission before native state changes.
inline constexpr uint32_t physics_shared_jobs=131072u;
inline constexpr uint32_t physics_capabilities_v16=physics_capabilities_v15|physics_shared_jobs;
inline constexpr uint32_t physics_backend_abi=16;
struct Backend3D {
    uint32_t version{},size{},capabilities{};
    void *(*create)(const PhysicsConfig &){};
    void (*destroy)(void *){};
    // A native body may be staged for batch broadphase insertion. Every
    // subsequent callback still observes its logical presence, pose and
    // identity; query, load/constraint activation and step must publish
    // pending geometry as needed. Removal/destroy may not leak staged bodies.
    bool (*add)(void *,uint32_t slot,const RigidBody3D &,const Collider3D &,const BodyState3D &,bool sensor){};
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
    // Constraint slots are independent from body slots. Core removes all
    // affected constraints before removing/replacing either referenced body.
    // A native object may be staged for batched solver insertion, but step
    // must install every pending joint before solving. Removal cancels an
    // uninstalled joint as well as retiring one already in the solver.
    // Backend destroy always releases every remaining joint before bodies.
    bool (*add_constraint)(void *,uint32_t slot,uint32_t body_a,uint32_t body_b,const Constraint3D &){};
    bool (*remove_constraint)(void *,uint32_t slot){};
    // An immutable mesh is borrowed only during this callback. The core
    // assigns a bounded shared shape slot; live bodies using that slot have
    // identical shape kind, geometry revision and margin. Backend copies/owns
    // native shape once per slot, releases it when the last referencing body goes.
    // Triangle meshes are static-only; backend must advertise the relevant kind.
    bool (*add_mesh)(void *,uint32_t body_slot,uint32_t shape_slot,const RigidBody3D &,
                            const Collider3D &,const BodyState3D &,const assets::MeshData &,bool sensor){};
    // Children in canonical generational entity order. Convex mesh child
    // references a shared mesh slot; backend acquires and releases it.
    // Primitive children have no mesh. Nested/triangle children unsupported.
    bool (*add_compound)(void *,uint32_t slot,const RigidBody3D &,const BodyState3D &,
                         const BackendCompoundChild3D *,uint32_t child_count,bool sensor){};
    // True narrow-phase sensor pairs at final committed native poses.
    bool (*overlaps)(void *,BackendOverlapVisitor,void *){};
    // Exact translated primitive convex cast; ignored_slot==UINT32_MAX means
    // no excluded native body. Target point/normal and TOI fraction.
    bool (*sweep)(void *,const Sweep3D &,uint32_t ignored_slot,BackendHit3D *){};
    // Set validated CCD proxy on a native dynamic primitive. nullptr disables.
    bool (*configure_ccd)(void *,uint32_t slot,const Ccd3D *){};
    // Each actual touching/penetrating native root emitted once, not its children.
    // False visitor return stops successfully; backend false is failure.
    bool (*query_overlap)(void *,const OverlapQuery3D &,uint32_t ignored_slot,BackendVolumeVisitor,void *){};
    // Optional pair: build a new native mesh resource before retiring old
    // bodies. The same bounded shape slot may still hold an old live shape.
    // Preparation owns transient native data independently of live bodies;
    // false rejects the authored mesh without mutating the live solver.
    // Called only for a newly staged key, once per distinct shape.
    bool (*prepare_mesh)(void *,uint32_t shape_slot,const Collider3D &,const assets::MeshData &){};
    // Called after every attempted physics step, including preflight errors.
    // Drop unused staging references; installed native shapes remain live.
    void (*discard_prepared_meshes)(void *){};
    // ABI14 optional transactional native compound plan. Token is a bounded
    // staged group index, independent of the eventual body slot. The whole
    // batch is prepared before any old body/joint is retired. The descriptor
    // and asset payloads are borrowed only during prepare.
    bool (*prepare_compound)(void *,uint32_t token,const BackendCompoundChild3D *,uint32_t child_count){};
    bool (*add_prepared_compound)(void *,uint32_t slot,uint32_t token,const RigidBody3D &,const BodyState3D &,bool sensor){};
    void (*discard_prepared_compounds)(void *){};
    bool (*configure_linear_cast)(void *,uint32_t slot,bool enabled){};
    // Admission may reject without mutating native bodies or ECS. End is
    // called once after every successfully admitted step, including errors.
    PhysicsStatus (*begin_step)(void *){};
    void (*end_step)(void *){};
};
bool physics_backend_valid(const Backend3D &);

} // namespace veingine::physics
