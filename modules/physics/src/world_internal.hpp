#pragma once
#include "veingine/physics/physics.hpp"

namespace veingine::physics {
namespace detail {
inline constexpr uint32_t none=UINT32_MAX;
struct Slot {
    ecs::EcsEntity entity{};
    RigidBody3D body{};
    Collider3D collider{};
    BodyState3D last{};
    uint32_t dense{},next_free{};
    bool seen{};
};
struct ContactHistory;
struct ConstraintState;
struct MeshColliderState;
struct CompoundState;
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
    detail::Row *rows{};
    detail::ContactHistory *contacts{};
    detail::ConstraintState *constraints{};
    detail::MeshColliderState *mesh_state{};
    detail::CompoundState *compounds{};
    uint32_t *active{},*map{};
    uint32_t map_size{},count{},free_head{};
    size_t bytes{};
    bool faulted{},busy{};
};
namespace detail {
inline PhysicsResult fault(PhysicsWorld &w,ecs::EcsEntity e={}){w.faulted=true;return {PhysicsStatus::backend_failed,e};}
bool compound_state_create(PhysicsWorld &);
void compound_state_destroy(CompoundState *);
void compound_state_stats(const PhysicsWorld &,PhysicsStats *);
PhysicsResult gather_compounds(PhysicsWorld &,uint32_t row_count);
bool compound_matches(const PhysicsWorld &,const Row &);
bool add_compound_body(PhysicsWorld &,uint32_t slot,const Row &);
void commit_compounds(PhysicsWorld &);
bool mesh_state_create(PhysicsWorld &);
void mesh_state_destroy(MeshColliderState *);
void mesh_state_stats(const PhysicsWorld &,PhysicsStats *);
PhysicsResult mesh_begin(PhysicsWorld &);
PhysicsResult gather_mesh(PhysicsWorld &,uint32_t row,ecs::EcsEntity,const Collider3D &);
PhysicsResult stage_mesh_reference(PhysicsWorld &,ecs::EcsEntity,const Collider3D &,uint32_t *record);
PhysicsResult skip_orphan_mesh(PhysicsWorld &,ecs::EcsEntity,const Collider3D &);
bool mesh_reference_matches(const PhysicsWorld &,uint32_t staged,uint32_t active);
double mesh_reference_radius(const PhysicsWorld &,uint32_t staged);
const assets::MeshData *mesh_reference_payload(const PhysicsWorld &,uint32_t staged,uint32_t *backend_slot);
PhysicsResult prepare_meshes(PhysicsWorld &);
bool mesh_matches(const PhysicsWorld &,uint32_t row,uint32_t slot);
bool add_mesh_body(PhysicsWorld &,uint32_t row,uint32_t slot,const Row &);
void commit_meshes(PhysicsWorld &,uint32_t row_count);
bool constraint_state_create(PhysicsWorld &);
void constraint_state_destroy(ConstraintState *);
void constraint_state_stats(const PhysicsWorld &,PhysicsStats *);
PhysicsResult gather_constraints(PhysicsWorld &);
PhysicsResult retire_constraints(PhysicsWorld &);
PhysicsResult sync_constraints(PhysicsWorld &);
bool contact_history_create(PhysicsWorld &);
void contact_history_destroy(ContactHistory *);
void contact_history_stats(const PhysicsWorld &,PhysicsStats *);
PhysicsResult capture_contacts(PhysicsWorld &);
uint32_t lookup(const PhysicsWorld &,ecs::EcsEntity);
void map_insert(PhysicsWorld &,uint32_t slot);
void map_remove(PhysicsWorld &,uint32_t slot);
// Sparse batch is borrowed during one owner-thread fixed step only.
struct LoadBatch {const ecs::EcsEntity *entities{};Load3D *values{};uint32_t count{};};
PhysicsResult gather_loads(PhysicsWorld &,LoadBatch *);
PhysicsResult apply_loads(PhysicsWorld &,const LoadBatch &);
void consume_loads(const LoadBatch &);
inline bool entity_less(ecs::EcsEntity a,ecs::EcsEntity b){return a.index<b.index||(a.index==b.index&&a.generation<b.generation);}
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
bool body_matches(const Slot &,const Row &);
}
} // namespace veingine::physics
