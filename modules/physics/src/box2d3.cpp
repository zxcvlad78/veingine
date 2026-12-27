#include "veingine/physics/box2d3.hpp"
#include "veingine/threading/sync.hpp"
#include "box2d3_internal.hpp"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>

namespace veingine::physics {
namespace {
using namespace box2d3_detail;
// Box2D allocates world IDs from a process-wide registry; independent live
// worlds can step concurrently, but creation/destruction share this lock.
constinit threading::Mutex registry_mutex=VEINGINE_THREADING_MUTEX_INITIALIZER;
b2BodyType native_motion(Motion m){
    switch(m){
        case Motion::dynamic_body:return b2_dynamicBody;
        case Motion::kinematic_body:return b2_kinematicBody;
        default:return b2_staticBody;
    }
}
void destroy(void *opaque){
    auto *c=static_cast<Context *>(opaque);
    if(!c)return;
    if(B2_IS_NON_NULL(c->world)){
        threading::require_sync(threading::mutex_lock(&registry_mutex),"Box2D3 world registry");
        b2DestroyWorld(c->world);
        threading::require_sync(threading::mutex_unlock(&registry_mutex),"Box2D3 world registry");
    }
    free(c->sensor_joints);free(c->joints);free(c->contact_hits);free(c->contact_slots);free(c->sensor_hits);free(c->sensor_slots);free(c->bodies);free(c);
}
void *create(const PhysicsConfig2D &cfg){
    const auto version=b2GetVersion();
    auto def=b2DefaultWorldDef();
    // Pinned SDK constants: src/constants.h B2_LINEAR_SLOP = .005m,
    // B2_MAX_ROTATION = pi/4 per fixed step, B2_HUGE = 100000m.
    // Do not change global length scale or silently clamp authored bounds.
    constexpr float maximum_rotation=.25f*B2_PI,huge=100000.f;
    const double seconds=double(cfg.fixed_step_ns)*1e-9;
    if(version.major!=3||version.minor!=1||version.revision!=1||b2GetLengthUnitsPerMeter()!=1||
       !cfg.max_bodies||cfg.max_bodies>INT_MAX||uint64_t(cfg.max_bodies)*sizeof(b2BodyId)>SIZE_MAX||!cfg.native_substeps||cfg.native_substeps>INT_MAX||
       cfg.velocity_iterations||cfg.position_iterations||cfg.limits.min_extent<native_linear_slop||
       cfg.max_constraints>INT_MAX||uint64_t(cfg.max_constraints)*sizeof(b2JointId)>SIZE_MAX||
       cfg.limits.max_linear_speed>def.maximumLinearSpeed||cfg.limits.max_angular_speed*seconds>maximum_rotation||
       double(cfg.limits.max_position)+2*double(cfg.limits.max_extent)>=huge)return nullptr;
    auto *c=static_cast<Context *>(calloc(1,sizeof(Context)));
    if(!c)return nullptr;
    c->capacity=cfg.max_bodies;c->substeps=cfg.native_substeps;c->contact_tracking=cfg.max_contact_pairs!=0;
    c->bodies=static_cast<b2BodyId *>(calloc(c->capacity,sizeof(b2BodyId)));
    if(!c->bodies){destroy(c);return nullptr;}
    c->joint_capacity=cfg.max_constraints;
    if(c->joint_capacity){
        c->joints=static_cast<b2JointId *>(calloc(c->joint_capacity,sizeof(b2JointId)));
        if(!c->joints){destroy(c);return nullptr;}
    }
    def.gravity=native(cfg.gravity);
    // SDK default continuous collision is on; null application task callbacks
    // use one worker. No separate per-world thread pool is created.
    if(threading::mutex_lock(&registry_mutex)){destroy(c);return nullptr;}
    c->world=b2CreateWorld(&def);
    threading::require_sync(threading::mutex_unlock(&registry_mutex),"Box2D3 world registry");
    if(B2_IS_NULL(c->world)){destroy(c);return nullptr;}
    return c;
}
struct WakeQuery {b2BodyId source{};};
bool wake_candidate(b2ShapeId shape,void *opaque){
    const auto source=static_cast<const WakeQuery *>(opaque)->source;
    if(b2Shape_IsSensor(shape))return true;
    const auto body=b2Shape_GetBody(shape);
    if(!B2_ID_EQUALS(source,body)&&b2Body_GetType(body)==b2_dynamicBody&&!b2Body_IsAwake(body))
        b2Body_SetAwake(body,true);
    return true;
}
void wake_near(Context &c,b2BodyId body){
    if(!c.stepped)return;
    b2ShapeId shape{};
    if(b2Body_GetShapes(body,&shape,1)!=1||b2Shape_IsSensor(shape))return;
    const auto filter=b2Shape_GetFilter(shape);
    WakeQuery query{body};
    // Do not mutate the broadphase inside its callback: waking a sleeping
    // dynamic body changes solver sets, not its shape proxy.
    b2World_OverlapAABB(c.world,b2Shape_GetAABB(shape),{filter.categoryBits,filter.maskBits},wake_candidate,&query);
}
bool remove(void *opaque,uint32_t slot){
    auto &c=*static_cast<Context *>(opaque);
    if(!live(c,slot)||(c.joint_count&&b2Body_GetJointCount(c.bodies[slot]))||
       !remove_sensor(c,slot)||!remove_contact(c,slot))return false;
    wake_near(c,c.bodies[slot]);
    b2DestroyBody(c.bodies[slot]);c.bodies[slot]={};
    return true;
}
bool positive_finite(float v){return isfinite(v)&&v>0;}
bool usable_mass(const b2MassData &m){
    return positive_finite(m.mass)&&isfinite(1.f/m.mass)&&
        positive_finite(m.rotationalInertia)&&isfinite(1.f/m.rotationalInertia)&&
        isfinite(m.center.x)&&isfinite(m.center.y);
}
bool add(void *opaque,uint32_t slot,const RigidBody2D &b,const Collider2D &s,const BodyState2D &state,bool sensor){
    auto &c=*static_cast<Context *>(opaque);
    if(slot>=c.capacity||live(c,slot)||!rigid_body2d_valid(b)||!collider2d_valid(s)||
       (s.shape!=Shape2D::box&&s.shape!=Shape2D::circle))return false;
    const bool dynamic=b.motion==Motion::dynamic_body;
    const bool box=s.shape==Shape2D::box;
    const b2Polygon rectangle=box?b2MakeBox(s.dimensions.x,s.dimensions.y):b2Polygon{};
    const b2Circle circle{{},s.dimensions.x};
    auto shape_def=b2DefaultShapeDef();
    shape_def.density=0;
    if(dynamic){
        const auto unit=box?b2ComputePolygonMass(&rectangle,1):b2ComputeCircleMass(&circle,1);
        if(!usable_mass(unit))return false;
        const double density=double(b.mass)/unit.mass;
        if(!isfinite(density)||density<FLT_MIN||density>FLT_MAX)return false;
        shape_def.density=float(density);
        const auto actual=box?b2ComputePolygonMass(&rectangle,shape_def.density):b2ComputeCircleMass(&circle,shape_def.density);
        if(!usable_mass(actual)||fabsf(actual.mass-b.mass)>b.mass*1e-4f)return false;
    }
    const bool track_solid=c.contact_tracking&&dynamic&&!sensor;
    if((sensor&&!reserve_sensor(c))||(track_solid&&!reserve_contact(c)))return false;
    shape_def.isSensor=sensor;
    // 3.1.1 requires events enabled on BOTH the sensing shape and its
    // visitor. A later sensor can observe an already admitted solid.
    shape_def.enableSensorEvents=true;
    if(sensor)shape_def.userData=reinterpret_cast<void *>(uintptr_t(c.sensor_count)+1);
    else if(track_solid)shape_def.userData=reinterpret_cast<void *>(uintptr_t(c.contact_count)+1);
    shape_def.material.friction=b.friction;shape_def.material.restitution=b.restitution;
    shape_def.filter.categoryBits=b.group;shape_def.filter.maskBits=b.mask;
    auto body_def=b2DefaultBodyDef();
    body_def.type=native_motion(b.motion);body_def.position=native(state.pose.position);
    body_def.rotation=b2MakeRot(state.pose.angle);
    body_def.linearDamping=b.linear_damping;body_def.angularDamping=b.angular_damping;
    body_def.userData=reinterpret_cast<void *>(uintptr_t(slot)+1);
    const auto body=b2CreateBody(c.world,&body_def);
    if(B2_IS_NULL(body))return false;
    const auto shape=box?b2CreatePolygonShape(body,&shape_def,&rectangle):b2CreateCircleShape(body,&shape_def,&circle);
    if(B2_IS_NULL(shape)||(dynamic&&(!positive_finite(b2Body_GetMass(body))||!positive_finite(b2Body_GetRotationalInertia(body))))){
        b2DestroyBody(body);return false;
    }
    if(b.motion!=Motion::static_body){
        b2Body_SetLinearVelocity(body,native(state.velocity.linear));
        b2Body_SetAngularVelocity(body,state.velocity.angular);
    }
    c.bodies[slot]=body;
    if(sensor)c.sensor_slots[c.sensor_count++]=slot;
    else if(track_solid)c.contact_slots[c.contact_count++]=slot;
    wake_near(c,body);
    return true;
}
bool write(void *opaque,uint32_t slot,const BodyState2D &state,uint32_t changes){
    auto &c=*static_cast<Context *>(opaque);
    if(!live(c,slot))return false;
    const auto body=c.bodies[slot];
    const auto old=b2Body_GetTransform(body);
    const auto p=(changes&physics2d_write_position)?native(state.pose.position):old.p;
    const auto q=(changes&physics2d_write_rotation)?b2MakeRot(state.pose.angle):old.q;
    const bool moved=p.x!=old.p.x||p.y!=old.p.y||q.c!=old.q.c||q.s!=old.q.s;
    if(moved){wake_near(c,body);b2Body_SetTransform(body,p,q);wake_near(c,body);}
    if(b2Body_GetType(body)!=b2_staticBody){
        if(moved)b2Body_SetAwake(body,true);
        if(changes&physics2d_write_velocity){
            b2Body_SetLinearVelocity(body,native(state.velocity.linear));
            b2Body_SetAngularVelocity(body,state.velocity.angular);
        }
    }
    return true;
}
bool read(void *opaque,uint32_t slot,BodyState2D *out){
    auto &c=*static_cast<Context *>(opaque);
    if(!live(c,slot)||!out)return false;
    const auto body=c.bodies[slot];
    const auto transform=b2Body_GetTransform(body);
    *out={{engine(transform.p),b2Rot_GetAngle(transform.q)},
        {engine(b2Body_GetLinearVelocity(body)),b2Body_GetAngularVelocity(body)}};
    return true;
}
bool step(void *opaque,float seconds){
    auto &c=*static_cast<Context *>(opaque);
    b2World_Step(c.world,seconds,int(c.substeps));c.stepped=true;return true;
}
bool apply(void *opaque,uint32_t slot,const Load2D &l){
    auto &c=*static_cast<Context *>(opaque);
    if(!live(c,slot)||b2Body_GetType(c.bodies[slot])!=b2_dynamicBody)return false;
    const auto b=c.bodies[slot];
    if(l.force.x||l.force.y)b2Body_ApplyForceToCenter(b,native(l.force),true);
    if(l.torque)b2Body_ApplyTorque(b,l.torque,true);
    if(l.impulse.x||l.impulse.y)b2Body_ApplyLinearImpulseToCenter(b,native(l.impulse),true);
    if(l.angular_impulse)b2Body_ApplyAngularImpulse(b,l.angular_impulse,true);
    return true;
}
bool configure_ccd(void *opaque,uint32_t slot,bool enabled){
    auto &c=*static_cast<Context *>(opaque);
    if(!live(c,slot))return false;
    if(enabled){
        b2ShapeId shape{};
        if(b2Body_GetType(c.bodies[slot])!=b2_dynamicBody||b2Body_GetShapes(c.bodies[slot],&shape,1)!=1||
           b2Shape_IsSensor(shape))return false;
    }
    if(b2Body_IsBullet(c.bodies[slot])!=enabled)b2Body_SetBullet(c.bodies[slot],enabled);
    return true;
}

}
Backend2D box2d3_backend(){
    Backend2D b{};
    b.version=physics_backend2d_abi;b.size=sizeof(b);
    b.capabilities=physics2d_substep_solver|physics2d_rays|physics2d_loads|physics2d_ccd|physics2d_sweeps|physics2d_volume_queries|physics2d_sensors|physics2d_contacts|physics2d_constraints;
    b.create=create;b.destroy=destroy;b.add=add;b.remove=remove;b.write=write;b.read=read;b.step=step;
    b.raycast=box2d3_detail::raycast;b.apply_load=apply;b.configure_ccd=configure_ccd;
    b.overlaps=box2d3_detail::overlaps;b.contacts=box2d3_detail::contacts;
    b.add_constraint=box2d3_detail::add_constraint;b.remove_constraint=box2d3_detail::remove_constraint;
    b.sweep=box2d3_detail::sweep;b.query_overlap=box2d3_detail::query_overlap;
    return b;
}
} // namespace veingine::physics
