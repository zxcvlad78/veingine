#include "veingine/physics/bullet.hpp"
#include <btBulletDynamicsCommon.h>
#include <stdlib.h>
#include <math.h>

namespace veingine::physics {
namespace {
// All third-party objects and allocator behavior are confined to this file.
struct BulletSlot {btCollisionShape *shape{};btRigidBody *body{};};
struct BulletWorld {
    btDefaultCollisionConfiguration *configuration{};
    btCollisionDispatcher *dispatcher{};
    btDbvtBroadphase *broadphase{};
    btSequentialImpulseConstraintSolver *solver{};
    btDiscreteDynamicsWorld *world{};
    BulletSlot *slots{};
    uint32_t capacity{};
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
    delete s.shape;s={};
}
void destroy(void *opaque){
    auto *w=static_cast<BulletWorld *>(opaque);if(!w)return;
    if(w->slots)for(uint32_t i=0;i<w->capacity;++i)remove(w,i);
    delete w->world;delete w->solver;delete w->broadphase;delete w->dispatcher;delete w->configuration;
    free(w->slots);free(w);
}
void *create(const PhysicsConfig &config){
    auto *w=static_cast<BulletWorld *>(calloc(1,sizeof(BulletWorld)));if(!w)return nullptr;
    *w={};w->capacity=config.max_bodies;
    if(!w->capacity||w->capacity>SIZE_MAX/sizeof(BulletSlot)){destroy(w);return nullptr;}
    w->slots=static_cast<BulletSlot *>(calloc(w->capacity,sizeof(BulletSlot)));
    if(!w->slots){destroy(w);return nullptr;}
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
    } catch(...) {remove(&w,i);return false;}
    return true;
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
    try {return w.world->stepSimulation(seconds,0)==1;}catch(...){return false;}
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
    return {physics_backend_abi,sizeof(Backend3D),physics_capabilities_v3,create,destroy,add,remove,write,read,step,raycast,contacts,apply_load};
}
} // namespace veingine::physics
