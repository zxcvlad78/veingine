#include "world_internal.hpp"
#include "compound_cache.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::physics::detail {
struct CompoundChild3D {
    ecs::EcsEntity entity{};
    Collider3D collider{};
    Pose3D local{};
    uint32_t mesh{none},group{};
};
namespace {
double primitive_radius(const Collider3D &c){
    const auto d=c.dimensions;
    if(c.shape==Shape3D::box)return sqrt(double(d.x)*d.x+double(d.y)*d.y+double(d.z)*d.z);
    if(c.shape==Shape3D::sphere)return d.x;
    if(c.shape==Shape3D::capsule_y)return double(d.x)+d.y;
    return 0;
}
bool child_radius_within(const PhysicsConfig &cfg,const Pose3D &p,double radius){
    const auto d=p.translation;
    return radius>0&&sqrt(double(d.x)*d.x+double(d.y)*d.y+double(d.z)*d.z)+radius<=cfg.limits.max_extent;
}
bool same_collider(const Collider3D &a,const Collider3D &b){
    return a.shape==b.shape&&a.convex_margin==b.convex_margin&&same(a.dimensions,b.dimensions);
}
}
bool compound_state_create(PhysicsWorld &w){return compound_cache_create(w,&w.compounds);}
void compound_state_destroy(CompoundState *s){compound_cache_destroy(s);}
void compound_state_stats(const PhysicsWorld &w,PhysicsStats *out){compound_cache_stats(w.compounds,w.config.compounds,out);}
PhysicsResult gather_compounds(PhysicsWorld &w,uint32_t row_count){
    // Sparse tag: ordinary worlds do not scan arbitrary scene children.
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.compound_child,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status!=ecs::ECS_OK&&status!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    if(!w.compounds)return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::unsupported,b.count?b.entities[0]:ecs::EcsEntity{}};
    const auto &cfg=w.config.compounds;
    auto &s=w.compounds->staged;reset_compound_set(s);
    const auto entity_capacity=ecs::ecs_config(w.ecs).max_entities;
    for(uint32_t i=0;i<b.count;++i){
        const auto entity=b.entities[i];const auto invalid=PhysicsResult{PhysicsStatus::invalid_compound,entity};
        const auto *c=static_cast<const Collider3D *>(ecs::ecs_get_const(w.ecs,entity,w.ids.collider));
        const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,entity,w.scene.local));
        const auto *parent=static_cast<const scene::Parent *>(ecs::ecs_get_const(w.ecs,entity,w.scene.parent));
        if(!c||!t||!parent||ecs::ecs_has(w.ecs,entity,w.ids.body)||c->shape==Shape3D::compound||
           !collider_within(w.config,*c)||!parent->entity.generation||parent->entity.index>=entity_capacity||
           parent->entity==entity||t->scale.x!=1||t->scale.y!=1||t->scale.z!=1)return invalid;
        if(c->shape==Shape3D::triangle_mesh)return {PhysicsStatus::unsupported,entity};
        Pose3D local{t->translation,t->rotation};if(!normalize(&local))return invalid;
        const double radius=primitive_radius(*c);
        if(c->shape!=Shape3D::convex_mesh&&!child_radius_within(w.config,local,radius))return invalid;
        // Exact world-local scene Parent is the only relationship. A removed
        // parent/body makes a child inactive; never attach a reused index.
        const uint32_t bucket=home(s,parent->entity);
        if(!s.map[bucket]){
            // A staged group exists only after its exact generation and
            // authored root have been validated; no repeat ECS root lookup.
            const auto *body=static_cast<const RigidBody3D *>(ecs::ecs_get_const(w.ecs,parent->entity,w.ids.body));
            if(!body){
                if(ecs::ecs_alive(w.ecs,parent->entity)&&ecs::ecs_has(w.ecs,parent->entity,w.ids.compound_child))return invalid;
                const auto skipped=skip_orphan_mesh(w,entity,*c);if(skipped.status!=PhysicsStatus::ok)return skipped;
                ++s.orphaned;continue;
            }
            const auto *root=static_cast<const Collider3D *>(ecs::ecs_get_const(w.ecs,parent->entity,w.ids.collider));
            if(!root||root->shape!=Shape3D::compound)return invalid;
        }
        if(s.count==cfg.max_children)return {PhysicsStatus::compound_capacity,entity};
        uint32_t group=0;
        if(!assign_group(s,cfg,parent->entity,bucket,&group))return {PhysicsStatus::compound_capacity,parent->entity};
        uint32_t reference=none;
        if(c->shape==Shape3D::convex_mesh){
            const auto mesh=stage_mesh_reference(w,entity,*c,&reference);if(mesh.status!=PhysicsStatus::ok)return mesh;
            if(!child_radius_within(w.config,local,mesh_reference_radius(w,reference)))return invalid;
        }
        s.children[s.count++]={entity,*c,local,reference,group};
    }
    group_children(s);
    // A real compound root may not silently have an empty collision shape.
    uint32_t roots=0;
    for(uint32_t i=0;i<row_count;++i)if(w.rows[i].collider->shape==Shape3D::compound){
        const auto entity=w.rows[i].entity;
        if(!find(s,entity))return {PhysicsStatus::invalid_compound,entity};
        ++roots;
    }
    if(roots!=s.group_count)return {PhysicsStatus::invalid_compound,{}};
    return {};
}
bool compound_matches(const PhysicsWorld &w,const Row &r){
    const auto &s=*w.compounds;
    const auto *a=find(s.active,r.entity),*b=find(s.staged,r.entity);
    if(!a||!b||a->count!=b->count)return false;
    for(uint32_t i=0;i<a->count;++i){
        const auto &old=ordered(s.active,*a,i),&next=ordered(s.staged,*b,i);
        if(old.entity!=next.entity||!same_collider(old.collider,next.collider)||
           !same(old.local.translation,next.local.translation)||!same(old.local.rotation,next.local.rotation)||
           !mesh_reference_matches(w,next.mesh,old.mesh))return false;
    }
    return true;
}
namespace {
template<class F> bool with_children(PhysicsWorld &w,const Row &r,F callback){
    auto &s=*w.compounds;const auto *g=find(s.staged,r.entity);if(!g)return false;
    bool ok=true;
    for(uint32_t i=0;i<g->count;++i){
        const auto &c=ordered(s.staged,*g,i);auto &native=s.scratch[i];
        native={c.collider,c.local,none,nullptr};
        if(c.mesh!=none){native.mesh=mesh_reference_payload(w,c.mesh,&native.mesh_slot);if(!native.mesh){ok=false;break;}}
    }
    if(ok)ok=callback(uint32_t(g-s.staged.groups),s.scratch,g->count);
    // Do not retain borrowed AssetServer payloads in the workspace.
    for(uint32_t i=0;i<g->count;++i)s.scratch[i]={};
    return ok;
}
}
PhysicsResult prepare_compound_body(PhysicsWorld &w,const Row &r){
    const bool ok=with_children(w,r,[&](uint32_t token,const BackendCompoundChild3D *children,uint32_t count){
        return w.backend.prepare_compound(w.context,token,children,count);
    });
    return ok?PhysicsResult{}:PhysicsResult{PhysicsStatus::invalid_compound,r.entity};
}
bool add_compound_body(PhysicsWorld &w,uint32_t slot,const Row &r,bool sensor){
    if(w.backend.add_prepared_compound){
        const auto &s=w.compounds->staged;const auto *g=find(s,r.entity);
        return g&&w.backend.add_prepared_compound(w.context,slot,uint32_t(g-s.groups),*r.body,r.state,sensor);
    }
    return with_children(w,r,[&](uint32_t,const BackendCompoundChild3D *children,uint32_t count){
        return w.backend.add_compound(w.context,slot,*r.body,r.state,children,count,sensor);
    });
}
void commit_compounds(PhysicsWorld &w){compound_cache_commit(w.compounds);}
} // namespace veingine::physics::detail
