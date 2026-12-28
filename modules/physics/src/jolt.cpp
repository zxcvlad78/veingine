#include "jolt_internal.hpp"
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include "veingine/threading/sync.hpp"
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

namespace veingine::physics {
namespace {
using namespace jolt_detail;
static_assert(JPH_VERSION_MAJOR==5&&JPH_VERSION_MINOR==7&&JPH_VERSION_PATCH==0,
    "This adapter is verified with Jolt 5.7.0; validate upgrades explicitly");
static_assert(sizeof(JPH::ObjectLayer)==sizeof(uint64_t),
    "Veingine requires Jolt configured with OBJECT_LAYER_BITS=64");

constinit threading::Mutex runtime_mutex=VEINGINE_THREADING_MUTEX_INITIALIZER;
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
    if(threading::mutex_lock(&runtime_mutex))return false;
    bool ok=false;
    if(runtime_users!=UINT32_MAX){
        if(runtime_users){
            threading::require_sync(JPH::Factory::sInstance?0:EINVAL,"Jolt runtime ownership");
            ++runtime_users;ok=true;
        }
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
    threading::require_sync(threading::mutex_unlock(&runtime_mutex),"Jolt runtime");
    return ok;
}
void release_runtime(){
    threading::require_sync(threading::mutex_lock(&runtime_mutex),"Jolt runtime");
    threading::require_sync(runtime_users&&JPH::Factory::sInstance?0:EINVAL,"Jolt runtime ownership");
    if(!--runtime_users){
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance=nullptr;
        restore_diagnostics();
    }
    threading::require_sync(threading::mutex_unlock(&runtime_mutex),"Jolt runtime");
}


// The native Body user-data low word remains the root slot; the upper
// word is a one-based dense sensor index. The optional list grows only
// with actual sensors, not the full configured rigid-body capacity.
bool reserve_sensor(Context &c){
    if(c.sensor_count<c.sensor_capacity)return true;
    if(c.sensor_count>=c.capacity)return false;
    const uint32_t next=c.sensor_capacity?(c.sensor_capacity>c.capacity/2?c.capacity:2*c.sensor_capacity):1u;
    auto *slots=static_cast<uint32_t *>(realloc(c.sensor_slots,size_t(next)*sizeof(uint32_t)));
    if(!slots)return false;
    c.sensor_slots=slots;c.sensor_capacity=next;return true;
}
void remove_sensor(Context &c,uint32_t slot){
    if(!c.sensor_count)return;
    auto &b=c.system.GetBodyInterface();
    const auto packed=b.GetUserData(c.slots[slot]);
    const uint32_t index=uint32_t(packed>>32);
    if(!index)return;
    if(index>c.sensor_count||c.sensor_slots[index-1]!=slot){c.failed=true;return;}
    const auto moved=c.sensor_slots[--c.sensor_count];
    if(moved!=slot){
        if(!valid_slot(c,moved)){c.failed=true;return;}
        c.sensor_slots[index-1]=moved;
        b.SetUserData(c.slots[moved],(uint64_t(index)<<32)|moved);
    }
}
void release_body(Context &c,uint32_t slot){
    if(slot>=c.capacity||c.slots[slot].IsInvalid())return;
    auto &b=c.system.GetBodyInterface();
    remove_sensor(c,slot);
    b.RemoveBody(c.slots[slot]);
    b.DestroyBody(c.slots[slot]);
    release_compound_body(c,slot);
    release_mesh_body(c,slot);
    c.slots[slot]=JPH::BodyID();
}
void remove(void *opaque,uint32_t slot){
    auto &c=*static_cast<Context *>(opaque);
    if(!valid_slot(c,slot))return;
    // Retire installed bodies without disturbing unrelated staged adds.
    // If a raw caller removes a pending ID, finalize its batch once before
    // removing it so the staging list can never retain a stale generation.
    // Core retires old bodies before queuing new ones on every fixed tick.
    if(!c.failed&&c.pending_count&&!c.system.GetBodyInterface().IsAdded(c.slots[slot])&&
        !flush_bodies(c))c.failed=true;
    if(!c.failed&&!wake_neighbours(c,slot))c.failed=true;
    release_body(c,slot);
}
void destroy(void *opaque){
    if(!opaque)return;
    auto *c=static_cast<Context *>(opaque);
    destroy_joints(*c);
    // Never install pending bodies merely to destroy a faulted world.
    for(uint32_t i=0;i<c->capacity;++i)release_body(*c,i);
    destroy_compounds(*c);
    destroy_meshes(*c);
    delete[] c->pending_dynamic;delete[] c->pending_bodies;
    auto *slots=c->slots;
    free(c->sensor_slots);
    destroy_jobs(*c);delete c;delete[] slots;
    release_runtime();
}
void *create(const PhysicsConfig &cfg){
    const auto &r=cfg.solver_resources;
    // The SDK packs pair/manifold cache allocations into a 32-bit size.
    // Bound the combined worst case before entering its clamping paths.
    constexpr uint64_t pair_upper_bytes=UINT32_MAX/JPH::PhysicsSystem::cMaxBodyPairsLimit+1ULL;
    const uint64_t cache_upper=uint64_t(r.max_body_pairs)*pair_upper_bytes+
        uint64_t(r.max_contact_constraints)*JPH::ContactConstraintManager::cMaxConstraintSize;
    if(cache_upper>UINT32_MAX||!linear_cast_config_valid(cfg.linear_cast)||cfg.ccd_allowed_penetration)return nullptr;
    if((cfg.mesh_colliders.max_triangles&&cfg.mesh_colliders.triangle_surface!=TriangleSurface3D::front_faces)||
       cfg.mesh_colliders.triangle_edge_distance||cfg.mesh_colliders.triangle_weld_distance||
       !cfg.max_bodies||cfg.max_bodies>JPH::PhysicsSystem::cMaxBodiesLimit||
       r.max_body_pairs<4||r.max_contact_constraints<4||!r.scratch_bytes||
       r.max_body_pairs>JPH::PhysicsSystem::cMaxBodyPairsLimit||
       r.max_contact_constraints>JPH::PhysicsSystem::cMaxContactConstraintsLimit||
       r.scratch_bytes>UINT32_MAX/4||double(cfg.limits.max_angular_speed)*2.0>=sqrt(double(FLT_MAX))||!acquire_runtime())return nullptr;
    JPH::BodyID *slots=nullptr;
    Context *c=nullptr;
    try{
        slots=new JPH::BodyID[cfg.max_bodies];
        c=new Context{.capacity=cfg.max_bodies,.slots=slots,.front_face_triangles=cfg.mesh_colliders.max_triangles!=0,.limits=cfg.limits,
            .scratch=JPH::TempAllocatorImplWithMallocFallback(r.scratch_bytes)};
        if(!create_jobs(*c,cfg.job_pool)){delete c;delete[] slots;release_runtime();return nullptr;}
        c->system.Init(cfg.max_bodies,0,r.max_body_pairs,r.max_contact_constraints,
            c->broad_layers,c->broad_filter,c->pair_filter);
        auto settings=c->system.GetPhysicsSettings();
        settings.mNumVelocitySteps=cfg.solver_iterations;
        settings.mNumPositionSteps=cfg.solver_iterations;
        if(cfg.linear_cast.threshold_fraction>0){
            settings.mLinearCastThreshold=cfg.linear_cast.threshold_fraction;
            settings.mLinearCastMaxPenetration=cfg.linear_cast.max_penetration_fraction;
            c->linear_cast_enabled=true;
        }
        c->system.SetPhysicsSettings(settings);
        c->system.SetGravity(vec(cfg.gravity));
        if(c->front_face_triangles)c->system.SetSimCollideBodyVsBody(collide_mesh);
        if(!create_meshes(*c,cfg.mesh_colliders)||!create_compounds(*c,cfg.compounds)||!create_joints(*c,cfg.max_constraints)){
            destroy_joints(*c);destroy_compounds(*c);destroy_meshes(*c);destroy_jobs(*c);delete c;delete[] slots;release_runtime();return nullptr;
        }
        return c;
    }catch(...){
        if(c)destroy_jobs(*c);
        delete c;delete[] slots;release_runtime();return nullptr;
    }
}
bool reserve_ids(JPH::BodyID *&ids,uint32_t &capacity,uint32_t count,uint32_t limit){
    if(count<capacity)return true;
    if(capacity>=limit)return false;
    const auto next=capacity?(capacity>limit/2?limit:2*capacity):1u;
    auto *larger=new JPH::BodyID[next];
    for(uint32_t i=0;i<count;++i)larger[i]=ids[i];
    delete[] ids;ids=larger;capacity=next;return true;
}
bool add_internal(Context &c,uint32_t slot,const RigidBody3D &body,const JPH::Shape *native_shape,
                       const BodyState3D &state,bool sensor){
    if(c.failed||slot>=c.capacity||valid_slot(c,slot)||!native_shape||!rigid_body_valid(body)||(sensor&&!reserve_sensor(c)))return false;
    try{
        if(!reserve_ids(c.pending_bodies,c.pending_capacity,c.pending_count,c.capacity))return false;
        const auto motion=body.motion==Motion3D::dynamic_body?JPH::EMotionType::Dynamic:
            body.motion==Motion3D::kinematic_body?JPH::EMotionType::Kinematic:JPH::EMotionType::Static;
        if(motion==JPH::EMotionType::Dynamic&&
            !reserve_ids(c.pending_dynamic,c.pending_dynamic_capacity,c.pending_dynamic_count,c.capacity))return false;
        JPH::BodyCreationSettings settings(native_shape,position(state.pose.translation),
            rotation(state.pose.rotation),motion,layer(body.group,body.mask));
        settings.mUserData=uint64_t(slot)|(sensor?(uint64_t(c.sensor_count+1)<<32):0);
        settings.mIsSensor=sensor;
        // Only actual solid triangle meshes opt into the SDK's enhanced
        // internal-edge collector (the flag is bilateral). Primitive/hull
        // pairs retain the cheaper ordinary narrow phase.
        settings.mEnhancedInternalEdgeRemoval=!sensor&&native_shape->GetType()==JPH::EShapeType::Mesh;
        settings.mCollisionGroup=linked_group(c,slot);
        settings.mFriction=body.friction;settings.mRestitution=body.restitution;
        settings.mLinearDamping=body.linear_damping;settings.mAngularDamping=body.angular_damping;
        // Keep Jolt's clamp above the core's authored bound, so a native
        // overflow cannot masquerade as an accepted speed at that bound.
        settings.mMaxLinearVelocity=2.f*c.limits.max_linear_speed;
        settings.mMaxAngularVelocity=2.f*c.limits.max_angular_speed;
        if(motion==JPH::EMotionType::Dynamic){
            settings.mLinearVelocity=vec(state.velocity.linear);
            settings.mAngularVelocity=vec(state.velocity.angular);
            settings.mOverrideMassProperties=JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass=body.mass;
        }
        auto &b=c.system.GetBodyInterface();
        const auto *created=b.CreateBody(settings);
        if(!created)return false;
        const auto id=created->GetID();c.slots[slot]=id;
        // Jolt slots exist immediately; no query or solve may see a partial
        // broadphase. Initial kinematic/static bodies must stay inactive.
        c.pending_bodies[c.pending_count++]=id;
        if(motion==JPH::EMotionType::Dynamic)c.pending_dynamic[c.pending_dynamic_count++]=id;
        if(sensor)c.sensor_slots[c.sensor_count++]=slot;
        return true;
    }catch(...){return false;}
}
bool add(void *opaque,uint32_t slot,const RigidBody3D &body,const Collider3D &collider,
         const BodyState3D &state,bool sensor){
    auto &c=*static_cast<Context *>(opaque);
    if(c.failed||slot>=c.capacity||valid_slot(c,slot)||!physics_body_valid(body,collider))return false;
    try{
        JPH::RefConst<JPH::Shape> shape;
        if(!primitive(collider,[&]<class S>(auto... args){shape=new S(args...);return true;}))return false;
        return add_internal(c,slot,body,shape.GetPtr(),state,sensor);
    }catch(...){return false;}
}
bool write(void *opaque,uint32_t slot,const BodyState3D &state){
    auto &c=*static_cast<Context *>(opaque);if(c.failed||!valid_slot(c,slot))return false;
    auto &b=c.system.GetBodyInterface();const auto id=c.slots[slot];
    const auto target=position(state.pose.translation);const auto target_rotation=rotation(state.pose.rotation);
    JPH::RVec3 old_position;JPH::Quat old_rotation;
    b.GetPositionAndRotation(id,old_position,old_rotation);
    const bool moved=old_position!=target||!(old_rotation==target_rotation);
    if(moved&&!wake_neighbours(c,slot))return false;
    if(b.GetMotionType(id)==JPH::EMotionType::Dynamic){
        if(moved){
            b.SetPositionRotationAndVelocity(id,target,target_rotation,vec(state.velocity.linear),vec(state.velocity.angular));
            // Jolt's combined setter activates only for nonzero velocity.
            // A sleeping body teleported off support at zero velocity must
            // also resume gravity. Staged bodies activate during flush.
            if(b.IsAdded(id)&&!b.IsActive(id))b.ActivateBody(id);
        }else b.SetLinearAndAngularVelocity(id,vec(state.velocity.linear),vec(state.velocity.angular));
    }else if(moved)b.SetPositionAndRotation(id,target,target_rotation,JPH::EActivation::DontActivate);
    // Velocity-only writes do not edit geometry or query its broadphase.
    return !moved||wake_neighbours(c,slot);
}
bool read(void *opaque,uint32_t slot,BodyState3D *out){
    auto &c=*static_cast<Context *>(opaque);if(c.failed||!out||!valid_slot(c,slot))return false;
    // One coherent native snapshot under one read lock. A staged body
    // exists before broadphase insertion, so only lock success is required.
    const JPH::BodyLockRead lock(c.system.GetBodyLockInterface(),c.slots[slot]);
    if(!lock.Succeeded())return false;
    const auto &body=lock.GetBody();
    *out={{engine_position(body.GetPosition()),engine_rotation(body.GetRotation())},
          {engine_vec(body.GetLinearVelocity()),engine_vec(body.GetAngularVelocity())}};
    return true;
}
bool step(void *opaque,float seconds){
    auto &c=*static_cast<Context *>(opaque);
    if(!claim_step(c)||!flush_bodies(c)||!flush_joints(c))return false;
    // Pinned Jolt Update creates no jobs when both native active body
    // counts are zero and there are no step listeners (this adapter never
    // registers one). Observe after body/joint synchronization and loads,
    // not before wakeups. FrameSync only discards old broadphase nodes.
    // Keep calling Update for native maintenance even when no helpers run.
    if(c.shared_jobs&&(c.system.GetNumActiveBodies(JPH::EBodyType::RigidBody)||
        c.system.GetNumActiveBodies(JPH::EBodyType::SoftBody))&&!start_jobs(c))return false;
    bool ok=false;
#if defined(JPH_ENABLE_ASSERTS)
    native_update_active=true;
#endif
    try{
        const auto error=c.system.Update(seconds,1,&c.scratch,c.jobs);
        ok=error==JPH::EPhysicsUpdateError::None;
        if(ok)c.has_stepped=true;
        if(!ok)JPH::Trace("Jolt Update failed: status flags 0x%x",uint32_t(error));
    }catch(...){
        // A shared native dependency graph cannot be abandoned while peers
        // may still reference the native Update stack and solver locks.
        if(c.shared_jobs)threading::require_sync(ECANCELED,"Jolt shared native Update exception");
        ok=false;
    }
    join_jobs(c);
#if defined(JPH_ENABLE_ASSERTS)
    native_update_active=false;
#endif
    return ok;
}
bool apply_load(void *opaque,uint32_t slot,const Load3D &load){
    auto &c=*static_cast<Context *>(opaque);if(c.failed||!valid_slot(c,slot))return false;
    auto &b=c.system.GetBodyInterface();const auto id=c.slots[slot];
    if(b.GetMotionType(id)!=JPH::EMotionType::Dynamic||!flush_bodies(c))return false;
    b.AddForceAndTorque(id,vec(load.force),vec(load.torque));
    b.AddImpulse(id,vec(load.impulse));
    b.AddAngularImpulse(id,vec(load.angular_impulse));
    return true;
}

}
namespace jolt_detail {
bool add_native_body(Context &c,uint32_t slot,const RigidBody3D &body,const JPH::Shape *shape,const BodyState3D &state,bool sensor){
    return add_internal(c,slot,body,shape,state,sensor);
}
bool flush_bodies(Context &c){
    if(c.failed)return false;
    if(!c.pending_count)return true;
    auto &b=c.system.GetBodyInterface();
    try{
        if(c.pending_count==1)b.AddBody(c.pending_bodies[0],c.pending_dynamic_count?JPH::EActivation::Activate:JPH::EActivation::DontActivate);
        else{
            // Build one tree for all new geometry. The SDK permutes IDs
            // in the insertion array; activate only dynamic bodies in
            // original creation order to preserve warm solver locality.
            const auto state=b.AddBodiesPrepare(c.pending_bodies,int(c.pending_count));
            b.AddBodiesFinalize(c.pending_bodies,int(c.pending_count),state,JPH::EActivation::DontActivate);
            if(c.pending_dynamic_count)b.ActivateBodies(c.pending_dynamic,int(c.pending_dynamic_count));
        }
        if(c.has_stepped)for(uint32_t i=0;i<c.pending_count;++i){
            const auto slot=uint32_t(b.GetUserData(c.pending_bodies[i]));
            if(!wake_neighbours(c,slot)){c.failed=true;return false;}
        }
        c.pending_count=0;c.pending_dynamic_count=0;
        return true;
    }catch(...){c.failed=true;return false;}
}
}
Backend3D jolt_backend(){
    using namespace jolt_detail;
    Backend3D backend{};
    backend.version=physics_backend_abi;backend.size=sizeof(Backend3D);
    backend.capabilities=physics_rays|physics_loads|physics_solver_resources|physics_sweeps|physics_volume_queries|physics_sensors|physics_constraints|physics_convex_mesh_zero_margin|physics_triangle_front_faces|physics_compound|physics_ccd_linear_cast|physics_shared_jobs;
    backend.create=create;backend.destroy=destroy;backend.add=add;backend.remove=remove;
    backend.write=write;backend.read=read;backend.step=step;backend.raycast=raycast;backend.apply_load=apply_load;
    backend.sweep=sweep;backend.query_overlap=query_overlap;backend.overlaps=overlaps;
    backend.add_constraint=add_constraint;backend.remove_constraint=remove_constraint;
    backend.add_mesh=add_mesh;backend.prepare_mesh=prepare_mesh;backend.discard_prepared_meshes=discard_prepared_meshes;
    backend.add_compound=add_compound;backend.prepare_compound=prepare_compound;
    backend.add_prepared_compound=add_prepared_compound;backend.discard_prepared_compounds=discard_prepared_compounds;
    backend.configure_linear_cast=configure_linear_cast;
    backend.begin_step=begin_step;backend.end_step=end_step;
    return backend;
}
} // namespace veingine::physics
