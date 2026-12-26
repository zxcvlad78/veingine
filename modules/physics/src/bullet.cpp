#include "veingine/physics/bullet.hpp"
#include "veingine/assets/mesh.hpp"
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionDispatch/btSimulationIslandManager.h>
#include <stdlib.h>
#include <math.h>

namespace veingine::physics {
namespace {
// All third-party objects and allocator behavior are confined to this file.
struct BulletSlot {btCollisionShape *shape{};btRigidBody *body{};};
struct BulletHull {btConvexHullShape *shape{};uint32_t references{};};
struct BulletWorld {
    btDefaultCollisionConfiguration *configuration{};
    btCollisionDispatcher *dispatcher{};
    btDbvtBroadphase *broadphase{};
    btSequentialImpulseConstraintSolver *solver{};
    btDiscreteDynamicsWorld *world{};
    BulletSlot *slots{};
    uint32_t capacity{};
    BulletHull *hulls{};uint32_t *hull_slots{};uint32_t hull_capacity{};
    btTypedConstraint **constraints{};
    uint32_t constraint_capacity{},constraint_count{};
    bool single_batch{};
};
btVector3 vector(scene::Vec3 v){return {v.x,v.y,v.z};}
scene::Vec3 vector(const btVector3 &v){return {float(v.x()),float(v.y()),float(v.z())};}
btTransform transform(const Pose3D &p){return btTransform(btQuaternion(p.rotation.x,p.rotation.y,p.rotation.z,p.rotation.w),vector(p.translation));}
Pose3D pose(const btTransform &t){
    const auto q=t.getRotation();return {vector(t.getOrigin()),{float(q.x()),float(q.y()),float(q.z()),float(q.w())}};
}
void remove(void *opaque,uint32_t i){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.capacity||!w.slots)return;
    auto &s=w.slots[i];
    if(s.body){if(s.body->isInWorld())w.world->removeRigidBody(s.body);delete s.body;}
    if(w.hull_slots&&w.hull_slots[i]){
        auto &h=w.hulls[w.hull_slots[i]-1];
        w.hull_slots[i]=0;
        if(!--h.references){delete h.shape;h={};}
    }else delete s.shape;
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
void destroy(void *opaque){
    auto *w=static_cast<BulletWorld *>(opaque);if(!w)return;
    // Joint objects reference actual btRigidBody instances, release first even
    // when the core faulted halfway through synchronization.
    if(w->constraints)for(uint32_t i=0;i<w->constraint_capacity;++i)if(w->constraints[i])remove_constraint(w,i);
    if(w->slots)for(uint32_t i=0;i<w->capacity;++i)remove(w,i);
    delete w->world;delete w->solver;delete w->broadphase;delete w->dispatcher;delete w->configuration;
    free(w->hull_slots);free(w->hulls);free(w->constraints);free(w->slots);free(w);
}
void *create(const PhysicsConfig &config){
    auto *w=static_cast<BulletWorld *>(calloc(1,sizeof(BulletWorld)));if(!w)return nullptr;
    *w={};w->capacity=config.max_bodies;w->constraint_capacity=config.max_constraints;
    w->single_batch=config.solver_partition==SolverPartition3D::single_batch_with_constraints;
    if(!w->capacity||w->capacity>SIZE_MAX/sizeof(BulletSlot)){destroy(w);return nullptr;}
    w->slots=static_cast<BulletSlot *>(calloc(w->capacity,sizeof(BulletSlot)));
    if(!w->slots){destroy(w);return nullptr;}
    w->hull_capacity=config.mesh_colliders.max_shapes;
    if(w->hull_capacity){
        if(w->hull_capacity>SIZE_MAX/sizeof(BulletHull)){destroy(w);return nullptr;}
        w->hulls=static_cast<BulletHull *>(calloc(w->hull_capacity,sizeof(BulletHull)));
        w->hull_slots=static_cast<uint32_t *>(calloc(w->capacity,sizeof(uint32_t)));
        if(!w->hulls||!w->hull_slots){destroy(w);return nullptr;}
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
        w->solver=new btSequentialImpulseConstraintSolver();
        w->world=new btDiscreteDynamicsWorld(w->dispatcher,w->broadphase,w->solver,w->configuration);
        w->world->setGravity(vector(config.gravity));
        w->world->getSolverInfo().m_numIterations=int(config.solver_iterations);
    } catch(...) {destroy(w);return nullptr;}
    return w;
}
bool add_body(BulletWorld &w,uint32_t i,const RigidBody3D &b,const BodyState3D &state){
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
    if(mass>0){s.body->setLinearVelocity(vector(state.velocity.linear));s.body->setAngularVelocity(vector(state.velocity.angular));}
    w.world->addRigidBody(s.body,int(b.group),int(b.mask));
    return true;
}
bool add(void *opaque,uint32_t i,const RigidBody3D &b,const Collider3D &c,const BodyState3D &state){
    auto &w=*static_cast<BulletWorld *>(opaque);if(i>=w.capacity||w.slots[i].body||w.slots[i].shape||!physics_body_valid(b,c))return false;
    auto &s=w.slots[i];
    try {
        switch(c.shape){
        case Shape3D::box:s.shape=new btBoxShape(vector(c.dimensions));s.shape->setMargin(c.convex_margin);break;
        case Shape3D::sphere:s.shape=new btSphereShape(c.dimensions.x);break;
        case Shape3D::capsule_y:s.shape=new btCapsuleShape(c.dimensions.x,2*c.dimensions.y);break;
        default:return false;
        }
        return add_body(w,i,b,state);
    }catch(...){remove(&w,i);return false;}
}
bool add_mesh(void *opaque,uint32_t i,uint32_t shape_slot,const RigidBody3D &b,const Collider3D &c,
              const BodyState3D &state,const assets::MeshData &mesh){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(i>=w.capacity||shape_slot>=w.hull_capacity||w.slots[i].body||w.slots[i].shape||
       c.shape!=Shape3D::convex_mesh||!physics_body_valid(b,c))return false;
    auto &s=w.slots[i];auto &h=w.hulls[shape_slot];
    try {
        if(!h.shape){
            // Native hull owns its points, never retains AssetServer memory.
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
            h.shape=shape;
        }
        ++h.references;w.hull_slots[i]=shape_slot+1;s.shape=h.shape;
        return add_body(w,i,b,state);
    }catch(...){remove(&w,i);return false;}
}
bool write(void *opaque,uint32_t i,const BodyState3D &state){
    auto &w=*static_cast<BulletWorld *>(opaque);if(i>=w.capacity||!w.slots[i].body)return false;
    try {
        auto &body=*w.slots[i].body;
        const auto t=transform(state.pose);
        if(!body.isStaticOrKinematicObject()){
            // RigidBody setter also recalculates world-space inverse inertia.
            body.setCenterOfMassTransform(t);body.setInterpolationWorldTransform(t);
            body.setLinearVelocity(vector(state.velocity.linear));body.setAngularVelocity(vector(state.velocity.angular));body.activate(true);
        }else{
            body.setWorldTransform(t);
            if(!body.isKinematicObject())body.setInterpolationWorldTransform(t);
        }
        w.world->updateSingleAabb(&body);
        return true;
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
bool step(void *opaque,float seconds){
    auto &w=*static_cast<BulletWorld *>(opaque);
    try {
        if(w.single_batch){
            // Avoid Bullet 3.24's repeated per-island joint scan when opted in.
            // With zero active joints use ordinary islands: no joint scan and
            // no empty constraint-array access in its unsplit solver path.
            auto *islands=w.world->getSimulationIslandManager();const bool split=w.constraint_count==0;
            if(islands->getSplitIslands()!=split)islands->setSplitIslands(split);
        }
        return w.world->stepSimulation(seconds,0)==1;
    }catch(...){return false;}
}
bool raycast(void *opaque,const Ray3D &ray,BackendHit3D *out){
    auto &w=*static_cast<BulletWorld *>(opaque);if(!out)return false;
    const auto from=vector(ray.from),to=vector(ray.to);
    btCollisionWorld::ClosestRayResultCallback cb(from,to);
    cb.m_collisionFilterGroup=int(ray.group);cb.m_collisionFilterMask=int(ray.mask);
    try {w.world->rayTest(from,to,cb);}catch(...){return false;}
    if(!cb.hasHit()){*out={};return true;}
    const int slot=cb.m_collisionObject->getUserIndex();
    if(slot<0||uint32_t(slot)>=w.capacity||w.slots[slot].body!=cb.m_collisionObject)return false;
    *out={uint32_t(slot),float(cb.m_closestHitFraction),vector(cb.m_hitPointWorld),vector(cb.m_hitNormalWorld),true};
    return true;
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
}
Backend3D bullet_backend(){
    return {physics_backend_abi,sizeof(Backend3D),physics_capabilities_v5,create,destroy,add,remove,write,read,step,raycast,contacts,apply_load,add_constraint,remove_constraint,add_mesh};
}
} // namespace veingine::physics
