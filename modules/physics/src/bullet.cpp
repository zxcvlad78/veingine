#include "veingine/physics/bullet.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <btBulletDynamicsCommon.h>
#include <LinearMath/btAabbUtil2.h>
#include <BulletCollision/CollisionDispatch/btSimulationIslandManager.h>
#include <BulletCollision/CollisionShapes/btBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btTriangleIndexVertexArray.h>
#include <BulletCollision/CollisionDispatch/btInternalEdgeUtility.h>
#include <BulletCollision/CollisionShapes/btTriangleShape.h>
#include <float.h>
#include <limits.h>
#include <stdlib.h>
#include <math.h>

namespace veingine::physics {
namespace {
// All third-party objects and allocator behavior are confined to this file.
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
void destroy_mesh(BulletMesh &mesh){
    delete mesh.shape; // BVH references the interface and arrays
    if(mesh.triangles){
        delete mesh.triangles->edge_info;delete mesh.triangles->interface;
        free(mesh.triangles->indices);free(mesh.triangles->vertices);free(mesh.triangles);
    }
    mesh={};
}
struct NativeWorld;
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
    bool single_batch{},has_stepped{},destroying{},failed{};
    float edge_distance{},weld_distance{},min_extent{};
};
btVector3 vector(scene::Vec3 v){return {v.x,v.y,v.z};}
scene::Vec3 vector(const btVector3 &v){return {float(v.x()),float(v.y()),float(v.z())};}
btTransform transform(const Pose3D &p){return btTransform(btQuaternion(p.rotation.x,p.rotation.y,p.rotation.z,p.rotation.w),vector(p.translation));}
Pose3D pose(const btTransform &t){
    const auto q=t.getRotation();return {vector(t.getOrigin()),{float(q.x()),float(q.y()),float(q.z()),float(q.w())}};
}
// Bullet's interface requires this small in-process callback adapter;
// no engine state/ownership or per-body allocations live in it.
struct WakeOverlap : btBroadphaseAabbCallback {
    const btRigidBody *body{};
    const btBroadphaseProxy *source{};
    bool process(const btBroadphaseProxy *proxy) override {
        if(proxy==source||!(proxy->m_collisionFilterGroup&source->m_collisionFilterMask)||
           !(source->m_collisionFilterGroup&proxy->m_collisionFilterMask))return true;
        auto *other=btRigidBody::upcast(static_cast<btCollisionObject *>(proxy->m_clientObject));
        if(other&&other->hasContactResponse()&&!other->isStaticOrKinematicObject()&&other->getActivationState()==ISLAND_SLEEPING&&
           body->checkCollideWith(other)&&other->checkCollideWith(body))other->activate(true);
        return true;
    }
};
bool wake_neighbours(BulletWorld &w,const btRigidBody &body){
    // Removing support or inserting/moving geometry changes contact
    // eligibility while Bullet may leave nearby dynamic bodies asleep.
    // Query only the edited object's broadphase bounds; conservatively
    // wake sleeping, filter-compatible dynamic candidates, not all bodies.
    // No query on initial population, unchanged ticks or world destruction.
    if(!body.hasContactResponse()||!w.has_stepped||w.destroying||!w.world||!w.world->getNonStaticRigidBodies().size())return true;
    const auto *proxy=body.getBroadphaseHandle();if(!proxy)return true;
    WakeOverlap callback;callback.body=&body;callback.source=proxy;
    try{w.broadphase->aabbTest(proxy->m_aabbMin,proxy->m_aabbMax,callback);return true;}
    catch(...){w.failed=true;return false;}
}
void release_mesh(BulletWorld &w,uint32_t slot){
    auto &mesh=w.meshes[slot];if(!--mesh.references)destroy_mesh(mesh);
}
void release_compound(BulletWorld &w,uint32_t slot){
    auto *compound=w.compound_slots[slot];
    // btCompoundShape borrows each child shape. Destroy it before both its
    // owned primitives and shared native convex asset references.
    delete w.slots[slot].shape;w.slots[slot].shape=nullptr;
    for(uint32_t i=0;i<compound->count;++i){
        const auto &child=compound->children[i];
        if(child.mesh_slot!=UINT32_MAX)release_mesh(w,child.mesh_slot);else delete child.shape;
    }
    free(compound->children);free(compound);w.compound_slots[slot]=nullptr;
}
// Only solve solid pairs. The exact sensor query runs after integration,
// so creating a second pre-integration manifold would be wasted work.
// World-local native callback; no collision policy on another Bullet world.
void sensor_near(btBroadphasePair &pair,btCollisionDispatcher &dispatcher,const btDispatcherInfo &info){
    const auto *a=static_cast<const btCollisionObject *>(pair.m_pProxy0->m_clientObject);
    const auto *b=static_cast<const btCollisionObject *>(pair.m_pProxy1->m_clientObject);
    if(a->hasContactResponse()&&b->hasContactResponse())btCollisionDispatcher::defaultNearCallback(pair,dispatcher,info);
}
bool add_sensor(BulletWorld &w,btRigidBody &body){
    if(w.sensor_count>=w.capacity)return false;
    if(!w.sensor_count)w.dispatcher->setNearCallback(sensor_near);
    body.setCollisionFlags(body.getCollisionFlags()|btCollisionObject::CF_NO_CONTACT_RESPONSE);
    ++w.sensor_count;return true;
}
void remove_sensor(BulletWorld &w,const btRigidBody &body){
    if(body.hasContactResponse())return;
    if(!w.sensor_count){w.failed=true;return;}
    if(!--w.sensor_count)w.dispatcher->setNearCallback(btCollisionDispatcher::defaultNearCallback);
}
void remove(void *opaque,uint32_t i){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.capacity||!w.slots)return;
    auto &s=w.slots[i];
    if(s.body){remove_sensor(w,*s.body);if(s.body->isInWorld()){wake_neighbours(w,*s.body);w.world->removeRigidBody(s.body);}delete s.body;}
    if(w.mesh_slots&&w.mesh_slots[i]){
        const uint32_t slot=w.mesh_slots[i]-1;w.mesh_slots[i]=0;release_mesh(w,slot);
    }else if(w.compound_slots&&w.compound_slots[i])release_compound(w,i);
    else delete s.shape;
    s={};
}
bool linked_collision(const btRigidBody &a,const btRigidBody &b){return a.checkCollideWith(&b)&&b.checkCollideWith(&a);}
void refresh_linked_collision(BulletWorld &w,btRigidBody &a,btRigidBody &b,bool previous){
    if(previous==linked_collision(a,b)||!a.getBroadphaseHandle()||!b.getBroadphaseHandle())return;
    // Bullet retains cached manifold algorithms for existing broadphase pairs
    // when a constraint changes checkCollideWith. Invalidate only the affected
    // pair so obsolete contact/impulse rows cannot survive the policy change.
    auto *cache=w.broadphase->getOverlappingPairCache();
    auto *pair=cache->findPair(a.getBroadphaseHandle(),b.getBroadphaseHandle());
    if(pair)cache->cleanOverlappingPair(*pair,w.dispatcher);
}
bool remove_constraint(void *opaque,uint32_t i){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.constraint_capacity||!w.constraints||!w.constraints[i]||!w.world)return false;
    auto *joint=w.constraints[i];auto &a=joint->getRigidBodyA();auto &b=joint->getRigidBodyB();
    const bool previous=linked_collision(a,b);w.world->removeConstraint(joint);refresh_linked_collision(w,a,b,previous);
    // Removing support must wake any sleeping dynamic endpoint; this is not
    // an artificial impulse and does not change velocities directly.
    if(!a.isStaticOrKinematicObject())a.activate(true);
    if(!b.isStaticOrKinematicObject())b.activate(true);
    delete joint;w.constraints[i]=nullptr;--w.constraint_count;return true;
}
void release_predictive(BulletWorld &w);
void destroy(void *opaque){
    auto *w=static_cast<BulletWorld *>(opaque);if(!w)return;w->destroying=true;
    // Joint objects reference actual btRigidBody instances, release first even
    // when the core faulted halfway through synchronization.
    release_predictive(*w);
    if(w->constraints)for(uint32_t i=0;i<w->constraint_capacity;++i)if(w->constraints[i])remove_constraint(w,i);
    if(w->slots)for(uint32_t i=0;i<w->capacity;++i)remove(w,i);
    delete w->world;delete w->solver;delete w->broadphase;delete w->dispatcher;delete w->configuration;
    free(w->predictive_indices);free(w->compound_slots);free(w->mesh_slots);free(w->meshes);free(w->constraints);free(w->slots);free(w);
}
// A sphere touching a welded planar seam has an exact support point,
// independent of which constituent triangle supplied Bullet's edge normal.
// Confirm the projection is on a real coplanar triangle (including a BVH
// neighbour), so this cannot bridge an open boundary or a concave gap.
bool contains_on_plane(const btVector3 &p,const btVector3 &n,const btVector3 *v,btScalar tolerance){
    const auto e0=v[1]-v[0],e1=v[2]-v[1],e2=v[0]-v[2];
    const auto face=e0.cross(v[2]-v[0]).normalized();
    if(btFabs(face.dot(n))<btScalar(1)-SIMD_EPSILON*8||btFabs((p-v[0]).dot(n))>tolerance)return false;
    return e0.cross(p-v[0]).dot(face)>=-tolerance*e0.length()&&
           e1.cross(p-v[1]).dot(face)>=-tolerance*e1.length()&&
           e2.cross(p-v[2]).dot(face)>=-tolerance*e2.length();
}
struct SurfaceQuery : btTriangleCallback {
    btVector3 point,normal;
    btScalar tolerance{};
    bool hit{};
    void processTriangle(btVector3 *vertices,int,int) override {
        if(!hit)hit=contains_on_plane(point,normal,vertices,tolerance);
    }
};
bool exact_sphere_support(const btCollisionObject &mesh,const btCollisionObject &other,const btTriangleShape &tri,
                          const btVector3 &normal,btScalar breaking,btManifoldPoint *point){
    const auto &transform=mesh.getWorldTransform();
    const auto local_normal=transform.getBasis().transpose()*normal;
    btVector3 plane;tri.calcNormal(plane);
    // Only the planar case is analytic. Keep the native internal-edge
    // adjustment for genuine nonplanar creases.
    if(btFabs(local_normal.dot(plane))<btScalar(1)-SIMD_EPSILON*8)return false;
    if(local_normal.dot(plane)<0)plane=-plane;
    const auto exact_normal=transform.getBasis()*plane;
    const auto center=transform.invXform(other.getWorldTransform().getOrigin());
    const auto &v0=tri.getVertexPtr(0);
    const btScalar height=(center-v0).dot(plane);
    if(height<0)return false; // never flip to an unsupported side
    const auto projection=center-plane*height;
    const btScalar scale=btMax(btScalar(1),btMax(projection.length(),v0.length()));
    const btScalar tolerance=scale*SIMD_EPSILON*8;
    const btVector3 vertices[]{v0,tri.getVertexPtr(1),tri.getVertexPtr(2)};
    if(!contains_on_plane(projection,plane,vertices,tolerance)){
        SurfaceQuery query;query.point=projection;query.normal=plane;query.tolerance=tolerance;
        const btVector3 delta(tolerance,tolerance,tolerance);
        static_cast<const btBvhTriangleMeshShape *>(mesh.getCollisionShape())->processAllTriangles(&query,projection-delta,projection+delta);
        if(!query.hit)return false;
    }
    const auto radius=static_cast<const btSphereShape *>(other.getCollisionShape())->getRadius();
    // Bullet 3.24 SphereTriangleDetector uses its intrinsic sphere radius
    // and the actual triangle plane (not the triangle's convex margin).
    const auto depth=height-radius;if(depth>breaking)return false;
    // Recompute the actual two support points and signed separation, rather
    // than applying a vertical impulse at a sphere's earlier side contact.
    point->m_normalWorldOnB=exact_normal;
    point->m_positionWorldOnA=other.getWorldTransform().getOrigin()-exact_normal*radius;
    point->m_positionWorldOnB=transform*projection;
    point->m_localPointA=other.getWorldTransform().invXform(point->m_positionWorldOnA);
    point->m_localPointB=transform.invXform(point->m_positionWorldOnB);
    point->setDistance(depth);
    return true;
}
void adjust_triangle_contacts(BulletWorld &w,uint32_t predictive_count){
    // Bullet generates edge adjacency once per actual native mesh. Apply its
    // utility only to this world's real manifolds after collision detection
    // and before solving. No process-global gContactAddedCallback.
    const int count=w.dispatcher->getNumManifolds();uint32_t predictive=0;
    for(int i=0;i<count;++i){
        // CCD predictive manifolds do not contain actual triangle indices.
        // Merge exact sorted dispatcher indices, never guess from point flags.
        if(predictive<predictive_count&&w.predictive_indices[predictive]==uint32_t(i)){++predictive;continue;}
        auto *manifold=w.dispatcher->getManifoldByIndexInternal(i);
        const auto *a=manifold->getBody0(),*b=manifold->getBody1();
        const bool mesh_a=a->getCollisionShape()->getShapeType()==TRIANGLE_MESH_SHAPE_PROXYTYPE;
        const bool mesh_b=b->getCollisionShape()->getShapeType()==TRIANGLE_MESH_SHAPE_PROXYTYPE;
        if(mesh_a==mesh_b||!a->hasContactResponse()||!b->hasContactResponse())continue;
        const auto *mesh=mesh_a?a:b,*other=mesh_a?b:a;
        if(!other->isActive())continue;
        const bool sphere=other->getCollisionShape()->getShapeType()==SPHERE_SHAPE_PROXYTYPE;
        const int slot=mesh->getUserIndex();
        if(slot<0||uint32_t(slot)>=w.capacity||!w.mesh_slots[slot]){w.failed=true;return;}
        const auto *storage=w.meshes[w.mesh_slots[slot]-1].triangles;
        if(!storage||!storage->edge_info){w.failed=true;return;}
        struct PlaneContact {btVector3 normal,origin;bool adjusted{};};
        PlaneContact planes[MANIFOLD_CACHE_SIZE]{};
        const int rows=manifold->getNumContacts();
        if(rows<0||rows>MANIFOLD_CACHE_SIZE){w.failed=true;return;}
        for(int j=0;j<rows;++j){
            auto &cp=manifold->getContactPoint(j);
            const int part=mesh_a?cp.m_partId0:cp.m_partId1,triangle=mesh_a?cp.m_index0:cp.m_index1;
            if(part!=0||triangle<0||uint32_t(triangle)>=storage->triangle_count){w.failed=true;return;}
            const auto *idx=storage->indices+size_t(triangle)*3;
            const auto *v0=storage->vertices+size_t(idx[0])*3,*v1=storage->vertices+size_t(idx[1])*3,*v2=storage->vertices+size_t(idx[2])*3;
            btTriangleShape tri(btVector3(v0[0],v0[1],v0[2]),btVector3(v1[0],v1[1],v1[2]),btVector3(v2[0],v2[1],v2[2]));
            tri.setMargin(mesh->getCollisionShape()->getMargin());
            tri.calcNormal(planes[j].normal);planes[j].origin=tri.getVertexPtr(0);
            const btCollisionObjectWrapper triangle_wrap(nullptr,&tri,mesh,mesh->getWorldTransform(),part,triangle);
            const btCollisionObjectWrapper other_wrap(nullptr,other->getCollisionShape(),other,other->getWorldTransform(),-1,-1);
            // The utility expects the triangle to be manifold B. Reorient
            // the temporary contact only when the native manifold is reversed.
            btManifoldPoint adjusted=cp;
            if(mesh_a){
                adjusted.m_normalWorldOnB=-cp.m_normalWorldOnB;
                adjusted.m_localPointB=cp.m_localPointA;adjusted.m_localPointA=cp.m_localPointB;
                adjusted.m_positionWorldOnB=cp.m_positionWorldOnA;
                adjusted.m_positionWorldOnA=cp.m_positionWorldOnB;
            }
            btAdjustInternalEdgeContacts(adjusted,&triangle_wrap,&other_wrap,part,triangle);
            auto normal=mesh_a?-adjusted.m_normalWorldOnB:adjusted.m_normalWorldOnB;
            if(normal==cp.m_normalWorldOnB)continue;
            bool exact=false;
            if(sphere){
                const auto local=mesh->getWorldTransform().getBasis().transpose()*adjusted.m_normalWorldOnB;
                if(btFabs(local.dot(planes[j].normal))>=btScalar(1)-SIMD_EPSILON*8){
                    exact=exact_sphere_support(*mesh,*other,tri,adjusted.m_normalWorldOnB,manifold->getContactBreakingThreshold(),&adjusted);
                    if(!exact)continue; // real boundary: preserve original edge contact
                    normal=mesh_a?-adjusted.m_normalWorldOnB:adjusted.m_normalWorldOnB;
                }
            }
            planes[j].adjusted=true;
            if(!isfinite(float(normal.x()))||!isfinite(float(normal.y()))||!isfinite(float(normal.z()))){w.failed=true;return;}
            // A changed normal makes cached friction directions stale. Keep
            // only the previous normal impulse projected onto the new normal.
            cp.m_appliedImpulse*=btMax(btScalar(0),cp.m_normalWorldOnB.dot(normal));
            cp.m_normalWorldOnB=normal;
            if(mesh_a){
                cp.m_localPointA=adjusted.m_localPointB;cp.m_positionWorldOnA=adjusted.m_positionWorldOnB;
                if(exact){cp.m_localPointB=adjusted.m_localPointA;cp.m_positionWorldOnB=adjusted.m_positionWorldOnA;}
            }else{
                cp.m_localPointB=adjusted.m_localPointB;cp.m_positionWorldOnB=adjusted.m_positionWorldOnB;
                if(exact){cp.m_localPointA=adjusted.m_localPointA;cp.m_positionWorldOnA=adjusted.m_positionWorldOnA;}
            }
            if(exact)cp.setDistance(adjusted.getDistance());
            cp.m_appliedImpulseLateral1=cp.m_appliedImpulseLateral2=0;
            cp.m_contactPointFlags&=~BT_CONTACT_FLAG_LATERAL_FRICTION_INITIALIZED;
            btPlaneSpace1(normal,cp.m_lateralFrictionDir1,cp.m_lateralFrictionDir2);
        }
        // An internal edge can generate an additional diagonal contact on
        // the convex's side while another triangle already reports its true
        // deeper face contact. Keeping both after normal correction creates
        // a spurious torque/friction couple. Retain the real face contact,
        // and discard only corrected rows on the same coplanar surface.
        // Sharp creases and isolated contacts are not discarded.
        uint32_t drop=0;
        for(int j=0;j<rows;++j){
            if(!planes[j].adjusted)continue;
            const auto &cp=manifold->getContactPoint(j);
            const auto local_normal=mesh->getWorldTransform().getBasis().transpose()*(mesh_a?-cp.m_normalWorldOnB:cp.m_normalWorldOnB);
            if(btFabs(local_normal.dot(planes[j].normal))<btScalar(1)-SIMD_EPSILON*8)continue;
            for(int k=0;k<rows;++k){
                if(planes[k].adjusted)continue;
                const auto &other_point=manifold->getContactPoint(k);
                if(other_point.getDistance()>cp.getDistance()+SIMD_EPSILON*8||btFabs(planes[j].normal.dot(planes[k].normal))<btScalar(1)-SIMD_EPSILON*8||
                   cp.m_normalWorldOnB.dot(other_point.m_normalWorldOnB)<btScalar(1)-SIMD_EPSILON*8)continue;
                const auto delta=planes[k].origin-planes[j].origin;
                const btScalar scale=btMax(btScalar(1),btMax(planes[k].origin.length(),planes[j].origin.length()));
                if(btFabs(planes[j].normal.dot(delta))>SIMD_EPSILON*scale*8)continue;
                drop|=uint32_t(1)<<j;break;
            }
        }
        // A sphere has only one support point along a plane normal.
        // Fine tessellation can now yield several numerically identical
        // true contact rows. Merge only coincident points on both bodies
        // with the same normal/depth, retaining the deepest stable row.
        if(sphere)for(int j=0;j<rows;++j){
            if(drop&(uint32_t(1)<<j))continue;
            const auto &cp=manifold->getContactPoint(j);
            for(int k=j+1;k<rows;++k){
                if(drop&(uint32_t(1)<<k))continue;
                const auto &q=manifold->getContactPoint(k);
                if(cp.m_normalWorldOnB.dot(q.m_normalWorldOnB)<btScalar(1)-SIMD_EPSILON*8)continue;
                const btScalar scale=btMax(btScalar(1),btMax(cp.m_positionWorldOnA.length(),cp.m_positionWorldOnB.length()));
                const btScalar tolerance=scale*SIMD_EPSILON*8;
                if(btFabs(cp.getDistance()-q.getDistance())>tolerance||
                   (cp.m_positionWorldOnA-q.m_positionWorldOnA).length2()>tolerance*tolerance||
                   (cp.m_positionWorldOnB-q.m_positionWorldOnB).length2()>tolerance*tolerance)continue;
                if(q.getDistance()<cp.getDistance()){drop|=uint32_t(1)<<j;break;}
                drop|=uint32_t(1)<<k;
            }
        }
        for(int j=rows-1;j>=0;--j)if(drop&(uint32_t(1)<<j))manifold->removeContactPoint(j);
    }
}
// External Bullet virtual hook only. Actual simulation, manifold generation,
// broadphase and solver remain Bullet; the owning engine stays procedural.
struct NativeWorld final : btDiscreteDynamicsWorld {
    BulletWorld *owner;
    explicit NativeWorld(BulletWorld &w):btDiscreteDynamicsWorld(w.dispatcher,w.broadphase,w.solver,w.configuration),owner(&w){}
    void finish_predictive(){
        // Bullet normally releases these at the next predictive solve.
        // They are not actual touching manifold rows and may reference a
        // body retired before that next solve. Release after completed solve.
        if(m_predictiveManifolds.size())releasePredictiveContacts();
    }
    void performDiscreteCollisionDetection() override {
        btDiscreteDynamicsWorld::performDiscreteCollisionDetection();
        if(!owner->edge_distance)return;
        const int n=m_predictiveManifolds.size();
        if(n<0||uint32_t(n)>owner->capacity||(n&&!owner->predictive_indices)){owner->failed=true;return;}
        for(int i=0;i<n;++i){
            const auto *m=m_predictiveManifolds[i];const int index=m->m_index1a;
            if(index<0||index>=owner->dispatcher->getNumManifolds()||owner->dispatcher->getManifoldByIndexInternal(index)!=m){
                owner->failed=true;return;
            }
            owner->predictive_indices[i]=uint32_t(index);
        }
        if(n>1)algorithm::heap_sort(owner->predictive_indices,uint32_t(n),[](uint32_t a,uint32_t b){return a<b;});
        adjust_triangle_contacts(*owner,uint32_t(n));
    }
};
void release_predictive(BulletWorld &w){if(w.world)static_cast<NativeWorld *>(w.world)->finish_predictive();}
void *create(const PhysicsConfig &config){
    // The compressed BVH leaf encodes subpart + triangle index in a
    // signed 32-bit integer (one subpart here). Fail at world creation rather
    // than overflow a native leaf after the ECS preflight.
    static_assert(sizeof(int)*CHAR_BIT==32);
    constexpr uint32_t triangle_limit=uint32_t(1)<<(31-MAX_NUM_PARTS_IN_BITS);
    if(config.mesh_colliders.max_triangles>triangle_limit)return nullptr;
    auto *w=static_cast<BulletWorld *>(calloc(1,sizeof(BulletWorld)));if(!w)return nullptr;
    *w={};w->capacity=config.max_bodies;w->constraint_capacity=config.max_constraints;
    w->single_batch=config.solver_partition==SolverPartition3D::single_batch_with_constraints;
    w->edge_distance=config.mesh_colliders.triangle_edge_distance;w->weld_distance=config.mesh_colliders.triangle_weld_distance;w->min_extent=config.limits.min_extent;
    if(!w->capacity||w->capacity>SIZE_MAX/sizeof(BulletSlot)){destroy(w);return nullptr;}
    w->slots=static_cast<BulletSlot *>(calloc(w->capacity,sizeof(BulletSlot)));
    if(!w->slots){destroy(w);return nullptr;}
    w->mesh_capacity=config.mesh_colliders.max_shapes;
    if(w->mesh_capacity){
        if(w->mesh_capacity>SIZE_MAX/sizeof(BulletMesh)){destroy(w);return nullptr;}
        w->meshes=static_cast<BulletMesh *>(calloc(w->mesh_capacity,sizeof(BulletMesh)));
        w->mesh_slots=static_cast<uint32_t *>(calloc(w->capacity,sizeof(uint32_t)));
        if(!w->meshes||!w->mesh_slots){destroy(w);return nullptr;}
    }
    w->compound_child_capacity=config.compounds.max_children_per_body;
    if(config.compounds.max_compounds){
        if(w->capacity>SIZE_MAX/sizeof(NativeCompound *)){destroy(w);return nullptr;}
        w->compound_slots=static_cast<NativeCompound **>(calloc(w->capacity,sizeof(NativeCompound *)));
        if(!w->compound_slots){destroy(w);return nullptr;}
    }
    if(w->constraint_capacity){
        if(w->constraint_capacity>SIZE_MAX/sizeof(btTypedConstraint *)){destroy(w);return nullptr;}
        w->constraints=static_cast<btTypedConstraint **>(calloc(w->constraint_capacity,sizeof(btTypedConstraint *)));
        if(!w->constraints){destroy(w);return nullptr;}
    }
    try {
        w->configuration=new btDefaultCollisionConfiguration();
        w->dispatcher=new btCollisionDispatcher(w->configuration);
        w->broadphase=new btDbvtBroadphase();
        w->broadphase->m_deferedcollide=false; // immediate pair insertion at final-pose proxy updates
        w->solver=new btSequentialImpulseConstraintSolver();
        w->world=new NativeWorld(*w);
        w->world->getDispatchInfo().m_allowedCcdPenetration=config.ccd_allowed_penetration;
        w->world->setGravity(vector(config.gravity));
        w->world->getSolverInfo().m_numIterations=int(config.solver_iterations);
    } catch(...) {destroy(w);return nullptr;}
    return w;
}
bool add_body(BulletWorld &w,uint32_t i,const RigidBody3D &b,const BodyState3D &state,bool sensor){
    auto &s=w.slots[i];
    const btScalar mass=b.motion==Motion3D::dynamic_body?b.mass:0;
    btVector3 inertia(0,0,0);if(mass>0)s.shape->calculateLocalInertia(mass,inertia);
    btRigidBody::btRigidBodyConstructionInfo info(mass,nullptr,s.shape,inertia);
    info.m_startWorldTransform=transform(state.pose);info.m_friction=b.friction;info.m_restitution=b.restitution;info.m_linearDamping=b.linear_damping;info.m_angularDamping=b.angular_damping;
    s.body=new btRigidBody(info);
    if(b.motion==Motion3D::kinematic_body){
        s.body->setCollisionFlags((s.body->getCollisionFlags()&~btCollisionObject::CF_STATIC_OBJECT)|btCollisionObject::CF_KINEMATIC_OBJECT);
        s.body->setActivationState(DISABLE_DEACTIVATION);
    }
    // Stable caller-assigned bounded slot: no ECS pointer inside Bullet.
    s.body->setUserIndex(int(i));
    if(sensor&&!add_sensor(w,*s.body))return false;
    if(mass>0){s.body->setLinearVelocity(vector(state.velocity.linear));s.body->setAngularVelocity(vector(state.velocity.angular));}
    w.world->addRigidBody(s.body,int(b.group),int(b.mask));
    return wake_neighbours(w,*s.body);
}
btCollisionShape *primitive_shape(const Collider3D &c){
    switch(c.shape){
    case Shape3D::box:{
        auto *shape=new btBoxShape(vector(c.dimensions));shape->setMargin(c.convex_margin);return shape;
    }
    case Shape3D::sphere:return new btSphereShape(c.dimensions.x);
    case Shape3D::capsule_y:return new btCapsuleShape(c.dimensions.x,2*c.dimensions.y);
    default:return nullptr;
    }
}
bool add(void *opaque,uint32_t i,const RigidBody3D &b,const Collider3D &c,const BodyState3D &state,bool sensor){
    auto &w=*static_cast<BulletWorld *>(opaque);if(i>=w.capacity||w.slots[i].body||w.slots[i].shape||!physics_body_valid(b,c))return false;
    auto &s=w.slots[i];
    try {
        s.shape=primitive_shape(c);if(!s.shape)return false;
        return add_body(w,i,b,state,sensor);
    }catch(...){remove(&w,i);return false;}
}
bool build_convex(BulletMesh &native,const Collider3D &c,const assets::MeshData &mesh){
    auto *shape=new btConvexHullShape();
    try {
        for(uint32_t j=0;j<mesh.count;++j){
            const auto *p=assets::mesh_vertex(mesh,j).position;
            shape->addPoint(btVector3(p[0],p[1],p[2]),false);
        }
        shape->optimizeConvexHull();
        if(shape->getNumPoints()<4){delete shape;return false;}
        shape->setMargin(c.convex_margin);
        shape->recalcLocalAabb();
    }catch(...){delete shape;throw;}
    native.shape=shape;return true;
}
bool build_triangles(const BulletWorld &w,BulletMesh &native,const Collider3D &c,const assets::MeshData &mesh){
    const uint32_t indices=mesh.index_count?mesh.index_count:mesh.count;
    if(uint64_t(mesh.count)*3*sizeof(float)>SIZE_MAX||uint64_t(indices)*sizeof(int)>SIZE_MAX)return false;
    auto *storage=static_cast<TriangleStorage *>(calloc(1,sizeof(TriangleStorage)));if(!storage)return false;
    native.triangles=storage;storage->triangle_count=indices/3;
    storage->vertices=static_cast<float *>(malloc(size_t(mesh.count)*3*sizeof(float)));
    storage->indices=static_cast<int *>(malloc(size_t(indices)*sizeof(int)));
    if(!storage->vertices||!storage->indices){destroy_mesh(native);return false;}
    // Copy only positions and index topology. No render attributes, no
    // duplicate of indexed vertices, no persistent AssetServer pointer.
    for(uint32_t j=0;j<mesh.count;++j){
        const auto *p=assets::mesh_vertex(mesh,j).position;auto *v=storage->vertices+size_t(j)*3;
        v[0]=p[0];v[1]=p[1];v[2]=p[2];
    }
    for(uint32_t j=0;j<indices;++j)storage->indices[j]=int(mesh.index_count?mesh.indices[j]:j);
    try {
        storage->interface=new btTriangleIndexVertexArray();
        btIndexedMesh desc{};
        desc.m_numTriangles=int(indices/3);desc.m_triangleIndexBase=reinterpret_cast<const unsigned char *>(storage->indices);
        desc.m_triangleIndexStride=3*sizeof(int);desc.m_numVertices=int(mesh.count);
        desc.m_vertexBase=reinterpret_cast<const unsigned char *>(storage->vertices);desc.m_vertexStride=3*sizeof(float);
        desc.m_vertexType=PHY_FLOAT;
        storage->interface->addIndexedMesh(desc,PHY_INTEGER);
        auto *shape=new btBvhTriangleMeshShape(storage->interface,true);
        native.shape=shape;shape->setMargin(c.convex_margin);shape->recalcLocalAabb();
        if(w.edge_distance){
            storage->edge_info=new btTriangleInfoMap();
            storage->edge_info->m_edgeDistanceThreshold=w.edge_distance;
            storage->edge_info->m_equalVertexThreshold=w.weld_distance*w.weld_distance;
            const double min_squared=double(w.min_extent)*w.min_extent;
            storage->edge_info->m_zeroAreaThreshold=btScalar(fmax(double(FLT_MIN),fmin(double(FLT_MAX),min_squared*min_squared)));
            btGenerateInternalEdgeInfo(shape,storage->edge_info);
        }
        return true;
    }catch(...){destroy_mesh(native);throw;}
}
btCollisionShape *acquire_mesh(BulletWorld &w,uint32_t slot,const Collider3D &c,const assets::MeshData &mesh){
    if(slot>=w.mesh_capacity||!mesh_shape(c.shape))return nullptr;
    auto &native=w.meshes[slot];
    if(!native.shape){
        const bool ok=c.shape==Shape3D::convex_mesh?build_convex(native,c,mesh):build_triangles(w,native,c,mesh);
        if(!ok)return nullptr;
    }
    ++native.references;return native.shape;
}
bool add_mesh(void *opaque,uint32_t i,uint32_t shape_slot,const RigidBody3D &b,const Collider3D &c,
              const BodyState3D &state,const assets::MeshData &mesh,bool sensor){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.capacity||shape_slot>=w.mesh_capacity||w.slots[i].body||w.slots[i].shape||
       !mesh_shape(c.shape)||!physics_body_valid(b,c))return false;
    auto &s=w.slots[i];
    try {
        s.shape=acquire_mesh(w,shape_slot,c,mesh);if(!s.shape)return false;
        w.mesh_slots[i]=shape_slot+1;
        return add_body(w,i,b,state,sensor);
    }catch(...){remove(&w,i);return false;}
}
bool add_compound(void *opaque,uint32_t i,const RigidBody3D &b,const BodyState3D &state,const BackendCompoundChild3D *children,uint32_t count,bool sensor){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.capacity||!w.compound_slots||w.compound_slots[i]||w.slots[i].body||w.slots[i].shape||
       !children||!count||count>w.compound_child_capacity||!rigid_body_valid(b)||count>SIZE_MAX/sizeof(NativeChild))return false;
    auto *native=static_cast<NativeCompound *>(calloc(1,sizeof(NativeCompound)));if(!native)return false;
    native->children=static_cast<NativeChild *>(calloc(count,sizeof(NativeChild)));
    if(!native->children){free(native);return false;}
    w.compound_slots[i]=native;
    try {
        auto *shape=new btCompoundShape(true,int(count));
        w.slots[i].shape=shape;
        for(uint32_t j=0;j<count;++j){
            const auto &c=children[j];btCollisionShape *child=nullptr;
            if(c.collider.shape==Shape3D::convex_mesh&&c.mesh&&c.mesh_slot!=UINT32_MAX)
                child=acquire_mesh(w,c.mesh_slot,c.collider,*c.mesh);
            else if(c.mesh_slot==UINT32_MAX&&!c.mesh)child=primitive_shape(c.collider);
            if(!child){remove(&w,i);return false;}
            native->children[native->count++]={child,c.mesh_slot};
            shape->addChildShape(transform(c.local),child);
        }
        // Root is the authored COM. Bullet's compound inertia is its
        // standard AABB approximation; no implicit recenter or child masses.
        return add_body(w,i,b,state,sensor);
    }catch(...){remove(&w,i);return false;}
}
bool write(void *opaque,uint32_t i,const BodyState3D &state){
    auto &w=*static_cast<BulletWorld *>(opaque);if(i>=w.capacity||!w.slots[i].body)return false;
    try {
        auto &body=*w.slots[i].body;
        const auto t=transform(state.pose);const bool moved=!(t==body.getWorldTransform());
        if(moved&&!wake_neighbours(w,body))return false;
        if(!body.isStaticOrKinematicObject()){
            // RigidBody setter also recalculates world-space inverse inertia.
            body.setCenterOfMassTransform(t);body.setInterpolationWorldTransform(t);
            body.setLinearVelocity(vector(state.velocity.linear));body.setAngularVelocity(vector(state.velocity.angular));body.activate(true);
        }else{
            body.setWorldTransform(t);
            if(!body.isKinematicObject())body.setInterpolationWorldTransform(t);
        }
        w.world->updateSingleAabb(&body);
        return !moved||wake_neighbours(w,body);
    }catch(...){return false;}
}
bool read(void *opaque,uint32_t i,BodyState3D *out){
    auto &w=*static_cast<BulletWorld *>(opaque);if(i>=w.capacity||!w.slots[i].body||!out)return false;
    const auto &body=*w.slots[i].body;
    *out={pose(body.getWorldTransform()),{vector(body.getLinearVelocity()),vector(body.getAngularVelocity())}};
    return true;
}
bool add_constraint(void *opaque,uint32_t i,uint32_t a,uint32_t b,const Constraint3D &p){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.constraint_capacity||!w.constraints||w.constraints[i]||a==b||a>=w.capacity||b>=w.capacity||
       !w.slots[a].body||!w.slots[b].body||!constraint_valid(p))return false;
    auto &body_a=*w.slots[a].body;auto &body_b=*w.slots[b].body;
    if(body_a.isStaticOrKinematicObject()&&body_b.isStaticOrKinematicObject())return false;
    btTypedConstraint *joint=nullptr;
    try {
        switch(p.kind){
        case ConstraintKind3D::point:joint=new btPoint2PointConstraint(body_a,body_b,vector(p.anchor_a),vector(p.anchor_b));break;
        case ConstraintKind3D::fixed:joint=new btFixedConstraint(body_a,body_b,transform({p.anchor_a,p.rotation_a}),transform({p.anchor_b,p.rotation_b}));break;
        default:return false;
        }
        const bool previous=linked_collision(body_a,body_b);
        w.world->addConstraint(joint,!p.collide_connected);refresh_linked_collision(w,body_a,body_b,previous);
        // A newly attached/edited joint must solve even if both endpoints
        // were previously sleeping. Removing a joint does not add an impulse.
        if(!body_a.isStaticOrKinematicObject())body_a.activate(true);
        if(!body_b.isStaticOrKinematicObject())body_b.activate(true);
        w.constraints[i]=joint;++w.constraint_count;return true;
    }catch(...){
        if(joint){
            for(int j=0;j<w.world->getNumConstraints();++j)if(w.world->getConstraint(j)==joint){w.world->removeConstraint(joint);break;}
            delete joint;
        }
        return false;
    }
}
bool apply_load(void *opaque,uint32_t i,const Load3D &load){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.capacity||!w.slots[i].body||!load_valid(load))return false;
    auto &body=*w.slots[i].body;
    if(body.isStaticOrKinematicObject())return false;
    try {
        body.activate(true);
        body.applyCentralImpulse(vector(load.impulse));
        body.applyTorqueImpulse(vector(load.angular_impulse));
        body.applyCentralForce(vector(load.force));
        body.applyTorque(vector(load.torque));
        return true;
    } catch(...) {return false;}
}
bool configure_ccd(void *opaque,uint32_t slot,const Ccd3D *value){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(slot>=w.capacity||!w.slots[slot].body)return false;
    auto &body=*w.slots[slot].body;
    if(value){
        const int shape=body.getCollisionShape()->getShapeType();
        if(!ccd_valid(*value)||body.isStaticOrKinematicObject()||!body.hasContactResponse()||
           (shape!=BOX_SHAPE_PROXYTYPE&&shape!=SPHERE_SHAPE_PROXYTYPE&&shape!=CAPSULE_SHAPE_PROXYTYPE))return false;
        // Exact predictive manifold indices are needed only when authored
        // triangle-edge smoothing and CCD coexist. Native storage allocated
        // once on first use, not in the solver callback.
        if(w.edge_distance&&!w.predictive_indices){
            if(w.capacity>SIZE_MAX/sizeof(uint32_t))return false;
            w.predictive_indices=static_cast<uint32_t *>(malloc(size_t(w.capacity)*sizeof(uint32_t)));
            if(!w.predictive_indices)return false;
        }
    }
    const float threshold=value?value->motion_threshold:0,radius=value?value->swept_radius:0;
    if(body.getCcdMotionThreshold()!=threshold)body.setCcdMotionThreshold(threshold);
    if(body.getCcdSweptSphereRadius()!=radius)body.setCcdSweptSphereRadius(radius);
    return true;
}
bool refresh_final_bounds(BulletWorld &w){
    const auto &moving=w.world->getNonStaticRigidBodies();
    try{
        for(int i=0;i<moving.size();++i){
            auto *body=moving[i];const auto *proxy=body->getBroadphaseHandle();
            if(!proxy)return false;
            btVector3 lo,hi;body->getCollisionShape()->getAabb(body->getWorldTransform(),lo,hi);
            // The broadphase proxy may already encompass the actual final
            // pose (including Bullet's predictive fat bounds). Only refresh
            // escaped geometry. This is a fixed-step operation in every
            // world; issuing a ray/sweep never mutates solver pair ordering.
            if(lo.x()<proxy->m_aabbMin.x()||lo.y()<proxy->m_aabbMin.y()||lo.z()<proxy->m_aabbMin.z()||
                hi.x()>proxy->m_aabbMax.x()||hi.y()>proxy->m_aabbMax.y()||hi.z()>proxy->m_aabbMax.z())
                w.world->updateSingleAabb(body);
        }
        return true;
    }catch(...){return false;}
}
bool step(void *opaque,float seconds){
    auto &w=*static_cast<BulletWorld *>(opaque);if(w.failed)return false;
    try {
        if(w.single_batch){
            // Avoid Bullet 3.24's repeated per-island joint scan when opted in.
            // With zero active joints use ordinary islands: no joint scan and
            // no empty constraint-array access in its unsplit solver path.
            auto *islands=w.world->getSimulationIslandManager();const bool split=w.constraint_count==0;
            if(islands->getSplitIslands()!=split)islands->setSplitIslands(split);
        }
        const bool ok=w.world->stepSimulation(seconds,0)==1&&!w.failed;
        release_predictive(w);
        if(!ok)return false;
        // Final pose query bounds are committed independent of whether the
        // application reads rays, sweeps or overlaps this tick.
        if(!refresh_final_bounds(w))return false;
        w.has_stepped=true;return true;
    }catch(...){return false;}
}
struct SensorRay final : btCollisionWorld::ClosestRayResultCallback {
    SensorRayMode mode;
    SensorRay(const btVector3 &from,const btVector3 &to,SensorRayMode m):ClosestRayResultCallback(from,to),mode(m){}
    bool needsCollision(btBroadphaseProxy *proxy) const override {
        const auto *body=static_cast<const btCollisionObject *>(proxy->m_clientObject);
        return body&&sensor_ray_matches(mode,!body->hasContactResponse())&&ClosestRayResultCallback::needsCollision(proxy);
    }
};
bool raycast(void *opaque,const Ray3D &ray,BackendHit3D *out){
    auto &w=*static_cast<BulletWorld *>(opaque);if(!out||!sensor_ray_valid(ray.sensors))return false;
    const auto from=vector(ray.from),to=vector(ray.to);
    SensorRay cb(from,to,ray.sensors);
    cb.m_collisionFilterGroup=int(ray.group);cb.m_collisionFilterMask=int(ray.mask);
    try {w.world->rayTest(from,to,cb);}catch(...){return false;}
    if(!cb.hasHit()){*out={};return true;}
    const int slot=cb.m_collisionObject->getUserIndex();
    if(slot<0||uint32_t(slot)>=w.capacity||w.slots[slot].body!=cb.m_collisionObject)return false;
    *out={uint32_t(slot),float(cb.m_closestHitFraction),vector(cb.m_hitPointWorld),vector(cb.m_hitNormalWorld),true};
    return true;
}
struct ConvexSweep final : btCollisionWorld::ClosestConvexResultCallback {
    SensorRayMode mode;
    const btCollisionObject *ignore;
    ConvexSweep(const btVector3 &from,const btVector3 &to,SensorRayMode m,const btCollisionObject *ignored)
        :ClosestConvexResultCallback(from,to),mode(m),ignore(ignored){}
    bool needsCollision(btBroadphaseProxy *proxy) const override {
        const auto *body=static_cast<const btCollisionObject *>(proxy->m_clientObject);
        return body&&body!=ignore&&sensor_ray_matches(mode,!body->hasContactResponse())&&ClosestConvexResultCallback::needsCollision(proxy);
    }
};
bool sweep(void *opaque,const Sweep3D &query,uint32_t ignored_slot,BackendHit3D *out){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(!out||!sensor_ray_valid(query.sensors)||!collider_valid(query.shape))return false;
    btCollisionObject *ignored=nullptr;
    if(ignored_slot!=UINT32_MAX){
        if(ignored_slot>=w.capacity||!w.slots[ignored_slot].body)return false;
        ignored=w.slots[ignored_slot].body;
    }
    const auto from=transform({query.from,query.rotation}),to=transform({query.to,query.rotation});
    ConvexSweep cb(from.getOrigin(),to.getOrigin(),query.sensors,ignored);
    cb.m_collisionFilterGroup=int(query.group);cb.m_collisionFilterMask=int(query.mask);
    // Actual supported primitive with its own geometry, stack lifetime.
    // Same margin/dimension convention as the existing native body shapes.
    try{
        const auto &c=query.shape;
        switch(c.shape){
        case Shape3D::box:{btBoxShape shape(vector(c.dimensions));shape.setMargin(c.convex_margin);w.world->convexSweepTest(&shape,from,to,cb,0);break;}
        case Shape3D::sphere:{btSphereShape shape(c.dimensions.x);w.world->convexSweepTest(&shape,from,to,cb,0);break;}
        case Shape3D::capsule_y:{btCapsuleShape shape(c.dimensions.x,2*c.dimensions.y);w.world->convexSweepTest(&shape,from,to,cb,0);break;}
        default:return false;
        }
    }catch(...){return false;}
    if(!cb.hasHit()){*out={};return true;}
    const int slot=cb.m_hitCollisionObject->getUserIndex();
    if(slot<0||uint32_t(slot)>=w.capacity||w.slots[slot].body!=cb.m_hitCollisionObject)return false;
    *out={uint32_t(slot),float(cb.m_closestHitFraction),vector(cb.m_hitPointWorld),vector(cb.m_hitNormalWorld),true};return true;
}
bool contacts(void *opaque,float max_separation,BackendContactVisitor visit,void *ctx){
    auto &w=*static_cast<BulletWorld *>(opaque);if(!visit||!isfinite(max_separation)||max_separation<0)return false;
    const int manifolds=w.dispatcher->getNumManifolds();
    for(int i=0;i<manifolds;++i){
        const auto *m=w.dispatcher->getManifoldByIndexInternal(i);
        const auto *a=m->getBody0(),*b=m->getBody1();
        const int as=a->getUserIndex(),bs=b->getUserIndex();
        if(as<0||bs<0||uint32_t(as)>=w.capacity||uint32_t(bs)>=w.capacity||
           w.slots[as].body!=a||w.slots[bs].body!=b)return false;
        if(!a->hasContactResponse()||!b->hasContactResponse())continue;
        for(int j=0;j<m->getNumContacts();++j){
            const auto &point=m->getContactPoint(j);
            const float distance=float(point.getDistance());
            if(distance>max_separation)continue; // only actual manifold points within the requested distance
            const BackendContact3D row{uint32_t(as),uint32_t(bs),vector(point.getPositionWorldOnA()),
                vector(point.getPositionWorldOnB()),vector(point.m_normalWorldOnB),distance,float(point.getAppliedImpulse())};
            if(!visit(ctx,row))return true;
        }
    }
    return true;
}
struct SensorTouch final : btCollisionWorld::ContactResultCallback {
    bool touching{},valid{true};
    btScalar addSingleResult(btManifoldPoint &point,const btCollisionObjectWrapper *,int,int,
                             const btCollisionObjectWrapper *,int,int) override {
        const auto distance=point.getDistance();
        if(!isfinite(float(distance)))valid=false;
        else if(distance<=0)touching=true;
        return 0;
    }
};
bool overlaps(void *opaque,BackendOverlapVisitor visitor,void *user){
    auto &w=*static_cast<BulletWorld *>(opaque);if(!visitor||w.failed)return false;
    if(!w.sensor_count)return true;
    try{
        // Native DBVT immediately inserts candidate pairs when final moving
        // proxies are updated. The hashed pair cache has unique pairs; it can
        // retain obsolete candidates, so always test actual final geometry.
        const auto &pairs=w.broadphase->getOverlappingPairCache()->getOverlappingPairArray();
        for(int i=0;i<pairs.size();++i){
            const auto &pair=pairs[i];
            const auto *pa=pair.m_pProxy0,*pb=pair.m_pProxy1;
            if(!pa||!pb)return false;
            auto *object_a=static_cast<btCollisionObject *>(pa->m_clientObject);
            auto *object_b=static_cast<btCollisionObject *>(pb->m_clientObject);
            if(!object_a||!object_b)return false;
            if(object_a->hasContactResponse()&&object_b->hasContactResponse())continue;
            auto *a=btRigidBody::upcast(object_a);auto *b=btRigidBody::upcast(object_b);
            if(!a||!b)return false;
            if((a->isStaticOrKinematicObject()&&b->isStaticOrKinematicObject())||
                !(pa->m_collisionFilterGroup&pb->m_collisionFilterMask)||!(pb->m_collisionFilterGroup&pa->m_collisionFilterMask)||
                !linked_collision(*a,*b))continue;
            const int as=a->getUserIndex(),bs=b->getUserIndex();
            if(as<0||bs<0||uint32_t(as)>=w.capacity||uint32_t(bs)>=w.capacity||w.slots[as].body!=a||w.slots[bs].body!=b)return false;
            if(!TestAabbAgainstAabb2(pa->m_aabbMin,pa->m_aabbMax,pb->m_aabbMin,pb->m_aabbMax))continue;
            SensorTouch touch;w.world->contactPairTest(a,b,touch);
            if(!touch.valid)return false;
            if(touch.touching&&!visitor(user,{uint32_t(as),uint32_t(bs)}))return true;
        }
        return true;
    }catch(...){return false;}
}

}
Backend3D bullet_backend(){
    return {physics_backend_abi,sizeof(Backend3D),physics_capabilities_v9,create,destroy,add,remove,write,read,step,raycast,contacts,apply_load,add_constraint,remove_constraint,add_mesh,add_compound,overlaps,sweep,configure_ccd};
}
} // namespace veingine::physics
