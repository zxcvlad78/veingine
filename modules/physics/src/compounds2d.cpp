#include "world2d_internal.hpp"
#include "compound_cache.hpp"
#include "ecs_access.hpp"
#include "veingine/ecs/world.hpp"
namespace veingine::physics::detail {
struct CompoundChild2D {
    ecs::EcsEntity entity{};Collider2D collider{};Pose2D local{};uint32_t group{};
};
namespace {
double radius(const Collider2D &c){return c.shape==Shape2D::box?sqrt(squared2(c.dimensions)):double(c.dimensions.x);}
bool same_collider(const Collider2D &a,const Collider2D &b){return a.shape==b.shape&&same2(a.dimensions,b.dimensions);}
}
bool compound_state_create2(PhysicsWorld2D &w){return compound_cache_create(w,&w.compounds);}
void compound_state_destroy2(CompoundState2D *s){compound_cache_destroy(s);}
void compound_state_stats2(const PhysicsWorld2D &w,PhysicsStats2D *out){compound_cache_stats(w.compounds,w.config.compounds,out);}
PhysicsResult gather_compounds2(PhysicsWorld2D &w,uint32_t row_count){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.compound_child2d,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status!=ecs::ECS_OK&&status!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    if(!w.compounds)return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::unsupported,b.count?b.entities[0]:ecs::EcsEntity{}};
    const auto &cfg=w.config.compounds;auto &s=w.compounds->staged;reset_compound_set(s);
    const auto capacity=ecs::ecs_config(w.ecs).max_entities;
    for(uint32_t i=0;i<b.count;++i){
        const auto ent=b.entities[i];const PhysicsResult invalid{PhysicsStatus::invalid_compound,ent};
        const auto *c=static_cast<const Collider2D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.collider2d));
        const auto *polygon=c&&c->shape==Shape2D::polygon?polygon_stage2(w,ent):nullptr;
        if(c&&c->shape==Shape2D::polygon&&!polygon)return {w.polygons?PhysicsStatus::invalid_polygon:PhysicsStatus::unsupported,ent};
        const auto *t=polygon?nullptr:static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,ent,w.scene.local));
        const auto *parent=static_cast<const scene::Parent *>(ecs::ecs_get_const(w.ecs,ent,w.scene.parent));
        Pose2D local=polygon?polygon->local:Pose2D{};
        if(!c||(!polygon&&!t)||!parent||(c->shape==Shape2D::compound||c->shape==Shape2D::chain)||!collider_within2(w.config,*c)||
            !parent->entity.generation||parent->entity.index>=capacity||parent->entity==ent||
            (!polygon&&!pose_from_transform(*t,&local)))return invalid;
        const double room=double(w.config.limits.max_extent)-(polygon?polygon->radius:radius(*c));
        if(room<0||squared2(local.position)>room*room)return invalid;
        if(c->shape==Shape2D::edge&&!(w.backend.capabilities&physics2d_edges))return {PhysicsStatus::unsupported,ent};
        const uint32_t bucket=home(s,parent->entity);
        if(!s.map[bucket]){
            const auto *body=static_cast<const RigidBody2D *>(ecs::ecs_get_const(w.ecs,parent->entity,w.ids.body2d));
            if(!body){
                if(ecs::ecs_alive(w.ecs,parent->entity)&&(ecs::ecs_has(w.ecs,parent->entity,w.ids.compound_child2d)||ecs::ecs_has(w.ecs,parent->entity,w.ids.body)))return invalid;
                ++s.orphaned;continue;
            }
            const auto *root=static_cast<const Collider2D *>(ecs::ecs_get_const(w.ecs,parent->entity,w.ids.collider2d));
            if(!root||root->shape!=Shape2D::compound||(c->shape==Shape2D::edge&&body->motion==Motion::dynamic_body))return invalid;
        }else if(c->shape==Shape2D::edge){
            // The group is already a validated root; edges additionally
            // require massless static/kinematic ownership.
            const auto *body=static_cast<const RigidBody2D *>(ecs::ecs_get_const(w.ecs,parent->entity,w.ids.body2d));
            if(!body||body->motion==Motion::dynamic_body)return invalid;
        }
        if(s.count==cfg.max_children)return {PhysicsStatus::compound_capacity,ent};
        uint32_t group{};
        if(!assign_group(s,cfg,parent->entity,bucket,&group))return {PhysicsStatus::compound_capacity,parent->entity};
        s.children[s.count++]={ent,*c,local,group};
    }
    group_children(s);
    uint32_t roots=0;
    for(uint32_t i=0;i<row_count;++i)if(w.rows[i].collider->shape==Shape2D::compound){
        const auto ent=w.rows[i].entity;if(!find(s,ent))return {PhysicsStatus::invalid_compound,ent};++roots;
    }
    if(roots!=s.group_count)return {PhysicsStatus::invalid_compound,{}};
    return {};
}
bool compound_matches2(const PhysicsWorld2D &w,const Row2D &r){
    const auto &s=*w.compounds;const auto *a=find(s.active,r.entity),*b=find(s.staged,r.entity);
    if(!a||!b||a->count!=b->count)return false;
    for(uint32_t i=0;i<a->count;++i){
        const auto &old=ordered(s.active,*a,i),&now=ordered(s.staged,*b,i);
        if(old.entity!=now.entity||!same_collider(old.collider,now.collider)||
            !same2(old.local.position,now.local.position)||old.local.angle!=now.local.angle||
            (now.collider.shape==Shape2D::polygon&&!polygon_matches2(w,now.entity)))return false;
    }
    return true;
}
bool add_compound_body2(PhysicsWorld2D &w,uint32_t slot,const Row2D &r){
    auto &s=*w.compounds;const auto *g=find(s.staged,r.entity);if(!g)return false;
    bool ok=true;
    for(uint32_t i=0;i<g->count;++i){
        const auto &c=ordered(s.staged,*g,i);auto &native=s.scratch[i];native={c.collider,c.local,nullptr};
        if(c.collider.shape==Shape2D::polygon){const auto *p=polygon_stage2(w,c.entity);if(!p){ok=false;break;}native.polygon=p->source;}
    }
    if(ok)ok=w.backend.add_compound(w.context,slot,*r.body,r.state,s.scratch,g->count,r.sensor);
    // Borrowed sparse ECS pointers have no lifetime beyond this callback.
    for(uint32_t i=0;i<g->count;++i)s.scratch[i].polygon=nullptr;
    return ok;
}
void commit_compounds2(PhysicsWorld2D &w){compound_cache_commit(w.compounds);}
} // namespace veingine::physics::detail
