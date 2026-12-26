#include "world_internal.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <limits.h>

namespace veingine::physics {
namespace detail {
namespace {
bool positive(float v){return isfinite(v)&&v>0;}
bool nonnegative(float v){return isfinite(v)&&v>=0;}
bool bounded(scene::Vec3 v,float bound){
    return finite(v)&&fabsf(v.x)<=bound&&fabsf(v.y)<=bound&&fabsf(v.z)<=bound;
}
bool speed_bounded(scene::Vec3 v,float bound){
    return finite(v)&&double(v.x)*v.x+double(v.y)*v.y+double(v.z)*v.z<=double(bound)*bound;
}
bool extent(float v,const PhysicsLimits3D &l){return v>=l.min_extent&&v<=l.max_extent;}
}
bool config_valid(const PhysicsConfig &cfg) {
    const auto &l=cfg.limits;
    if(!cfg.max_bodies||!cfg.fixed_step_ns||cfg.fixed_step_ns>1000000000ULL||!cfg.solver_iterations||
       cfg.solver_iterations>INT_MAX||!positive(l.max_position)||!positive(l.min_extent)||
       !positive(l.max_extent)||l.min_extent>l.max_extent||!positive(l.min_mass)||
       !positive(l.max_mass)||l.min_mass>l.max_mass||!positive(l.max_linear_speed)||
       !positive(l.max_angular_speed)||!positive(l.max_acceleration)||!positive(l.max_friction)||
       !speed_bounded(cfg.gravity,l.max_acceleration)||!nonnegative(l.max_force)||
       !nonnegative(l.max_torque)||!nonnegative(l.max_impulse)||!nonnegative(l.max_angular_impulse)||
       !nonnegative(cfg.contact_release_distance)||cfg.contact_release_distance>l.max_extent||
       (!cfg.max_contact_pairs&&cfg.contact_release_distance!=0)||
       (cfg.max_constraints? !positive(cfg.max_constraint_anchor):cfg.max_constraint_anchor!=0)||
       (cfg.mesh_colliders.max_shapes?
          (!cfg.mesh_colliders.server||!cfg.mesh_colliders.type.owner||!cfg.mesh_colliders.type.index||
           cfg.mesh_colliders.max_vertices<(cfg.mesh_colliders.max_triangles?3u:4u)||cfg.mesh_colliders.max_vertices>uint32_t(INT_MAX)||
           cfg.mesh_colliders.max_shapes>UINT32_MAX/4||uint64_t(cfg.mesh_colliders.max_shapes)>uint64_t(cfg.max_bodies)+cfg.compounds.max_children||cfg.mesh_colliders.max_triangles>uint32_t(INT_MAX/3)):
          (cfg.mesh_colliders.server||cfg.mesh_colliders.type.owner||cfg.mesh_colliders.type.index||cfg.mesh_colliders.max_vertices||cfg.mesh_colliders.max_triangles))||
       !nonnegative(cfg.mesh_colliders.triangle_edge_distance)||!nonnegative(cfg.mesh_colliders.triangle_weld_distance)||
       (bool(cfg.mesh_colliders.triangle_edge_distance)!=bool(cfg.mesh_colliders.triangle_weld_distance))||
       (cfg.mesh_colliders.triangle_edge_distance&&(!cfg.mesh_colliders.max_triangles||
        cfg.mesh_colliders.triangle_edge_distance>l.max_extent||cfg.mesh_colliders.triangle_weld_distance>l.min_extent||
        double(cfg.mesh_colliders.triangle_weld_distance)*cfg.mesh_colliders.triangle_weld_distance<FLT_MIN))||
       (cfg.compounds.max_compounds?(!cfg.compounds.max_children||!cfg.compounds.max_children_per_body||
        cfg.compounds.max_compounds>cfg.max_bodies||cfg.compounds.max_children>UINT32_MAX/4||cfg.compounds.max_children_per_body>cfg.compounds.max_children||
        cfg.compounds.max_children_per_body>uint32_t(INT_MAX)):
        (cfg.compounds.max_children||cfg.compounds.max_children_per_body))||
       (cfg.solver_partition!=SolverPartition3D::backend_default&&
        (cfg.solver_partition!=SolverPartition3D::single_batch_with_constraints||!cfg.max_constraints)))return false;
    // Leave room for representative squared distance/inertia calculations
    // and their inverses in a float backend. This is not a solver guarantee.
    const double extent_max=l.max_extent,extent_min=l.min_extent;
    const double span=2*double(l.max_position)+4*extent_max+2*double(l.max_linear_speed)+double(l.max_acceleration)+4*double(cfg.max_constraint_anchor);
    // Conservative representability bounds for combined one-tick loads,
    // small mass and small principal inertia. Real solver results still
    // have to pass the configured velocity/position bounds.
    const double seconds=double(cfg.fixed_step_ns)*1e-9;
    const double linear=(l.max_force*seconds+l.max_impulse)/l.min_mass;
    const double angular=(l.max_torque*seconds+l.max_angular_impulse)/(double(l.min_mass)*extent_min*extent_min/16);
    const double raw_linear=double(l.max_force)+l.max_impulse,raw_angular=double(l.max_torque)+l.max_angular_impulse;
    return span*span<FLT_MAX&&linear*linear<FLT_MAX&&angular*angular<FLT_MAX&&
           raw_linear*raw_linear<FLT_MAX&&raw_angular*raw_angular<FLT_MAX&&
           double(l.max_mass)*extent_max*extent_max*16<FLT_MAX&&
           double(l.min_mass)*extent_min*extent_min/16>FLT_MIN&&
           double(l.max_angular_speed)*l.max_angular_speed<FLT_MAX&&double(l.max_friction)*l.max_friction<FLT_MAX&&
           double(l.max_mass)/l.min_mass<FLT_MAX&&1./l.min_mass<FLT_MAX&&1./l.min_extent<FLT_MAX;
}
namespace {
bool collider_limits(const PhysicsConfig &cfg,const Collider3D &c){
    const auto &l=cfg.limits;const auto d=c.dimensions;
    if(!mesh_shape(c.shape)&&c.shape!=Shape3D::compound&&!extent(d.x,l))return false;
    if(c.shape==Shape3D::box)return extent(d.y,l)&&extent(d.z,l);
    if(c.shape==Shape3D::capsule_y)return extent(d.y,l)&&double(d.x)+d.y<=l.max_extent;
    return true;
}
}
bool collider_within(const PhysicsConfig &cfg,const Collider3D &c){return collider_valid(c)&&collider_limits(cfg,c);}
bool body_within(const PhysicsConfig &cfg,const RigidBody3D &b,const Collider3D &c){
    const auto &l=cfg.limits;
    return physics_body_valid(b,c)&&collider_limits(cfg,c)&&b.friction<=l.max_friction&&
        (b.motion!=Motion3D::dynamic_body||(b.mass>=l.min_mass&&b.mass<=l.max_mass));
}
bool point_within(const PhysicsConfig &cfg,scene::Vec3 p){return bounded(p,cfg.limits.max_position);}
bool state_within(const PhysicsConfig &cfg,const BodyState3D &s){
    return point_within(cfg,s.pose.translation)&&speed_bounded(s.velocity.linear,cfg.limits.max_linear_speed)&&
        speed_bounded(s.velocity.angular,cfg.limits.max_angular_speed);
}
bool finite(scene::Vec3 v){return isfinite(v.x)&&isfinite(v.y)&&isfinite(v.z);}
bool finite(Velocity3D v){return velocity_valid(v);}
bool zero(Velocity3D v){return v.linear.x==0&&v.linear.y==0&&v.linear.z==0&&v.angular.x==0&&v.angular.y==0&&v.angular.z==0;}
bool normalize(Pose3D *p){
    if(!p||!finite(p->translation))return false;
    auto &q=p->rotation;
    const double n=double(q.x)*q.x+double(q.y)*q.y+double(q.z)*q.z+double(q.w)*q.w;
    if(!isfinite(n)||n<=0)return false;
    const double inv=1/sqrt(n);
    q={float(q.x*inv),float(q.y*inv),float(q.z*inv),float(q.w*inv)};
    return true;
}
namespace {
uint32_t home(const PhysicsWorld &w,uint32_t index){return (index*2654435761u)&(w.map_size-1);}
}
bool same(scene::Vec3 a,scene::Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
bool same(scene::Quaternion a,scene::Quaternion b){return a.x==b.x&&a.y==b.y&&a.z==b.z&&a.w==b.w;}
uint32_t lookup(const PhysicsWorld &w,ecs::EcsEntity entity){
    const uint32_t mask=w.map_size-1;
    for(uint32_t pos=home(w,entity.index);w.map[pos];pos=(pos+1)&mask){
        const uint32_t slot=w.map[pos]-1;
        if(w.slots[slot].entity==entity)return slot;
    }
    return none;
}
void map_insert(PhysicsWorld &w,uint32_t slot){
    const uint32_t mask=w.map_size-1;
    uint32_t pos=home(w,w.slots[slot].entity.index);
    while(w.map[pos])pos=(pos+1)&mask;
    w.map[pos]=slot+1;
}
void map_remove(PhysicsWorld &w,uint32_t slot){
    const uint32_t mask=w.map_size-1;
    uint32_t hole=home(w,w.slots[slot].entity.index);
    while(w.map[hole]!=slot+1)hole=(hole+1)&mask;
    for(uint32_t pos=(hole+1)&mask;w.map[pos];pos=(pos+1)&mask){
        const uint32_t start=home(w,w.slots[w.map[pos]-1].entity.index);
        if(((pos-start)&mask)>=((pos-hole)&mask)){w.map[hole]=w.map[pos];hole=pos;}
    }
    w.map[hole]=0;
}
bool state_matches(const Slot &s,const Row &r){
    return same(s.last.pose.translation,r.transform->translation)&&same(s.last.pose.rotation,r.transform->rotation)&&
           same(s.last.velocity.linear,r.velocity->linear)&&same(s.last.velocity.angular,r.velocity->angular);
}
bool body_matches(const Slot &s,const Row &r){
    const auto &a=s.body,&b=*r.body;
    return a.motion==b.motion&&a.mass==b.mass&&a.friction==b.friction&&a.restitution==b.restitution&&
        a.linear_damping==b.linear_damping&&a.angular_damping==b.angular_damping&&a.group==b.group&&a.mask==b.mask&&s.collider.shape==r.collider->shape&&s.collider.convex_margin==r.collider->convex_margin&&same(s.collider.dimensions,r.collider->dimensions);
}
}
bool physics_backend_valid(const Backend3D &b){
    return b.version==physics_backend_abi&&b.size==sizeof(Backend3D)&&!(b.capabilities&~physics_capabilities_v7)&&
       b.create&&b.destroy&&b.add&&b.remove&&b.write&&b.read&&b.step&&
       bool(b.capabilities&physics_rays)==bool(b.raycast)&&bool(b.capabilities&physics_contacts)==bool(b.contacts)&&
       bool(b.capabilities&physics_loads)==bool(b.apply_load)&&
       bool(b.capabilities&physics_constraints)==bool(b.add_constraint)&&
       bool(b.capabilities&physics_constraints)==bool(b.remove_constraint)&&
       bool(b.capabilities&(physics_convex_mesh|physics_triangle_mesh))==bool(b.add_mesh)&&
       bool(b.capabilities&physics_compound)==bool(b.add_compound)&&
       (!(b.capabilities&physics_triangle_edges)||(b.capabilities&physics_triangle_mesh))&&
       (!(b.capabilities&physics_single_batch)||(b.capabilities&physics_constraints));
}
PhysicsWorld *physics_create(ecs::EcsWorld *ecs,const scene::SceneComponents &s,const PhysicsComponents &ids,
        const PhysicsConfig &config,const Backend3D &backend){
    if(!ecs||!physics_components_valid(ecs,s,ids)||!detail::config_valid(config)||
       !physics_backend_valid(backend)||config.max_bodies>ecs::ecs_config(ecs).max_entities||
       config.max_bodies>UINT32_MAX/4||config.max_contact_pairs>UINT32_MAX/4||
       (config.max_contact_pairs&&!(backend.capabilities&physics_contacts))||
       (config.mesh_colliders.max_shapes&&(!(backend.capabilities&(config.mesh_colliders.max_triangles?physics_triangle_mesh:physics_convex_mesh))||
          !assets::asset_type_matches(config.mesh_colliders.server,config.mesh_colliders.type,assets::mesh_source_type_tag())))||
       (config.mesh_colliders.triangle_edge_distance&&!(backend.capabilities&physics_triangle_edges))||
       config.compounds.max_children>ecs::ecs_config(ecs).max_entities||
       (config.compounds.max_compounds&&!(backend.capabilities&physics_compound))||
       config.max_constraints>ecs::ecs_config(ecs).max_entities||
       (config.max_constraints&&!(backend.capabilities&physics_constraints))||
       (config.solver_partition==SolverPartition3D::single_batch_with_constraints&&!(backend.capabilities&physics_single_batch)))return nullptr;
    uint32_t map_size=2;
    while(map_size<config.max_bodies*2u)map_size*=2u;
    const uint64_t bytes=sizeof(PhysicsWorld)+uint64_t(config.max_bodies)*(sizeof(detail::Slot)+sizeof(detail::Row)+sizeof(uint32_t))+
        uint64_t(map_size)*sizeof(uint32_t);
    if(bytes>SIZE_MAX)return nullptr;
    auto *w=static_cast<PhysicsWorld *>(calloc(1,sizeof(PhysicsWorld)));
    if(!w)return nullptr;
    *w={};w->ecs=ecs;w->scene=s;w->ids=ids;w->config=config;w->backend=backend;w->map_size=map_size;w->bytes=size_t(bytes);
    w->slots=static_cast<detail::Slot *>(calloc(config.max_bodies,sizeof(detail::Slot)));
    w->rows=static_cast<detail::Row *>(calloc(config.max_bodies,sizeof(detail::Row)));
    w->active=static_cast<uint32_t *>(calloc(config.max_bodies,sizeof(uint32_t)));
    w->map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    if(!w->slots||!w->rows||!w->active||!w->map||!detail::contact_history_create(*w)||!detail::constraint_state_create(*w)||!detail::mesh_state_create(*w)||!detail::compound_state_create(*w)){physics_destroy(w);return nullptr;}
    for(uint32_t i=0;i<config.max_bodies;++i)w->slots[i].next_free=i+1<config.max_bodies?i+1:detail::none;
    w->context=backend.create(config);
    if(!w->context){physics_destroy(w);return nullptr;}
    return w;
}
PhysicsStatus physics_destroy(PhysicsWorld *w){
    if(!w)return PhysicsStatus::ok;
    if(w->busy)return PhysicsStatus::busy;
    if(w->context)w->backend.destroy(w->context);
    detail::compound_state_destroy(w->compounds);
    detail::mesh_state_destroy(w->mesh_state);
    detail::constraint_state_destroy(w->constraints);
    detail::contact_history_destroy(w->contacts);
    free(w->map);free(w->active);free(w->rows);free(w->slots);free(w);return PhysicsStatus::ok;
}
PhysicsStats physics_stats(const PhysicsWorld *w){
    if(!w)return {};
    PhysicsStats stats{w->count,w->config.max_bodies,w->bytes,w->faulted};
    detail::compound_state_stats(*w,&stats);detail::mesh_state_stats(*w,&stats);detail::contact_history_stats(*w,&stats);detail::constraint_state_stats(*w,&stats);return stats;
}
const char *physics_status_text(PhysicsStatus s){
    switch(s){
    case PhysicsStatus::ok:return "ok";
    case PhysicsStatus::invalid:return "invalid physics arguments or component mapping";
    case PhysicsStatus::invalid_body:return "invalid body, collider or velocity";
    case PhysicsStatus::invalid_load:return "invalid fixed-step load, body motion, or load budget";
    case PhysicsStatus::invalid_transform:return "physics requires finite unscaled root transform";
    case PhysicsStatus::invalid_mesh:return "invalid or unresolved mesh source or geometry";
    case PhysicsStatus::mesh_capacity:return "distinct mesh shape budget exceeded";
    case PhysicsStatus::invalid_compound:return "invalid compound root, child, local pose or parent";
    case PhysicsStatus::compound_capacity:return "compound root or child capacity exceeded";
    case PhysicsStatus::invalid_constraint:return "invalid constraint parameters, relation or endpoint motion";
    case PhysicsStatus::constraint_capacity:return "active constraint capacity exceeded";
    case PhysicsStatus::contact_capacity:return "contact pair budget exceeded after solve; recreate physics world";
    case PhysicsStatus::capacity:return "physics body capacity exceeded";
    case PhysicsStatus::backend_failed:return "backend failed; recreate physics world from ECS";
    case PhysicsStatus::faulted:return "physics world is faulted";
    case PhysicsStatus::busy:return "physics owner operation already in progress";
    case PhysicsStatus::unsupported:return "physics backend does not expose this capability";
    case PhysicsStatus::stale:return "stale physics hit; synchronize fixed tick";
    }
    return "unknown physics status";
}
} // namespace veingine::physics
