#include "veingine/physics/box2d3.hpp"
#include "veingine/threading/sync.hpp"
#include "box2d3_internal.hpp"
#include "compound_cache.hpp"
#include "world2d_internal.hpp"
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
void destroy(void *opaque){
    auto *c=static_cast<Context *>(opaque);
    if(!c)return;
    if(B2_IS_NON_NULL(c->world)){
        threading::require_sync(threading::mutex_lock(&registry_mutex),"Box2D3 world registry");
        b2DestroyWorld(c->world);
        threading::require_sync(threading::mutex_unlock(&registry_mutex),"Box2D3 world registry");
    }
    destroy_jobs(*c);
    free(c->chain_points);free(c->seen_slots);free(c->shape_scratch);free(c->geometry_scratch);free(c->sensor_joints);free(c->joints);free(c->contact_hits);free(c->contact_slots);free(c->sensor_hits);free(c->sensor_slots);free(c->bodies);free(c);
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
       !cfg.max_bodies||cfg.max_bodies>UINT32_MAX/4||uint64_t(cfg.max_bodies)*sizeof(b2BodyId)>SIZE_MAX||!cfg.native_substeps||cfg.native_substeps>INT_MAX||
       cfg.velocity_iterations||cfg.position_iterations||cfg.limits.min_extent<native_linear_slop||
       !detail::compound_config_valid(cfg.compounds,cfg.max_bodies)||!detail::chain_config_valid2(cfg.chains,cfg.max_bodies)||
       cfg.chains.max_vertices>uint32_t(INT_MAX)-2||
       uint64_t(cfg.max_bodies)+cfg.compounds.max_children+cfg.chains.max_segments>INT_MAX||cfg.max_constraints>INT_MAX||uint64_t(cfg.max_constraints)*sizeof(b2JointId)>SIZE_MAX||
       cfg.limits.max_linear_speed>def.maximumLinearSpeed||cfg.limits.max_angular_speed*seconds>maximum_rotation||
       double(cfg.limits.max_position)+2*double(cfg.limits.max_extent)>=huge)return nullptr;
    auto *c=static_cast<Context *>(calloc(1,sizeof(Context)));
    if(!c)return nullptr;
    if(!configure_jobs(*c,cfg.job_pool,def)){destroy(c);return nullptr;}
    c->capacity=cfg.max_bodies;c->substeps=cfg.native_substeps;c->min_extent=cfg.limits.min_extent;c->max_extent=cfg.limits.max_extent;c->contact_tracking=cfg.max_contact_pairs!=0;
    c->compounds=cfg.compounds;c->shape_budget=cfg.max_bodies+cfg.compounds.max_children+cfg.chains.max_segments;
    c->chain_root_limit=cfg.chains.max_chains;c->chain_vertex_limit=cfg.chains.max_vertices;c->chain_segment_limit=cfg.chains.max_segments;
    c->bodies=static_cast<b2BodyId *>(calloc(c->capacity,sizeof(b2BodyId)));
    if(!c->bodies){destroy(c);return nullptr;}
    c->joint_capacity=cfg.max_constraints;
    if(c->joint_capacity){
        c->joints=static_cast<b2JointId *>(calloc(c->joint_capacity,sizeof(b2JointId)));
        if(!c->joints){destroy(c);return nullptr;}
    }
    def.gravity=native(cfg.gravity);
    // Default callbacks use one worker. Opt-in jobs borrow the existing
    // persistent host pool; no separate per-world thread pool is created.
    if(threading::mutex_lock(&registry_mutex)){destroy(c);return nullptr;}
    c->world=b2CreateWorld(&def);
    threading::require_sync(threading::mutex_unlock(&registry_mutex),"Box2D3 world registry");
    if(B2_IS_NULL(c->world)){destroy(c);return nullptr;}
    return c;
}
bool remove(void *opaque,uint32_t slot){
    auto &c=*static_cast<Context *>(opaque);
    if(!live(c,slot)||(c.joint_count&&b2Body_GetJointCount(c.bodies[slot])))return false;
    const auto body=c.bodies[slot];
    const auto kind=root_kind(body);
    const int shapes=kind==RootKind::primitive?1:b2Body_GetShapeCount(body);
    if(shapes<=0||(shapes>1&&!c.multi_shape_bodies)||
       (kind==RootKind::compound&&(!c.compound_roots||uint32_t(shapes)>c.compound_children))||
       (kind==RootKind::chain&&(!c.chain_roots||uint32_t(shapes)>c.chain_segments)))return false;
    if(!remove_sensor(c,slot)||!remove_contact(c,slot))return false;
    wake_near(c,body);
    b2DestroyBody(body);c.bodies[slot]={};
    if(kind==RootKind::compound){--c.compound_roots;c.compound_children-=uint32_t(shapes);}
    if(kind==RootKind::chain){--c.chain_roots;c.chain_segments-=uint32_t(shapes);}
    if(shapes>1)--c.multi_shape_bodies;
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
    if(!jobs_ready(c))return false;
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
    b.capabilities=physics2d_substep_solver|physics2d_rays|physics2d_loads|physics2d_ccd|physics2d_sweeps|physics2d_volume_queries|physics2d_sensors|physics2d_contacts|physics2d_constraints|physics2d_edges|physics2d_polygons|physics2d_compound|physics2d_chains|physics2d_contact_pairs|physics2d_shared_jobs;
    b.create=create;b.destroy=destroy;b.add=box2d3_detail::add;b.add_polygon=box2d3_detail::add_polygon;b.add_compound=box2d3_detail::add_compound;b.add_chain=box2d3_detail::add_chain;b.remove=remove;b.write=write;b.read=read;b.step=step;
    b.raycast=box2d3_detail::raycast;b.apply_load=apply;b.configure_ccd=configure_ccd;
    b.overlaps=box2d3_detail::overlaps;b.contacts=box2d3_detail::contacts;b.contact_pairs=box2d3_detail::contact_pairs;
    b.add_constraint=box2d3_detail::add_constraint;b.remove_constraint=box2d3_detail::remove_constraint;
    b.sweep=box2d3_detail::sweep;b.query_overlap=box2d3_detail::query_overlap;
    b.begin_step=box2d3_detail::begin_step;b.end_step=box2d3_detail::end_step;
    return b;
}
} // namespace veingine::physics
