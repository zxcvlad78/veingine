#pragma once
#include "veingine/physics/physics.hpp"
#include "body_cache.hpp"
#include "ecs_access.hpp"
#include "pair_history.hpp"

namespace veingine::physics {
namespace detail {
enum class CcdMode : uint8_t {discrete,swept_sphere,linear_cast};
struct Slot {
    ecs::EcsEntity entity{};
    RigidBody3D body{};
    Collider3D collider{};
    BodyState3D last{};
    uint32_t dense{},next_free{};
    bool seen{},sensor{};CcdMode ccd{};
};
template<class P>struct JointState;
using ConstraintState=JointState<Constraint3D>;
struct MeshColliderState;
struct CompoundChild3D;
template<class Child,class Native>struct CompoundCache;
using CompoundState=CompoundCache<CompoundChild3D,BackendCompoundChild3D>;
struct Row {
    ecs::EcsEntity entity{};
    const RigidBody3D *body{};
    const Collider3D *collider{};
    scene::Transform *transform{};
    Velocity3D *velocity{};
    BodyState3D state{}; // bounded input snapshot, then validated result
    uint32_t slot{none};
};
}
struct PhysicsWorld {
    ecs::EcsWorld *ecs{};
    scene::SceneComponents scene{};
    PhysicsComponents ids{};
    PhysicsConfig config{};
    Backend3D backend{};
    void *context{};
    detail::Slot *slots{};
    PhysicsVolumeHit *query_hits{};
    detail::Row *rows{};
    detail::ContactHistory *contacts{},*overlaps{};
    detail::ConstraintState *constraints{};
    detail::MeshColliderState *mesh_state{};
    detail::CompoundState *compounds{};
    uint32_t *active{},*map{};
    uint32_t map_size{},count{},free_head{},sensors{},ccd_bodies{};
    size_t bytes{};
    bool faulted{},busy{},direct_map{};
};
namespace detail {
inline PhysicsResult fault(PhysicsWorld &w,ecs::EcsEntity e={}){w.faulted=true;return {PhysicsStatus::backend_failed,e};}
bool compound_state_create(PhysicsWorld &);
void compound_state_destroy(CompoundState *);
void compound_state_stats(const PhysicsWorld &,PhysicsStats *);
PhysicsResult gather_compounds(PhysicsWorld &,uint32_t row_count);
bool compound_matches(const PhysicsWorld &,const Row &);
PhysicsResult prepare_compound_body(PhysicsWorld &,const Row &);
bool add_compound_body(PhysicsWorld &,uint32_t slot,const Row &,bool sensor);
void commit_compounds(PhysicsWorld &);
bool mesh_state_create(PhysicsWorld &);
void mesh_state_destroy(MeshColliderState *);
void mesh_state_stats(const PhysicsWorld &,PhysicsStats *);
// Borrow the staging row array for the exclusive fixed step. Null means
// mesh support is disabled. Only actual mesh shapes enter the loader path.
PhysicsResult mesh_begin(PhysicsWorld &,uint32_t **rows);
PhysicsResult stage_mesh_reference(PhysicsWorld &,ecs::EcsEntity,const Collider3D &,uint32_t *record);
PhysicsResult skip_orphan_mesh(PhysicsWorld &,ecs::EcsEntity,const Collider3D &);
bool mesh_reference_matches(const PhysicsWorld &,uint32_t staged,uint32_t active);
double mesh_reference_radius(const PhysicsWorld &,uint32_t staged);
const assets::MeshData *mesh_reference_payload(const PhysicsWorld &,uint32_t staged,uint32_t *backend_slot);
PhysicsResult prepare_meshes(PhysicsWorld &);
bool mesh_matches(const PhysicsWorld &,uint32_t row,uint32_t slot);
bool add_mesh_body(PhysicsWorld &,uint32_t row,uint32_t slot,const Row &,bool sensor);
void commit_meshes(PhysicsWorld &,uint32_t row_count);
bool constraint_state_create(PhysicsWorld &);
void constraint_state_destroy(ConstraintState *);
void constraint_state_stats(const PhysicsWorld &,PhysicsStats *);
PhysicsResult gather_constraints(PhysicsWorld &);
PhysicsResult retire_constraints(PhysicsWorld &);
PhysicsResult sync_constraints(PhysicsWorld &);
bool contact_history_create(PhysicsWorld &);
void contact_history_stats(const PhysicsWorld &,PhysicsStats *);
PhysicsResult capture_pairs(PhysicsWorld &);
struct CcdBatch {const ecs::EcsEntity *entities{};const Ccd3D *values{};uint32_t count{};TagBatch linear{};};
PhysicsResult gather_ccd(PhysicsWorld &,CcdBatch *);
PhysicsResult apply_ccd(PhysicsWorld &,const CcdBatch &);
PhysicsResult disable_removed_ccd(PhysicsWorld &,uint32_t);
uint32_t lookup(const PhysicsWorld &,ecs::EcsEntity);
// Sparse batch is borrowed during one owner-thread fixed step only.
using LoadBatch=DenseLoadBatch<Load3D>;
PhysicsResult gather_loads(PhysicsWorld &,LoadBatch *);
PhysicsResult apply_loads(PhysicsWorld &,const LoadBatch &);
bool same(scene::Vec3,scene::Vec3);
bool same(scene::Quaternion,scene::Quaternion);
bool config_valid(const PhysicsConfig &);
bool collider_within(const PhysicsConfig &,const Collider3D &);
bool body_within(const PhysicsConfig &,const RigidBody3D &,const Collider3D &);
bool state_within(const PhysicsConfig &,const BodyState3D &);
bool point_within(const PhysicsConfig &,scene::Vec3);
bool normalize(Pose3D *);
bool finite(scene::Vec3);
bool finite(Velocity3D);
bool zero(Velocity3D);
bool state_matches(const Slot &,const Row &);
bool same_collider(const Collider3D &,const Collider3D &);
bool body_matches(const Slot &,const RigidBody3D &,const Collider3D &);
}
} // namespace veingine::physics
