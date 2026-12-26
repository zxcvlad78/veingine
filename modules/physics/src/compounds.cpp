#include "world_internal.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::physics::detail {
namespace {
struct Child {
    ecs::EcsEntity entity{};
    Collider3D collider{};
    Pose3D local{};
    uint32_t mesh{none},group{};
};
struct Group {ecs::EcsEntity parent{};uint32_t begin{},count{},cursor{};};
struct Set {
    Child *children{};
    Group *groups{};
    uint32_t *order{},*map{};
    uint32_t map_size{},count{},group_count{},orphaned{};
};
uint32_t home(const Set &s,ecs::EcsEntity parent){
    const uint32_t mask=s.map_size-1;
    uint32_t i=(parent.index*2654435761u)&mask;
    while(s.map[i]&&s.groups[s.map[i]-1].parent!=parent)i=(i+1)&mask;
    return i;
}
const Group *find(const Set &s,ecs::EcsEntity parent){
    const uint32_t entry=s.map[home(s,parent)];
    return entry?s.groups+entry-1:nullptr;
}
bool assign_group(Set &s,const CompoundConfig3D &cfg,ecs::EcsEntity parent,uint32_t *index){
    const uint32_t i=home(s,parent);
    if(!s.map[i]){
        if(s.group_count==cfg.max_compounds)return false;
        s.groups[s.group_count]={parent,0,0,0};s.map[i]=++s.group_count;
    }
    *index=s.map[i]-1;
    auto &g=s.groups[*index];
    if(g.count==cfg.max_children_per_body)return false;
    ++g.count;return true;
}
void group_children(Set &s){
    // Linear counting/scatter by parent, then canonical entity order only
    // inside each group. Move indices, not collider/pose records.
    uint32_t begin=0;
    for(uint32_t i=0;i<s.group_count;++i){auto &g=s.groups[i];g.begin=begin;g.cursor=begin;begin+=g.count;}
    for(uint32_t i=0;i<s.count;++i)s.order[s.groups[s.children[i].group].cursor++]=i;
    for(uint32_t i=0;i<s.group_count;++i){
        const auto &g=s.groups[i];
        algorithm::heap_sort(s.order+g.begin,g.count,[&](uint32_t a,uint32_t b){
            return entity_less(s.children[a].entity,s.children[b].entity);
        });
    }
}
const Child &ordered(const Set &s,const Group &g,uint32_t i){return s.children[s.order[g.begin+i]];}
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
struct CompoundState {
    Set active{},staged{};
    BackendCompoundChild3D *scratch{}; // only during synchronous native creation
};
bool compound_state_create(PhysicsWorld &w){
    const auto &cap=w.config.compounds;if(!cap.max_compounds)return true;
    uint32_t map_size=2;while(map_size<cap.max_compounds*2u)map_size*=2u;
    const uint64_t bytes=sizeof(CompoundState)+uint64_t(cap.max_children)*2*(sizeof(Child)+sizeof(uint32_t))+
        uint64_t(cap.max_compounds)*2*sizeof(Group)+uint64_t(map_size)*2*sizeof(uint32_t)+uint64_t(cap.max_children_per_body)*sizeof(BackendCompoundChild3D);
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<CompoundState *>(calloc(1,sizeof(CompoundState)));if(!s)return false;w.compounds=s;
    s->active.children=static_cast<Child *>(calloc(cap.max_children,sizeof(Child)));
    s->staged.children=static_cast<Child *>(calloc(cap.max_children,sizeof(Child)));
    s->active.groups=static_cast<Group *>(calloc(cap.max_compounds,sizeof(Group)));
    s->staged.groups=static_cast<Group *>(calloc(cap.max_compounds,sizeof(Group)));
    s->active.map_size=s->staged.map_size=map_size;
    s->active.map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    s->staged.map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    s->active.order=static_cast<uint32_t *>(calloc(cap.max_children,sizeof(uint32_t)));
    s->staged.order=static_cast<uint32_t *>(calloc(cap.max_children,sizeof(uint32_t)));
    s->scratch=static_cast<BackendCompoundChild3D *>(calloc(cap.max_children_per_body,sizeof(BackendCompoundChild3D)));
    if(!s->active.children||!s->staged.children||!s->active.groups||!s->staged.groups||!s->active.map||!s->staged.map||!s->active.order||!s->staged.order||!s->scratch)return false;
    w.bytes+=size_t(bytes);return true;
}
void compound_state_destroy(CompoundState *s){
    if(!s)return;
    free(s->scratch);free(s->active.children);free(s->staged.children);free(s->active.groups);free(s->staged.groups);
    free(s->active.map);free(s->staged.map);free(s->active.order);free(s->staged.order);free(s);
}
void compound_state_stats(const PhysicsWorld &w,PhysicsStats *out){
    if(!w.compounds)return;
    const auto &s=w.compounds->active;
    out->compounds=s.group_count;out->compound_children=s.count;out->orphaned_compound_children=s.orphaned;
    out->compound_capacity=w.config.compounds.max_compounds;out->compound_child_capacity=w.config.compounds.max_children;
}
PhysicsResult gather_compounds(PhysicsWorld &w,uint32_t row_count){
    // Sparse tag: ordinary worlds do not scan arbitrary scene children.
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.compound_child,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status!=ecs::ECS_OK&&status!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    if(!w.compounds)return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::unsupported,b.count?b.entities[0]:ecs::EcsEntity{}};
    const auto &cfg=w.config.compounds;
    auto &s=w.compounds->staged;s.count=0;s.group_count=0;s.orphaned=0;
    memset(s.map,0,size_t(s.map_size)*sizeof(uint32_t));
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
        const auto *body=static_cast<const RigidBody3D *>(ecs::ecs_get_const(w.ecs,parent->entity,w.ids.body));
        if(!body){
            if(ecs::ecs_alive(w.ecs,parent->entity)&&ecs::ecs_has(w.ecs,parent->entity,w.ids.compound_child))return invalid;
            const auto skipped=skip_orphan_mesh(w,entity,*c);if(skipped.status!=PhysicsStatus::ok)return skipped;
            ++s.orphaned;continue;
        }
        const auto *root=static_cast<const Collider3D *>(ecs::ecs_get_const(w.ecs,parent->entity,w.ids.collider));
        if(!root||root->shape!=Shape3D::compound)return invalid;
        if(s.count==cfg.max_children)return {PhysicsStatus::compound_capacity,entity};
        uint32_t group=0;
        if(!assign_group(s,cfg,parent->entity,&group))return {PhysicsStatus::compound_capacity,parent->entity};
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
bool add_compound_body(PhysicsWorld &w,uint32_t slot,const Row &r,bool sensor){
    auto &s=*w.compounds;const auto *g=find(s.staged,r.entity);if(!g)return false;
    bool ok=true;
    for(uint32_t i=0;i<g->count;++i){
        const auto &c=ordered(s.staged,*g,i);auto &native=s.scratch[i];
        native={c.collider,c.local,none,nullptr};
        if(c.mesh!=none){native.mesh=mesh_reference_payload(w,c.mesh,&native.mesh_slot);if(!native.mesh){ok=false;break;}}
    }
    if(ok)ok=w.backend.add_compound(w.context,slot,*r.body,r.state,s.scratch,g->count,sensor);
    // Do not retain borrowed AssetServer payloads in the workspace.
    for(uint32_t i=0;i<g->count;++i)s.scratch[i]={};
    return ok;
}
void commit_compounds(PhysicsWorld &w){
    if(!w.compounds)return;
    auto &s=*w.compounds;const auto old=s.active;s.active=s.staged;s.staged=old;
}
} // namespace veingine::physics::detail
