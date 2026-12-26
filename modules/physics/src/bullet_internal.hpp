#pragma once
#include "veingine/physics/bullet.hpp"
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionShapes/btTriangleIndexVertexArray.h>
#include <BulletCollision/CollisionDispatch/btInternalEdgeUtility.h>
namespace veingine::physics::bullet_detail {
// Native backend state only; no ECS references.
struct BulletSlot {btCollisionShape *shape{};btRigidBody *body{};};
// Concave meshes need native compact position/index arrays for the BVH's
// whole lifetime. Convex shapes only own their optimized support points.
struct TriangleStorage {
    float *vertices{};
    int *indices{};
    btTriangleIndexVertexArray *interface{};
    btTriangleInfoMap *edge_info{};
    uint32_t triangle_count{};
};
struct BulletMesh {btCollisionShape *shape{};TriangleStorage *triangles{};uint32_t references{};};
struct NativeChild {btCollisionShape *shape{};uint32_t mesh_slot{UINT32_MAX};};
struct NativeCompound {NativeChild *children{};uint32_t count{};};
struct BulletWorld {
    btDefaultCollisionConfiguration *configuration{};
    btCollisionDispatcher *dispatcher{};
    btDbvtBroadphase *broadphase{};
    btSequentialImpulseConstraintSolver *solver{};
    btDiscreteDynamicsWorld *world{};
    uint32_t *predictive_indices{}; // only edge adjustment + CCD, bounded by body capacity
    BulletSlot *slots{};
    uint32_t capacity{};
    uint32_t sensor_count{};
    BulletMesh *meshes{};uint32_t *mesh_slots{};uint32_t mesh_capacity{};
    NativeCompound **compound_slots{};uint32_t compound_child_capacity{};
    btTypedConstraint **constraints{};
    uint32_t constraint_capacity{},constraint_count{};
    bool single_batch{},has_stepped{},destroying{},failed{},volume_queries{};
    float edge_distance{},weld_distance{},min_extent{};
};
inline btVector3 vector(scene::Vec3 v){return {v.x,v.y,v.z};}
inline scene::Vec3 vector(const btVector3 &v){return {float(v.x()),float(v.y()),float(v.z())};}
inline btTransform transform(const Pose3D &p){return btTransform(btQuaternion(p.rotation.x,p.rotation.y,p.rotation.z,p.rotation.w),vector(p.translation));}
bool raycast(void *,const Ray3D &,BackendHit3D *);
bool sweep(void *,const Sweep3D &,uint32_t,BackendHit3D *);
bool query_overlap(void *,const OverlapQuery3D &,uint32_t,BackendVolumeVisitor,void *);
bool native_touching(btCollisionWorld &,btCollisionObject &,btCollisionObject &,bool *);
}
