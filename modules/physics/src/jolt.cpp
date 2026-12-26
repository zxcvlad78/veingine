#include "veingine/physics/jolt.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceMask.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterMask.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <pthread.h>
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

namespace veingine::physics {
namespace {
static_assert(JPH_VERSION_MAJOR==5&&JPH_VERSION_MINOR==7&&JPH_VERSION_PATCH==0,
    "This adapter is verified with Jolt 5.7.0; validate upgrades explicitly");
static_assert(sizeof(JPH::ObjectLayer)==sizeof(uint64_t),
    "Veingine requires Jolt configured with OBJECT_LAYER_BITS=64");

// Jolt reserves all-one bits as its invalid layer. Engine groups are
// nonzero, so zero is otherwise unused; encode the full group/mask into it.
// The only virtual callback adapter converts the native layer representation.
// No user-defined hierarchy or per-collision lookup table.
JPH::ObjectLayer layer(uint32_t group,uint32_t mask){
    const uint64_t packed=(uint64_t(mask)<<32)|group;
    return packed==UINT64_MAX?0:packed;
}
uint64_t unpack(JPH::ObjectLayer value){return value?value:UINT64_MAX;}
struct LayerPair final : JPH::ObjectLayerPairFilter {
    bool ShouldCollide(JPH::ObjectLayer a,JPH::ObjectLayer b) const override {
        const auto x=unpack(a),y=unpack(b);
        return (uint32_t(x)&uint32_t(y>>32))&&(uint32_t(y)&uint32_t(x>>32));
    }
};

pthread_mutex_t runtime_mutex=PTHREAD_MUTEX_INITIALIZER;
uint32_t runtime_users{};
JPH::TraceFunction prior_trace{};
#if defined(JPH_ENABLE_ASSERTS)
thread_local bool native_update_active{};
JPH::AssertFailedFunction prior_assert{};
bool assert_failed(const char *expression,const char *message,const char *file,JPH::uint line){
    fprintf(stderr,"Jolt assertion: %s (%s:%u): %s\n",expression,file,line,message?message:"");
    // Jolt 5.7.0 asserts on its documented recoverable Update status
    // immediately before returning it. Let the ECS owner fault the world
    // transaction instead. All other SDK assertions still break normally.
    if(native_update_active&&message&&
       strcmp(expression,"errors == EPhysicsUpdateError::None")==0&&
       strcmp(message,"An error occurred during the physics update, see EPhysicsUpdateError for more information")==0)
        return false;
    return true;
}
#endif
void trace(const char *format,...){
    va_list args;
    va_start(args,format);
    vfprintf(stderr,format,args);
    va_end(args);
    fputc('\n',stderr);
}
void restore_diagnostics(){
    JPH::Trace=prior_trace;
#if defined(JPH_ENABLE_ASSERTS)
    JPH::AssertFailed=prior_assert;
#endif
}

bool acquire_runtime(){
    pthread_mutex_lock(&runtime_mutex);
    bool ok=false;
    if(runtime_users!=UINT32_MAX){
        if(runtime_users){++runtime_users;ok=true;}
        // Don't overwrite a factory owned by another Jolt consumer.
        else if(!JPH::Factory::sInstance){
            prior_trace=JPH::Trace;JPH::Trace=trace;
#if defined(JPH_ENABLE_ASSERTS)
            prior_assert=JPH::AssertFailed;JPH::AssertFailed=assert_failed;
#endif
            try{
                JPH::RegisterDefaultAllocator();
                JPH::Factory::sInstance=new JPH::Factory();
                JPH::RegisterTypes();
                runtime_users=1;ok=true;
            }catch(...){
                if(JPH::Factory::sInstance){
                    JPH::UnregisterTypes();
                    delete JPH::Factory::sInstance;JPH::Factory::sInstance=nullptr;
                }
                restore_diagnostics();
            }
        }
    }
    pthread_mutex_unlock(&runtime_mutex);
    return ok;
}
void release_runtime(){
    pthread_mutex_lock(&runtime_mutex);
    if(!--runtime_users){
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance=nullptr;
        restore_diagnostics();
    }
    pthread_mutex_unlock(&runtime_mutex);
}

JPH::Vec3 vec(scene::Vec3 v){return {v.x,v.y,v.z};}
JPH::RVec3 position(scene::Vec3 v){return {v.x,v.y,v.z};}
JPH::Quat rotation(scene::Quaternion q){return {q.x,q.y,q.z,q.w};}
scene::Vec3 engine_vec(JPH::Vec3Arg v){return {v.GetX(),v.GetY(),v.GetZ()};}
scene::Vec3 engine_position(JPH::RVec3Arg v){return {float(v.GetX()),float(v.GetY()),float(v.GetZ())};}
scene::Quaternion engine_rotation(JPH::QuatArg q){return {q.GetX(),q.GetY(),q.GetZ(),q.GetW()};}

struct Context {
    uint32_t capacity{};
    JPH::BodyID *slots{};
    PhysicsLimits3D limits{};
    LayerPair pair_filter{};
    // One conservative broadphase layer: no assumption about authored
    // group bits or motion type. Narrowphase uses exact bilateral masks.
    JPH::BroadPhaseLayerInterfaceMask broad_layers{1};
    JPH::ObjectVsBroadPhaseLayerFilterMask broad_filter{broad_layers};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    JPH::TempAllocatorImplWithMallocFallback scratch;
    JPH::PhysicsSystem system{};
};

void remove(void *opaque,uint32_t slot){
    auto &c=*static_cast<Context *>(opaque);
    if(slot>=c.capacity||c.slots[slot].IsInvalid())return;
    auto &b=c.system.GetBodyInterface();
    b.RemoveBody(c.slots[slot]);
    b.DestroyBody(c.slots[slot]);
    c.slots[slot]=JPH::BodyID();
}
void destroy(void *opaque){
    if(!opaque)return;
    auto *c=static_cast<Context *>(opaque);
    for(uint32_t i=0;i<c->capacity;++i)remove(c,i);
    auto *slots=c->slots;
    delete c;delete[] slots;
    release_runtime();
}
void *create(const PhysicsConfig &cfg){
    const auto &r=cfg.solver_resources;
    // The SDK packs pair/manifold cache allocations into a 32-bit size.
    // Bound the combined worst case before entering its clamping paths.
    constexpr uint64_t pair_upper_bytes=UINT32_MAX/JPH::PhysicsSystem::cMaxBodyPairsLimit+1ULL;
    const uint64_t cache_upper=uint64_t(r.max_body_pairs)*pair_upper_bytes+
        uint64_t(r.max_contact_constraints)*JPH::ContactConstraintManager::cMaxConstraintSize;
    if(cache_upper>UINT32_MAX)return nullptr;
    if(!cfg.max_bodies||cfg.max_bodies>JPH::PhysicsSystem::cMaxBodiesLimit||
       r.max_body_pairs<4||r.max_contact_constraints<4||!r.scratch_bytes||
       r.max_body_pairs>JPH::PhysicsSystem::cMaxBodyPairsLimit||
       r.max_contact_constraints>JPH::PhysicsSystem::cMaxContactConstraintsLimit||
       r.scratch_bytes>UINT32_MAX/4||double(cfg.limits.max_angular_speed)*2.0>=sqrt(double(FLT_MAX))||!acquire_runtime())return nullptr;
    JPH::BodyID *slots=nullptr;
    Context *c=nullptr;
    try{
        slots=new JPH::BodyID[cfg.max_bodies];
        c=new Context{.capacity=cfg.max_bodies,.slots=slots,.limits=cfg.limits,
            .scratch=JPH::TempAllocatorImplWithMallocFallback(r.scratch_bytes)};
        c->system.Init(cfg.max_bodies,0,r.max_body_pairs,r.max_contact_constraints,
            c->broad_layers,c->broad_filter,c->pair_filter);
        auto settings=c->system.GetPhysicsSettings();
        settings.mNumVelocitySteps=cfg.solver_iterations;
        settings.mNumPositionSteps=cfg.solver_iterations;
        c->system.SetPhysicsSettings(settings);
        c->system.SetGravity(vec(cfg.gravity));
        return c;
    }catch(...){
        delete c;delete[] slots;release_runtime();return nullptr;
    }
}
JPH::RefConst<JPH::Shape> shape(const Collider3D &c){
    switch(c.shape){
    case Shape3D::box: return new JPH::BoxShape(vec(c.dimensions),c.convex_margin);
    case Shape3D::sphere: return new JPH::SphereShape(c.dimensions.x);
    case Shape3D::capsule_y: return new JPH::CapsuleShape(c.dimensions.y,c.dimensions.x);
    default:return {};
    }
}
bool valid_slot(const Context &c,uint32_t slot){return slot<c.capacity&&!c.slots[slot].IsInvalid();}
bool add(void *opaque,uint32_t slot,const RigidBody3D &body,const Collider3D &collider,
         const BodyState3D &state,bool sensor){
    auto &c=*static_cast<Context *>(opaque);
    if(slot>=c.capacity||valid_slot(c,slot)||sensor||!physics_body_valid(body,collider))return false;
    try{
        const auto native_shape=shape(collider);
        if(native_shape==nullptr)return false;
        const auto motion=body.motion==Motion3D::dynamic_body?JPH::EMotionType::Dynamic:
            body.motion==Motion3D::kinematic_body?JPH::EMotionType::Kinematic:JPH::EMotionType::Static;
        JPH::BodyCreationSettings settings(native_shape,position(state.pose.translation),
            rotation(state.pose.rotation),motion,layer(body.group,body.mask));
        settings.mUserData=slot;
        settings.mFriction=body.friction;settings.mRestitution=body.restitution;
        settings.mLinearDamping=body.linear_damping;settings.mAngularDamping=body.angular_damping;
        settings.mLinearVelocity=vec(state.velocity.linear);
        settings.mAngularVelocity=vec(state.velocity.angular);
        // Keep Jolt's clamp above the core's authored bound, so a native
        // overflow cannot masquerade as an accepted speed at that bound.
        settings.mMaxLinearVelocity=2.f*c.limits.max_linear_speed;
        settings.mMaxAngularVelocity=2.f*c.limits.max_angular_speed;
        if(motion==JPH::EMotionType::Dynamic){
            settings.mOverrideMassProperties=JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass=body.mass;
        }
        auto &b=c.system.GetBodyInterface();
        const auto id=b.CreateAndAddBody(settings,motion==JPH::EMotionType::Dynamic?
            JPH::EActivation::Activate:JPH::EActivation::DontActivate);
        if(id.IsInvalid())return false;
        c.slots[slot]=id;return true;
    }catch(...){return false;}
}
bool write(void *opaque,uint32_t slot,const BodyState3D &state){
    auto &c=*static_cast<Context *>(opaque);if(!valid_slot(c,slot))return false;
    auto &b=c.system.GetBodyInterface();const auto id=c.slots[slot];
    if(b.GetMotionType(id)==JPH::EMotionType::Dynamic)
        b.SetPositionRotationAndVelocity(id,position(state.pose.translation),rotation(state.pose.rotation),
            vec(state.velocity.linear),vec(state.velocity.angular));
    else b.SetPositionAndRotation(id,position(state.pose.translation),rotation(state.pose.rotation),
            JPH::EActivation::DontActivate);
    return true;
}
bool read(void *opaque,uint32_t slot,BodyState3D *out){
    auto &c=*static_cast<Context *>(opaque);if(!out||!valid_slot(c,slot))return false;
    auto &b=c.system.GetBodyInterface();const auto id=c.slots[slot];
    JPH::RVec3 p;JPH::Quat q;JPH::Vec3 linear,angular;
    b.GetPositionAndRotation(id,p,q);b.GetLinearAndAngularVelocity(id,linear,angular);
    *out={{engine_position(p),engine_rotation(q)},{engine_vec(linear),engine_vec(angular)}};
    return true;
}
bool step(void *opaque,float seconds){
    auto &c=*static_cast<Context *>(opaque);
    bool ok=false;
#if defined(JPH_ENABLE_ASSERTS)
    native_update_active=true;
#endif
    try{
        const auto error=c.system.Update(seconds,1,&c.scratch,&c.jobs);
        ok=error==JPH::EPhysicsUpdateError::None;
        if(!ok)JPH::Trace("Jolt Update failed: status flags 0x%x",uint32_t(error));
    }catch(...){ok=false;}
#if defined(JPH_ENABLE_ASSERTS)
    native_update_active=false;
#endif
    return ok;
}
bool apply_load(void *opaque,uint32_t slot,const Load3D &load){
    auto &c=*static_cast<Context *>(opaque);if(!valid_slot(c,slot))return false;
    auto &b=c.system.GetBodyInterface();const auto id=c.slots[slot];
    if(b.GetMotionType(id)!=JPH::EMotionType::Dynamic)return false;
    b.AddForceAndTorque(id,vec(load.force),vec(load.torque));
    b.AddImpulse(id,vec(load.impulse));
    b.AddAngularImpulse(id,vec(load.angular_impulse));
    return true;
}
bool raycast(void *opaque,const Ray3D &query,BackendHit3D *out){
    if(!out)return false;
    *out={};
    auto &c=*static_cast<Context *>(opaque);
    if(query.sensors!=SensorRayMode::exclude)return false; // unsupported native sensor query
    const JPH::RRayCast ray(position(query.from),vec({query.to.x-query.from.x,query.to.y-query.from.y,query.to.z-query.from.z}));
    JPH::RayCastResult hit;
    const JPH::DefaultObjectLayerFilter filter(c.pair_filter,layer(query.group,query.mask));
    if(!c.system.GetNarrowPhaseQuery().CastRay(ray,hit,{},filter))return true;
    JPH::BodyLockRead lock(c.system.GetBodyLockInterface(),hit.mBodyID);
    if(!lock.Succeeded())return false;
    const auto &body=lock.GetBody();
    const auto slot=body.GetUserData();
    if(slot>=c.capacity||c.slots[slot]!=hit.mBodyID)return false;
    const auto point=ray.GetPointOnRay(hit.mFraction);
    *out={uint32_t(slot),hit.mFraction,engine_position(point),
        engine_vec(body.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,point)),true};
    return true;
}
}
Backend3D jolt_backend(){
    Backend3D backend{};
    backend.version=physics_backend_abi;backend.size=sizeof(Backend3D);
    backend.capabilities=physics_rays|physics_loads|physics_solver_resources;
    backend.create=create;backend.destroy=destroy;backend.add=add;backend.remove=remove;
    backend.write=write;backend.read=read;backend.step=step;backend.raycast=raycast;backend.apply_load=apply_load;
    return backend;
}
} // namespace veingine::physics
