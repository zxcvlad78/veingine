#include "world_internal.hpp"
#include "compound_cache.hpp"
#include "limits_internal.hpp"
#include "body_cache.hpp"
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
    if(!cfg.max_bodies||cfg.max_query_hits>cfg.max_bodies||!cfg.fixed_step_ns||cfg.fixed_step_ns>1000000000ULL||!cfg.solver_iterations||
       cfg.solver_iterations>INT_MAX||!limits_valid(l,cfg.fixed_step_ns,cfg.max_constraint_anchor)||
       !linear_cast_config_valid(cfg.linear_cast)||!speed_bounded(cfg.gravity,l.max_acceleration)||!nonnegative(cfg.ccd_allowed_penetration)||cfg.ccd_allowed_penetration>l.max_extent||!nonnegative(cfg.contact_release_distance)||cfg.contact_release_distance>l.max_extent||
       (!cfg.max_contact_pairs&&cfg.contact_release_distance!=0)||
       (cfg.max_constraints? !positive(cfg.max_constraint_anchor):cfg.max_constraint_anchor!=0)||
       (cfg.mesh_colliders.max_shapes?
          (!cfg.mesh_colliders.server||!cfg.mesh_colliders.type.owner||!cfg.mesh_colliders.type.index||
           cfg.mesh_colliders.max_vertices<(cfg.mesh_colliders.max_triangles?3u:4u)||cfg.mesh_colliders.max_vertices>uint32_t(INT_MAX)||
           cfg.mesh_colliders.max_shapes>UINT32_MAX/4||uint64_t(cfg.mesh_colliders.max_shapes)>uint64_t(cfg.max_bodies)+cfg.compounds.max_children||cfg.mesh_colliders.max_triangles>uint32_t(INT_MAX/3)):
          (cfg.mesh_colliders.server||cfg.mesh_colliders.type.owner||cfg.mesh_colliders.type.index||cfg.mesh_colliders.max_vertices||cfg.mesh_colliders.max_triangles))||
       (cfg.mesh_colliders.triangle_surface!=TriangleSurface3D::two_sided&&
        (cfg.mesh_colliders.triangle_surface!=TriangleSurface3D::front_faces||!cfg.mesh_colliders.max_triangles||
         cfg.mesh_colliders.triangle_edge_distance||cfg.mesh_colliders.triangle_weld_distance))||
       !nonnegative(cfg.mesh_colliders.triangle_edge_distance)||!nonnegative(cfg.mesh_colliders.triangle_weld_distance)||
       (bool(cfg.mesh_colliders.triangle_edge_distance)!=bool(cfg.mesh_colliders.triangle_weld_distance))||
       (cfg.mesh_colliders.triangle_edge_distance&&(!cfg.mesh_colliders.max_triangles||
        cfg.mesh_colliders.triangle_edge_distance>l.max_extent||cfg.mesh_colliders.triangle_weld_distance>l.min_extent||
        double(cfg.mesh_colliders.triangle_weld_distance)*cfg.mesh_colliders.triangle_weld_distance<FLT_MIN))||
       !compound_config_valid(cfg.compounds,cfg.max_bodies)||
       (cfg.solver_partition!=SolverPartition3D::backend_default&&
        (cfg.solver_partition!=SolverPartition3D::single_batch_with_constraints||!cfg.max_constraints)))return false;
    return true;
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
    return physics_body_valid(b,c)&&collider_limits(cfg,c)&&body_limits(b,l);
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
    // Exact unit length already produces the same float bits under the
    // ordinary normalization, including signed zeros. No epsilon shortcut.
    if(n==1.0)return true;
    const double inv=1/sqrt(n);
    q={float(q.x*inv),float(q.y*inv),float(q.z*inv),float(q.w*inv)};
    return true;
}
bool same(scene::Vec3 a,scene::Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
bool same(scene::Quaternion a,scene::Quaternion b){return a.x==b.x&&a.y==b.y&&a.z==b.z&&a.w==b.w;}
uint32_t lookup(const PhysicsWorld &w,ecs::EcsEntity entity){return slot_lookup(w,entity);}
bool state_matches(const Slot &s,const Row &r){
    return same(s.last.pose.translation,r.transform->translation)&&same(s.last.pose.rotation,r.transform->rotation)&&
           same(s.last.velocity.linear,r.velocity->linear)&&same(s.last.velocity.angular,r.velocity->angular);
}
bool same_collider(const Collider3D &a,const Collider3D &b){
    return a.shape==b.shape&&a.convex_margin==b.convex_margin&&same(a.dimensions,b.dimensions);
}
bool body_matches(const Slot &s,const RigidBody3D &body,const Collider3D &collider){
    return same_body_properties(s.body,body)&&same_collider(s.collider,collider);
}
}
bool physics_backend_valid(const Backend3D &b){
    return b.version==physics_backend_abi&&b.size==sizeof(Backend3D)&&!(b.capabilities&~physics_capabilities_v16)&&
       b.create&&b.destroy&&b.add&&b.remove&&b.write&&b.read&&b.step&&
       bool(b.capabilities&physics_rays)==bool(b.raycast)&&bool(b.capabilities&physics_contacts)==bool(b.contacts)&&
       bool(b.capabilities&physics_loads)==bool(b.apply_load)&&
       bool(b.capabilities&physics_constraints)==bool(b.add_constraint)&&
       bool(b.capabilities&physics_constraints)==bool(b.remove_constraint)&&
       bool(b.capabilities&(physics_convex_mesh_any|physics_triangle_mesh_any))==bool(b.add_mesh)&&
       (b.capabilities&physics_convex_mesh_any)!=physics_convex_mesh_any&&
       bool(b.prepare_mesh)==bool(b.discard_prepared_meshes)&&(!b.prepare_mesh||b.add_mesh)&&
       bool(b.capabilities&physics_compound)==bool(b.add_compound)&&
       bool(b.prepare_compound)==bool(b.add_prepared_compound)&&bool(b.prepare_compound)==bool(b.discard_prepared_compounds)&&
       (!b.prepare_compound||b.add_compound)&&
       bool(b.capabilities&physics_sensors)==bool(b.overlaps)&&
       bool(b.capabilities&physics_sweeps)==bool(b.sweep)&&bool(b.capabilities&physics_ccd)==bool(b.configure_ccd)&&
       bool(b.capabilities&physics_ccd_linear_cast)==bool(b.configure_linear_cast)&&
       bool(b.capabilities&physics_volume_queries)==bool(b.query_overlap)&&
       bool(b.capabilities&physics_shared_jobs)==bool(b.begin_step)&&bool(b.capabilities&physics_shared_jobs)==bool(b.end_step)&&
       (!(b.capabilities&physics_triangle_edges)||(b.capabilities&physics_triangle_mesh))&&
       (!(b.capabilities&physics_single_batch)||(b.capabilities&physics_constraints));
}
PhysicsWorld *physics_create(ecs::EcsWorld *ecs,const scene::SceneComponents &s,const PhysicsComponents &ids,
        const PhysicsConfig &config,const Backend3D &backend){
    const auto &resources=config.solver_resources;
    const bool configured=resources.max_body_pairs||resources.max_contact_constraints||resources.scratch_bytes;
    const bool requires_resources=bool(backend.capabilities&physics_solver_resources);
    if(configured!=requires_resources||
       (configured&&(!resources.max_body_pairs||!resources.max_contact_constraints||!resources.scratch_bytes)))
        return nullptr;
    if(!ecs||!physics_components_valid(ecs,s,ids)||!detail::config_valid(config)||
       !physics_backend_valid(backend)||config.max_bodies>ecs::ecs_config(ecs).max_entities||
       config.max_bodies>UINT32_MAX/4||config.max_contact_pairs>UINT32_MAX/4||config.max_overlap_pairs>UINT32_MAX/4||
       (config.max_overlap_pairs&&!(backend.capabilities&physics_sensors))||
       (config.job_pool&&!(backend.capabilities&physics_shared_jobs))||
       (config.max_query_hits&&!(backend.capabilities&physics_volume_queries))||
       (config.ccd_allowed_penetration&&!(backend.capabilities&physics_ccd))||
       (config.linear_cast.threshold_fraction&&!(backend.capabilities&physics_ccd_linear_cast))||
       (config.max_contact_pairs&&!(backend.capabilities&physics_contacts))||
       (config.mesh_colliders.max_shapes&&(!(backend.capabilities&(config.mesh_colliders.max_triangles?triangle_mesh_capability(config.mesh_colliders.triangle_surface):physics_convex_mesh_any))||
          !assets::asset_type_matches(config.mesh_colliders.server,config.mesh_colliders.type,assets::mesh_source_type_tag())))||
       (config.mesh_colliders.triangle_edge_distance&&!(backend.capabilities&physics_triangle_edges))||
       config.compounds.max_children>ecs::ecs_config(ecs).max_entities||
       (config.compounds.max_compounds&&!(backend.capabilities&physics_compound))||
       config.max_constraints>ecs::ecs_config(ecs).max_entities||
       (config.max_constraints&&!(backend.capabilities&physics_constraints))||
       (config.solver_partition==SolverPartition3D::single_batch_with_constraints&&!(backend.capabilities&physics_single_batch)))return nullptr;
    const auto layout=detail::slot_map_layout(config.max_bodies,ecs::ecs_config(ecs).max_entities);
    const uint32_t map_size=layout.size;
    const uint64_t bytes=sizeof(PhysicsWorld)+uint64_t(config.max_bodies)*(sizeof(detail::Slot)+sizeof(detail::Row)+sizeof(uint32_t))+
        uint64_t(map_size)*sizeof(uint32_t)+uint64_t(config.max_query_hits)*sizeof(PhysicsVolumeHit);
    if(bytes>SIZE_MAX)return nullptr;
    auto *w=static_cast<PhysicsWorld *>(calloc(1,sizeof(PhysicsWorld)));
    if(!w)return nullptr;
    *w={};w->ecs=ecs;w->scene=s;w->ids=ids;w->config=config;w->backend=backend;w->map_size=map_size;w->direct_map=layout.direct;w->bytes=size_t(bytes);
    w->slots=static_cast<detail::Slot *>(calloc(config.max_bodies,sizeof(detail::Slot)));
    w->rows=static_cast<detail::Row *>(calloc(config.max_bodies,sizeof(detail::Row)));
    w->active=static_cast<uint32_t *>(calloc(config.max_bodies,sizeof(uint32_t)));
    w->map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    if(config.max_query_hits)w->query_hits=static_cast<PhysicsVolumeHit *>(calloc(config.max_query_hits,sizeof(PhysicsVolumeHit)));
    if((config.max_query_hits&&!w->query_hits)||!w->slots||!w->rows||!w->active||!w->map||!detail::contact_history_create(*w)||!detail::constraint_state_create(*w)||!detail::mesh_state_create(*w)||!detail::compound_state_create(*w)){physics_destroy(w);return nullptr;}
    detail::slot_free_list(*w,config.max_bodies);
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
    detail::pair_history_destroy(w->overlaps);detail::pair_history_destroy(w->contacts);
    free(w->query_hits);free(w->map);free(w->active);free(w->rows);free(w->slots);free(w);return PhysicsStatus::ok;
}
PhysicsStats physics_stats(const PhysicsWorld *w){
    if(!w)return {};
    PhysicsStats stats{w->count,w->config.max_bodies,w->bytes,w->faulted};
    stats.query_capacity=w->config.max_query_hits;stats.sensors=w->sensors;stats.ccd_bodies=w->ccd_bodies;detail::compound_state_stats(*w,&stats);detail::mesh_state_stats(*w,&stats);detail::contact_history_stats(*w,&stats);detail::constraint_state_stats(*w,&stats);return stats;
}
const char *physics_status_text(PhysicsStatus s){
    switch(s){
    case PhysicsStatus::ok:return "ok";
    case PhysicsStatus::invalid:return "invalid physics arguments or component mapping";
    case PhysicsStatus::invalid_body:return "invalid body, collider or velocity";
    case PhysicsStatus::conflicting_body:return "entity cannot have both 2D and 3D body authority";
    case PhysicsStatus::invalid_polygon:return "invalid authored convex polygon geometry, local pose or component";
    case PhysicsStatus::polygon_capacity:return "authored polygon capacity exceeded";
    case PhysicsStatus::invalid_chain:return "invalid or unresolved terrain chain source, geometry or body";
    case PhysicsStatus::query_capacity:return "overlap query result capacity exceeded";
    case PhysicsStatus::chain_capacity:return "terrain chain or segment capacity exceeded";
    case PhysicsStatus::invalid_ccd:return "invalid CCD body, motion or authored parameters";
    case PhysicsStatus::invalid_load:return "invalid fixed-step load, body motion, or load budget";
    case PhysicsStatus::invalid_transform:return "physics requires finite unscaled root transform";
    case PhysicsStatus::invalid_mesh:return "invalid or unresolved mesh source or geometry";
    case PhysicsStatus::mesh_capacity:return "distinct mesh shape budget exceeded";
    case PhysicsStatus::invalid_compound:return "invalid compound root, child, local pose or parent";
    case PhysicsStatus::compound_capacity:return "compound root or child capacity exceeded";
    case PhysicsStatus::invalid_constraint:return "invalid constraint parameters, relation or endpoint motion";
    case PhysicsStatus::constraint_capacity:return "active constraint capacity exceeded";
    case PhysicsStatus::contact_capacity:return "contact pair budget exceeded after solve; recreate physics world";
    case PhysicsStatus::overlap_capacity:return "overlap pair budget exceeded after solve; recreate physics world";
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
