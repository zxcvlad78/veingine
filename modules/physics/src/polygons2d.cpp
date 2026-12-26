#include "world2d_internal.hpp"
#include "polygon_geometry2d.hpp"
#include "ecs_access.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::physics::detail {
namespace {
struct ActivePolygon {
    ecs::EcsEntity entity{};Polygon2D source{};double radius{};Pose2D local{};bool child{};
};
bool same_pose(const Pose2D &a,const Pose2D &b){return same2(a.position,b.position)&&a.angle==b.angle;}
}
struct PolygonState2D {
    ActivePolygon *active{};
    PolygonStage2D *staged{};
    uint32_t *map{};
    uint32_t map_size{},count{},staged_count{};bool map_is_staged{};
};
namespace {
template<class Row>const Row *map_row(const PolygonState2D &s,const Row *rows,ecs::EcsEntity ent){
    for(uint32_t pos=slot_home(s,ent.index);s.map[pos];pos=(pos+1)&(s.map_size-1)){
        const auto &row=rows[s.map[pos]-1];if(row.entity==ent)return &row;
    }
    return nullptr;
}
template<class Row>void rebuild_map(PolygonState2D &s,const Row *rows,uint32_t count){
    memset(s.map,0,size_t(s.map_size)*sizeof(uint32_t));
    for(uint32_t i=0;i<count;++i){
        uint32_t pos=slot_home(s,rows[i].entity.index);
        while(s.map[pos])pos=(pos+1)&(s.map_size-1);
        s.map[pos]=i+1;
    }
}
}
bool polygon_state_create2(PhysicsWorld2D &w){
    const auto cap=w.config.max_polygons;if(!cap)return true;
    const auto map_size=slot_map_size(cap);
    const uint64_t bytes=sizeof(PolygonState2D)+uint64_t(cap)*(sizeof(ActivePolygon)+sizeof(PolygonStage2D))+uint64_t(map_size)*sizeof(uint32_t);
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<PolygonState2D *>(calloc(1,sizeof(PolygonState2D)));if(!s)return false;w.polygons=s;
    s->map_size=map_size;s->active=static_cast<ActivePolygon *>(calloc(cap,sizeof(ActivePolygon)));
    s->staged=static_cast<PolygonStage2D *>(calloc(cap,sizeof(PolygonStage2D)));
    s->map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    if(!s->active||!s->staged||!s->map)return false;
    w.bytes+=size_t(bytes);return true;
}
void polygon_state_destroy2(PolygonState2D *s){if(s){free(s->active);free(s->staged);free(s->map);free(s);}}
void polygon_state_stats2(const PhysicsWorld2D &w,PhysicsStats2D *out){
    if(w.polygons){out->polygons=w.polygons->count;out->polygon_capacity=w.config.max_polygons;}
}
PhysicsResult gather_polygons2(PhysicsWorld2D &w){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.polygon2d,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status!=ecs::ECS_OK&&status!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    auto *s=w.polygons;
    if(s)s->staged_count=0;
    bool same_order=true;
    if(status==ecs::ECS_OK){
        const auto *values=read_column<Polygon2D>(b,w.ids.polygon2d);if(!values)return {PhysicsStatus::invalid,{}};
        for(uint32_t i=0;i<b.count;++i){
            const auto ent=b.entities[i];
            const bool child=ecs::ecs_has(w.ecs,ent,w.ids.compound_child2d);
            if(!child&&!ecs::ecs_has(w.ecs,ent,w.ids.body2d))continue; // authored prototype, no native authority
            if(!s)return {PhysicsStatus::unsupported,ent};
            const auto *c=static_cast<const Collider2D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.collider2d));
            if(!c||c->shape!=Shape2D::polygon||!collider2d_valid(*c))return {PhysicsStatus::invalid_polygon,ent};
            if(s->staged_count==w.config.max_polygons)return {PhysicsStatus::polygon_capacity,ent};
            Pose2D local{};
            if(child){
                const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,ent,w.scene.local));
                if(!t||!pose_from_transform(*t,&local))return {PhysicsStatus::invalid_polygon,ent};
            }
            auto &row=s->staged[s->staged_count++]={ent,values+i,0,local,false,child};
            const auto *prior=map_row(*s,s->active,ent);
            if(prior!=s->active+(s->staged_count-1))same_order=false;
            const bool same=prior&&polygon_same2(prior->source,*row.source);
            row.changed=!same||prior->child!=row.child||!same_pose(prior->local,row.local);
            const auto &l=w.config.limits;
            if(same)row.radius=prior->radius;
            else if(!polygon_bounds2(*row.source,l.min_extent,l.max_extent,&row.radius))return {PhysicsStatus::invalid_polygon,ent};
            if(row.child&&row.changed){
                Polygon2D local{};
                if(!polygon_local2(*row.source,row.local,&local)||!polygon_bounds2(local,l.min_extent,l.max_extent,nullptr))
                    return {PhysicsStatus::invalid_polygon,ent};
            }
        }
    }
    // One map serves committed records during comparison, then staged
    // records during geometry preflight/native creation. Sparse-set order
    // need not be sorted; each author uses its exact generation and the
    // native body/compound insertion order is determined by their owners.
    if(s){
        if(!same_order||s->count!=s->staged_count)rebuild_map(*s,s->staged,s->staged_count);
        s->map_is_staged=true;
    }
    return {};
}
const PolygonStage2D *polygon_stage2(const PhysicsWorld2D &w,ecs::EcsEntity ent){
    const auto *s=w.polygons;return s&&s->map_is_staged?map_row(*s,s->staged,ent):nullptr;
}
bool polygon_matches2(const PhysicsWorld2D &w,ecs::EcsEntity ent){
    const auto *row=polygon_stage2(w,ent);return row&&!row->changed;
}
void commit_polygons2(PhysicsWorld2D &w){
    auto *s=w.polygons;if(!s)return;
    for(uint32_t i=0;i<s->staged_count;++i){
        auto &row=s->staged[i];
        if(i>=s->count||s->active[i].entity!=row.entity||row.changed)
            s->active[i]={row.entity,*row.source,row.radius,row.local,row.child};
        row.source=nullptr; // never retain borrowed ECS payload after step
    }
    s->count=s->staged_count;s->map_is_staged=false;
}
void discard_polygons2(PhysicsWorld2D &w){
    auto *s=w.polygons;if(!s)return;
    for(uint32_t i=0;i<s->staged_count;++i)s->staged[i].source=nullptr;
    // A later preflight can reject before native mutation. Keep the
    // committed lookup valid so the next successful retry sees exact
    // unchanged source snapshots rather than rebuilding native geometry.
    if(s->map_is_staged){rebuild_map(*s,s->active,s->count);s->map_is_staged=false;}
}
} // namespace veingine::physics::detail
