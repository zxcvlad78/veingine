#include "world2d_internal.hpp"
#include "compound_cache.hpp"
#include "limits_internal.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <stdlib.h>
#include <limits.h>

namespace veingine::physics {
namespace detail {
bool point_within2(const PhysicsConfig2D &c,Vec2 v){
    return finite2(v)&&fabsf(v.x)<=c.limits.max_position&&fabsf(v.y)<=c.limits.max_position;
}
bool state_within2(const PhysicsConfig2D &c,const BodyState2D &s){
    return point_within2(c,s.pose.position)&&isfinite(s.pose.angle)&&
        within_speed2(s.velocity.linear,c.limits.max_linear_speed)&&isfinite(s.velocity.angular)&&
        fabsf(s.velocity.angular)<=c.limits.max_angular_speed;
}
bool collider_within2(const PhysicsConfig2D &c,const Collider2D &s){
    const auto &l=c.limits;
    return collider2d_valid(s)&&(s.shape==Shape2D::compound||s.shape==Shape2D::polygon||s.shape==Shape2D::chain||
        (s.dimensions.x>=l.min_extent&&s.dimensions.x<=l.max_extent&&
        (s.shape!=Shape2D::box||(s.dimensions.y>=l.min_extent&&s.dimensions.y<=l.max_extent))));
}
bool body_within2(const PhysicsConfig2D &c,const RigidBody2D &b,const Collider2D &s){
    return rigid_body2d_valid(b)&&collider_within2(c,s)&&body_limits(b,c.limits)&&
        !((s.shape==Shape2D::edge||s.shape==Shape2D::chain)&&b.motion==Motion::dynamic_body);
}
bool pose_from_transform(const scene::Transform &t,Pose2D *out){
    if(t.scale.x!=1||t.scale.y!=1||t.scale.z!=1||t.rotation.x!=0||t.rotation.y!=0||
       !isfinite(t.translation.z)||!isfinite(t.rotation.z)||!isfinite(t.rotation.w)||
       (t.rotation.z==0&&t.rotation.w==0))return false;
    // Planar quaternion sign represents the same rotation. atan2 of raw
    // finite z,w is scale-independent, no normalization or tiny inverse.
    float z=t.rotation.z,w=t.rotation.w;
    if(w<0){z=-z;w=-w;}
    *out={{t.translation.x,t.translation.y},z==0?0.f:2.f*atan2f(z,w)};
    return true;
}
}
namespace {
bool config_valid2(const PhysicsConfig2D &c){
    return c.max_bodies&&c.max_bodies<=UINT32_MAX/4&&c.fixed_step_ns&&c.fixed_step_ns<=1000000000ULL&&
        detail::compound_config_valid(c.compounds,c.max_bodies)&&detail::chain_config_valid2(c.chains,c.max_bodies)&&c.max_polygons<=UINT32_MAX/4&&c.max_contact_pairs<=UINT32_MAX/4&&c.max_overlap_pairs<=UINT32_MAX/4&&c.velocity_iterations&&c.position_iterations&&c.velocity_iterations<=INT_MAX&&c.position_iterations<=INT_MAX&&
        (c.max_constraints?(detail::positive(c.max_constraint_anchor)&&detail::positive(c.max_constraint_length)&&
         c.max_constraint_length>=c.limits.min_extent&&detail::positive(c.max_constraint_angle)&&
         double(c.max_constraint_angle)*c.max_constraint_angle<FLT_MAX):
         (c.max_constraint_anchor==0&&c.max_constraint_length==0&&c.max_constraint_angle==0))&&
        detail::limits_valid(c.limits,c.fixed_step_ns,fmaxf(c.max_constraint_anchor,c.max_constraint_length))&&detail::within_speed2(c.gravity,c.limits.max_acceleration);
}
}
bool physics2d_backend_valid(const Backend2D &b){
    return b.version==physics_backend2d_abi&&b.size==sizeof(Backend2D)&&
        !(b.capabilities&~(physics2d_rays|physics2d_contacts|physics2d_loads|physics2d_sensors|physics2d_ccd|physics2d_constraints|physics2d_edges|physics2d_compound|physics2d_polygons|physics2d_chains))&&b.create&&b.destroy&&b.add&&
        b.remove&&b.write&&b.read&&b.step&&bool(b.capabilities&physics2d_rays)==bool(b.raycast)&&
        bool(b.capabilities&physics2d_contacts)==bool(b.contacts)&&bool(b.capabilities&physics2d_loads)==bool(b.apply_load)&&
        bool(b.capabilities&physics2d_sensors)==bool(b.overlaps)&&bool(b.capabilities&physics2d_ccd)==bool(b.configure_ccd)&&
        bool(b.capabilities&physics2d_constraints)==bool(b.add_constraint)&&bool(b.capabilities&physics2d_constraints)==bool(b.remove_constraint)&&
        bool(b.capabilities&physics2d_compound)==bool(b.add_compound)&&bool(b.capabilities&physics2d_polygons)==bool(b.add_polygon)&&bool(b.capabilities&physics2d_chains)==bool(b.add_chain);
}
PhysicsWorld2D *physics2d_create(ecs::EcsWorld *ecs,const scene::SceneComponents &scene,const PhysicsComponents &ids,
        const PhysicsConfig2D &config,const Backend2D &backend){
    if(!ecs||!physics_components_valid(ecs,scene,ids)||!config_valid2(config)||!physics2d_backend_valid(backend)||
       config.max_bodies>ecs::ecs_config(ecs).max_entities||config.max_constraints>ecs::ecs_config(ecs).max_entities||
       (config.chains.max_chains&&!(backend.capabilities&physics2d_chains))||config.max_polygons>ecs::ecs_config(ecs).max_entities||(config.max_polygons&&!(backend.capabilities&physics2d_polygons))||
       config.compounds.max_children>ecs::ecs_config(ecs).max_entities||(config.compounds.max_compounds&&!(backend.capabilities&physics2d_compound))||
       (config.max_constraints&&!(backend.capabilities&physics2d_constraints))||
       (config.max_contact_pairs&&!(backend.capabilities&physics2d_contacts))||
       (config.max_overlap_pairs&&!(backend.capabilities&physics2d_sensors)))return nullptr;
    const uint32_t map_size=detail::slot_map_size(config.max_bodies);
    const uint64_t bytes=sizeof(PhysicsWorld2D)+uint64_t(config.max_bodies)*(sizeof(detail::Slot2D)+sizeof(detail::Row2D)+sizeof(uint32_t))+
        uint64_t(map_size)*sizeof(uint32_t);
    if(bytes>SIZE_MAX)return nullptr;
    auto *w=static_cast<PhysicsWorld2D *>(calloc(1,sizeof(PhysicsWorld2D)));
    if(!w)return nullptr;
    *w={};w->ecs=ecs;w->scene=scene;w->ids=ids;w->config=config;w->backend=backend;w->map_size=map_size;w->bytes=size_t(bytes);
    w->slots=static_cast<detail::Slot2D *>(calloc(config.max_bodies,sizeof(detail::Slot2D)));
    w->rows=static_cast<detail::Row2D *>(calloc(config.max_bodies,sizeof(detail::Row2D)));
    w->active=static_cast<uint32_t *>(calloc(config.max_bodies,sizeof(uint32_t)));
    w->map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    if(!w->slots||!w->rows||!w->active||!w->map||
       !detail::pair_history_create(config.max_contact_pairs,&w->bytes,&w->contacts)||
       !detail::pair_history_create(config.max_overlap_pairs,&w->bytes,&w->overlaps)||!detail::constraint_state_create2(*w)||!detail::compound_state_create2(*w)||!detail::polygon_state_create2(*w)||!detail::chain_state_create2(*w)){physics2d_destroy(w);return nullptr;}
    detail::slot_free_list(*w,config.max_bodies);
    w->context=backend.create(config);
    if(!w->context){physics2d_destroy(w);return nullptr;}
    return w;
}
PhysicsStatus physics2d_destroy(PhysicsWorld2D *w){
    if(!w)return PhysicsStatus::ok;
    if(w->busy)return PhysicsStatus::busy;
    if(w->context)w->backend.destroy(w->context);
    detail::chain_state_destroy2(w->chains);detail::polygon_state_destroy2(w->polygons);detail::compound_state_destroy2(w->compounds);detail::constraint_state_destroy2(w->constraints);detail::pair_history_destroy(w->overlaps);detail::pair_history_destroy(w->contacts);
    free(w->map);free(w->active);free(w->rows);free(w->slots);free(w);return PhysicsStatus::ok;
}
PhysicsStats2D physics2d_stats(const PhysicsWorld2D *w){
    if(!w)return {};
    PhysicsStats2D out{w->count,w->config.max_bodies,w->bytes,w->faulted,w->sensors};
    out.ccd_bodies=w->ccd_bodies;detail::constraint_state_stats2(*w,&out);detail::compound_state_stats2(*w,&out);detail::polygon_state_stats2(*w,&out);detail::chain_state_stats2(*w,&out);
    if(w->contacts){out.contact_pairs=w->contacts->current_count;out.contact_capacity=w->contacts->capacity;out.contact_step=w->contacts->step;}
    if(w->overlaps){out.overlap_pairs=w->overlaps->current_count;out.overlap_capacity=w->overlaps->capacity;out.overlap_step=w->overlaps->step;}
    return out;
}
uint32_t physics2d_capabilities(const PhysicsWorld2D *w){return w&&!w->faulted?w->backend.capabilities:0;}
PhysicsResult physics2d_raycast(PhysicsWorld2D *w,const Ray2D &ray,PhysicsHit2D *out){
    if(!w||!out||!sensor_ray_valid(ray.sensors)||!filter2d_valid(ray.group,ray.mask)||!detail::point_within2(w->config,ray.from)||
       !detail::point_within2(w->config,ray.to)||detail::same2(ray.from,ray.to))return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!(w->backend.capabilities&physics2d_rays)||(ray.sensors!=SensorRayMode2D::exclude&&!(w->backend.capabilities&physics2d_sensors)))return {PhysicsStatus::unsupported,{}};
    BackendHit2D hit{};w->busy=true;const bool ok=w->backend.raycast(w->context,ray,&hit);w->busy=false;
    if(!ok)return detail::fault2(*w);
    if(!hit.hit){*out={};return {};}
    if(!detail::valid_slot2(*w,hit.slot)||!sensor_ray_matches(ray.sensors,w->slots[hit.slot].sensor)||!isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1||!detail::finite2(hit.position)||
       !detail::finite2(hit.normal))return detail::fault2(*w);
    const auto e=w->slots[hit.slot].entity;
    if(!ecs::ecs_alive(w->ecs,e)||!ecs::ecs_has(w->ecs,e,w->ids.body2d))return {PhysicsStatus::stale,e};
    *out={e,hit.fraction,hit.position,hit.normal,true,w->slots[hit.slot].sensor};return {};
}
} // namespace veingine::physics
