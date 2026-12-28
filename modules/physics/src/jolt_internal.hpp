#pragma once
#include "veingine/physics/jolt.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystem.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceMask.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterMask.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>

namespace veingine::physics::jolt_detail {
// Jolt reserves all-one bits as its invalid layer. Engine groups are
// nonzero, so zero is otherwise unused; encode the full group/mask into it.
// The only virtual callback adapter converts the native layer representation.
// No user-defined hierarchy or per-collision lookup table.
inline JPH::ObjectLayer layer(uint32_t group,uint32_t mask){
    const uint64_t packed=(uint64_t(mask)<<32)|group;
    return packed==UINT64_MAX?0:packed;
}
inline uint64_t unpack(JPH::ObjectLayer value){return value?value:UINT64_MAX;}
struct LayerPair final : JPH::ObjectLayerPairFilter {
    bool ShouldCollide(JPH::ObjectLayer a,JPH::ObjectLayer b) const override {
        const auto x=unpack(a),y=unpack(b);
        return (uint32_t(x)&uint32_t(y>>32))&&(uint32_t(y)&uint32_t(x>>32));
    }
};

inline JPH::Vec3 vec(scene::Vec3 v){return {v.x,v.y,v.z};}
inline JPH::RVec3 position(scene::Vec3 v){return {v.x,v.y,v.z};}
inline JPH::Quat rotation(scene::Quaternion q){return {q.x,q.y,q.z,q.w};}
inline scene::Vec3 engine_vec(JPH::Vec3Arg v){return {v.GetX(),v.GetY(),v.GetZ()};}
inline scene::Vec3 engine_position(JPH::RVec3Arg v){return {float(v.GetX()),float(v.GetY()),float(v.GetZ())};}
inline scene::Quaternion engine_rotation(JPH::QuatArg q){return {q.GetX(),q.GetY(),q.GetZ(),q.GetW()};}

struct JointState;
struct MeshState;
struct CompoundState;
struct SharedJobs;
struct Context {
    uint32_t capacity{};
    JPH::BodyID *slots{};
    // Native SDK reorders the insertion array when building its tree.
    // Keep only the dynamic IDs in original creation order for activation.
    JPH::BodyID *pending_bodies{},*pending_dynamic{};
    uint32_t pending_capacity{},pending_count{},pending_dynamic_capacity{},pending_dynamic_count{};
    uint32_t *sensor_slots{};
    uint32_t sensor_count{},sensor_capacity{};
    bool failed{},has_stepped{},front_face_triangles{},linear_cast_enabled{};
    JointState *joints{};
    MeshState *meshes{};
    CompoundState *compounds{};
    PhysicsLimits3D limits{};
    LayerPair pair_filter{};
    // One conservative broadphase layer: no assumption about authored
    // group bits or motion type. Narrowphase uses exact bilateral masks.
    JPH::BroadPhaseLayerInterfaceMask broad_layers{1};
    JPH::ObjectVsBroadPhaseLayerFilterMask broad_filter{broad_layers};
    JPH::JobSystem *jobs{};
    SharedJobs *shared_jobs{};
    JPH::TempAllocatorImplWithMallocFallback scratch;
    JPH::PhysicsSystem system{};
};

inline bool valid_slot(const Context &c,uint32_t slot){return slot<c.capacity&&!c.slots[slot].IsInvalid();}
inline bool body_slot(const Context &c,const JPH::Body &body,uint32_t *out){
    const auto slot=uint32_t(body.GetUserData());
    if(slot>=c.capacity||c.slots[slot]!=body.GetID())return false;
    *out=slot;return true;
}
// Use identical native shape dimensions for retained bodies and temporary queries.
// The callback chooses the lifetime: retained heap shape or embedded stack shape.
template<class F> bool primitive(const Collider3D &c,F callback){
    switch(c.shape){
    case Shape3D::box:return callback.template operator()<JPH::BoxShape>(vec(c.dimensions),c.convex_margin);
    case Shape3D::sphere:return callback.template operator()<JPH::SphereShape>(c.dimensions.x);
    case Shape3D::capsule_y:return callback.template operator()<JPH::CapsuleShape>(c.dimensions.y,c.dimensions.x);
    default:return false;
    }
}
bool raycast(void *,const Ray3D &,BackendHit3D *);
bool sweep(void *,const Sweep3D &,uint32_t,BackendHit3D *);
bool query_overlap(void *,const OverlapQuery3D &,uint32_t,BackendVolumeVisitor,void *);
bool overlaps(void *,BackendOverlapVisitor,void *);
bool add_native_body(Context &,uint32_t,const RigidBody3D &,const JPH::Shape *,const BodyState3D &,bool);
bool create_meshes(Context &,const MeshColliderConfig3D &);
void collide_mesh(const JPH::Body &,const JPH::Body &,JPH::Mat44Arg,JPH::Mat44Arg,
                  JPH::CollideShapeSettings &,JPH::CollideShapeCollector &,const JPH::ShapeFilter &);
bool triangle_input(const Collider3D &,const assets::MeshData &,uint32_t max_vertices,uint32_t max_triangles);
JPH::RefConst<JPH::Shape> make_triangle(const Context &,const assets::MeshData &);
bool wake_neighbours(Context &,uint32_t slot);
void destroy_meshes(Context &);
void release_mesh_body(Context &,uint32_t);
JPH::RefConst<JPH::Shape> pin_compound_mesh(Context &,uint32_t,const Collider3D &,const assets::MeshData &);
uint32_t mesh_prepared_count(const Context &);
void discard_meshes_after(Context &,uint32_t);
bool retain_pinned_mesh(Context &,uint32_t);
void release_mesh(Context &,uint32_t);
bool configure_linear_cast(void *,uint32_t,bool);
bool create_compounds(Context &,const CompoundConfig3D &);
void destroy_compounds(Context &);
void release_compound_body(Context &,uint32_t);
bool prepare_compound(void *,uint32_t,const BackendCompoundChild3D *,uint32_t);
bool add_prepared_compound(void *,uint32_t,uint32_t,const RigidBody3D &,const BodyState3D &,bool);
void discard_prepared_compounds(void *);
bool add_compound(void *,uint32_t,const RigidBody3D &,const BodyState3D &,const BackendCompoundChild3D *,uint32_t,bool);
bool prepare_mesh(void *,uint32_t,const Collider3D &,const assets::MeshData &);
void discard_prepared_meshes(void *);
bool add_mesh(void *,uint32_t,uint32_t,const RigidBody3D &,const Collider3D &,const BodyState3D &,const assets::MeshData &,bool);
bool flush_bodies(Context &);
bool create_jobs(Context &,jobs::JobPool *);
void destroy_jobs(Context &);
PhysicsStatus begin_step(void *);
void end_step(void *);
bool claim_step(Context &);
bool start_jobs(Context &);
void join_jobs(Context &);
bool create_joints(Context &,uint32_t);
void destroy_joints(Context &);
bool flush_joints(Context &);
JPH::CollisionGroup linked_group(const Context &,uint32_t);
bool linked_collision(const Context &,uint32_t,uint32_t);
bool add_constraint(void *,uint32_t,uint32_t,uint32_t,const Constraint3D &);
bool remove_constraint(void *,uint32_t);
} // namespace veingine::physics::jolt_detail
