#include "world_internal.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::physics::detail {
namespace {
struct Key {
    assets::AssetHandle handle{};
    uint64_t revision{};
    float margin{};
};
struct Record {
    Key key{};
    uint32_t backend_slot{none};
};
struct Cache {
    Record *records{};
    uint32_t *map{};
    uint32_t count{};
};
bool equal(const Key &a,const Key &b){
    return a.handle.owner==b.handle.owner&&a.handle.slot==b.handle.slot&&a.handle.generation==b.handle.generation&&
        a.revision==b.revision&&a.margin==b.margin;
}
uint64_t hash(const Key &key){
    uint32_t bits{};const float margin=key.margin==0?0:key.margin;memcpy(&bits,&margin,sizeof(bits));
    uint64_t h=key.handle.owner^(uint64_t(key.handle.slot)<<32)^key.handle.generation;
    h^=key.revision*UINT64_C(0x9e3779b97f4a7c15);h^=uint64_t(bits)*UINT64_C(0xbf58476d1ce4e5b9);
    h^=h>>30;h*=UINT64_C(0xbf58476d1ce4e5b9);h^=h>>27;h*=UINT64_C(0x94d049bb133111eb);return h^(h>>31);
}
uint32_t home(const Cache &c,uint32_t mask,const Key &key){
    uint32_t i=uint32_t(hash(key))&mask;
    while(c.map[i]&&!equal(c.records[c.map[i]-1].key,key))i=(i+1)&mask;
    return i;
}
struct Point {double x,y,z;};
Point point(const assets::MeshData &mesh,uint32_t i){
    const auto *v=assets::mesh_vertex(mesh,i).position;
    return {v[0],v[1],v[2]};
}
Point difference(Point a,Point b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Point cross(Point a,Point b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
double dot(Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;}
bool geometry_valid(const PhysicsConfig &cfg,const assets::MeshData &mesh,float margin){
    if(mesh.frames!=1||mesh.count<4||mesh.count>cfg.mesh_colliders.max_vertices||!mesh.vertices)return false;
    const double limit=double(cfg.limits.max_extent)-margin;
    if(limit<=0)return false;
    const Point origin=point(mesh,0);
    Point lo=origin,hi=origin,edge{};double farthest=0;
    for(uint32_t i=0;i<mesh.count;++i){
        const auto p=point(mesh,i);
        if(!isfinite(p.x)||!isfinite(p.y)||!isfinite(p.z)||fabs(p.x)>limit||fabs(p.y)>limit||fabs(p.z)>limit)return false;
        lo={fmin(lo.x,p.x),fmin(lo.y,p.y),fmin(lo.z,p.z)};
        hi={fmax(hi.x,p.x),fmax(hi.y,p.y),fmax(hi.z,p.z)};
        const auto d=difference(p,origin);const double dist=dot(d,d);
        if(dist>farthest){farthest=dist;edge=d;}
    }
    const double min_extent=cfg.limits.min_extent,min_squared=min_extent*min_extent;
    const double half_width=.5*fmin(hi.x-lo.x,fmin(hi.y-lo.y,hi.z-lo.z));
    if(half_width<min_extent||margin>=half_width||farthest<min_squared)return false;
    // A nondegenerate tetrahedron must exist in the source. Three linear
    // passes with double intermediate products; no quadratic triangle scan,
    // no assumption about indices, duplicate render vertices or winding.
    Point normal{};double area=0;
    for(uint32_t i=1;i<mesh.count;++i){
        const auto n=cross(edge,difference(point(mesh,i),origin));const double squared=dot(n,n);
        if(squared>area){area=squared;normal=n;}
    }
    if(area<farthest*min_squared)return false;
    double height=0;
    for(uint32_t i=1;i<mesh.count;++i)height=fmax(height,fabs(dot(normal,difference(point(mesh,i),origin))));
    return height*height>=area*min_squared;
}
}
struct HullState {
    Cache active{},staged{};
    uint32_t *rows{},*slots{};
    bool *reserved{};
    uint32_t map_size{},source_count{},gathered{};
};
bool hull_state_create(PhysicsWorld &w){
    const uint32_t cap=w.config.mesh_colliders.max_shapes;if(!cap)return true;
    uint32_t map_size=2;while(map_size<cap*2u)map_size*=2u;
    const uint64_t bytes=sizeof(HullState)+uint64_t(cap)*(2*sizeof(Record)+sizeof(bool))+
        uint64_t(map_size)*2*sizeof(uint32_t)+uint64_t(w.config.max_bodies)*2*sizeof(uint32_t);
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<HullState *>(calloc(1,sizeof(HullState)));if(!s)return false;w.hulls=s;
    s->map_size=map_size;
    s->active.records=static_cast<Record *>(calloc(cap,sizeof(Record)));
    s->staged.records=static_cast<Record *>(calloc(cap,sizeof(Record)));
    s->active.map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    s->staged.map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    s->rows=static_cast<uint32_t *>(calloc(w.config.max_bodies,sizeof(uint32_t)));
    s->slots=static_cast<uint32_t *>(calloc(w.config.max_bodies,sizeof(uint32_t)));
    s->reserved=static_cast<bool *>(calloc(cap,sizeof(bool)));
    if(!s->active.records||!s->staged.records||!s->active.map||!s->staged.map||!s->rows||!s->slots||!s->reserved)return false;
    w.bytes+=size_t(bytes);return true;
}
void hull_state_destroy(HullState *s){
    if(!s)return;
    free(s->reserved);free(s->slots);free(s->rows);free(s->active.map);free(s->staged.map);
    free(s->active.records);free(s->staged.records);free(s);
}
void hull_state_stats(const PhysicsWorld &w,PhysicsStats *out){
    if(w.hulls){out->convex_shapes=w.hulls->active.count;out->convex_shape_capacity=w.config.mesh_colliders.max_shapes;}
}
PhysicsResult hull_begin(PhysicsWorld &w){
    // One dense sparse batch, no per-body source lookup in primitive worlds.
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.mesh_source,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status!=ecs::ECS_OK&&status!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    if(!w.hulls)return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::unsupported,b.count?b.entities[0]:ecs::EcsEntity{}};
    auto &s=*w.hulls;s.staged.count=0;s.source_count=b.count;s.gathered=0;
    memset(s.staged.map,0,size_t(s.map_size)*sizeof(uint32_t));
    memset(s.reserved,0,size_t(w.config.mesh_colliders.max_shapes)*sizeof(bool));return {};
}
PhysicsResult gather_hull(PhysicsWorld &w,uint32_t row,ecs::EcsEntity entity,const Collider3D &collider){
    const bool is_hull=collider.shape==Shape3D::convex_mesh;
    if(!w.hulls)return {is_hull?PhysicsStatus::unsupported:PhysicsStatus::ok,is_hull?entity:ecs::EcsEntity{}};
    auto &s=*w.hulls;s.rows[row]=none;
    if(!is_hull)return {};
    const auto *source=static_cast<const MeshColliderSource3D *>(ecs::ecs_get_const(w.ecs,entity,w.ids.mesh_source));
    const auto invalid=PhysicsResult{PhysicsStatus::invalid_mesh,entity};
    if(!source)return invalid;
    ++s.gathered;
    const auto &cfg=w.config.mesh_colliders;
    const auto *end=static_cast<const char *>(memchr(source->path,0,sizeof(source->path)));
    if(!end||end==source->path||!assets::asset_matches_key(cfg.server,source->handle,cfg.type,source->path,size_t(end-source->path),source->variant))return invalid;
    assets::AssetInfo info{};
    if(assets::asset_info(cfg.server,source->handle,&info)!=assets::ASSET_OK||info.state!=assets::ASSET_READY||!info.revision)return invalid;
    const Key key{source->handle,info.revision,collider.convex_margin};
    const uint32_t pos=home(s.staged,s.map_size-1,key);
    if(s.staged.map[pos]){s.rows[row]=s.staged.map[pos]-1;return {};}
    if(s.staged.count==cfg.max_shapes)return {PhysicsStatus::mesh_capacity,entity};
    const uint32_t previous=home(s.active,s.map_size-1,key);uint32_t backend_slot=none;
    if(s.active.map[previous]){
        backend_slot=s.active.records[s.active.map[previous]-1].backend_slot;s.reserved[backend_slot]=true;
    }else{
        const auto *mesh=static_cast<const assets::MeshData *>(assets::asset_get(cfg.server,source->handle,cfg.type));
        if(!schema::schema_value_valid(mesh_collider_source_schema(),source)||!mesh||!geometry_valid(w.config,*mesh,key.margin))return invalid;
    }
    const uint32_t next=s.staged.count++;
    s.staged.records[next]={key,backend_slot};s.staged.map[pos]=next+1;s.rows[row]=next;return {};
}
PhysicsResult prepare_hulls(PhysicsWorld &w){
    if(!w.hulls)return {};
    auto &s=*w.hulls;
    // A source on a primitive or missing body must not silently disappear.
    // Normal case proved by exact count; only malformed mappings need a scan.
    if(s.source_count!=s.gathered){
        ecs::EcsQuery q{};ecs::EcsBatch b{};
        if(ecs::ecs_query_begin(w.ecs,{&w.ids.mesh_source,1},{},&q)!=ecs::ECS_OK||
           ecs::ecs_query_next(&q,&b)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];
            const auto *c=static_cast<const Collider3D *>(ecs::ecs_get_const(w.ecs,e,w.ids.collider));
            if(!c||!ecs::ecs_has(w.ecs,e,w.ids.body)||c->shape!=Shape3D::convex_mesh)return {PhysicsStatus::invalid_mesh,e};
        }
        return {PhysicsStatus::invalid,{}};
    }
    uint32_t slot=0;
    for(uint32_t i=0;i<s.staged.count;++i){
        auto &record=s.staged.records[i];if(record.backend_slot!=none)continue;
        while(slot<w.config.mesh_colliders.max_shapes&&s.reserved[slot])++slot;
        if(slot==w.config.mesh_colliders.max_shapes)return {PhysicsStatus::invalid,{}};
        record.backend_slot=slot;s.reserved[slot++]=true;
    }
    return {};
}
bool hull_matches(const PhysicsWorld &w,uint32_t row,uint32_t slot){
    if(!w.hulls)return true;
    const auto &s=*w.hulls;const uint32_t a=s.rows[row],b=s.slots[slot];
    if(a==none||b==none)return a==b;
    return equal(s.staged.records[a].key,s.active.records[b].key);
}
bool add_hull_body(PhysicsWorld &w,uint32_t row,uint32_t slot,const Row &r){
    const auto &s=*w.hulls;const auto &record=s.staged.records[s.rows[row]];
    const auto &cfg=w.config.mesh_colliders;
    const auto *mesh=static_cast<const assets::MeshData *>(assets::asset_get(cfg.server,record.key.handle,cfg.type));
    return mesh&&w.backend.add_convex_mesh(w.context,slot,record.backend_slot,*r.body,*r.collider,r.state,*mesh);
}
void commit_hulls(PhysicsWorld &w,uint32_t row_count){
    if(!w.hulls)return;
    auto &s=*w.hulls;
    for(uint32_t i=0;i<row_count;++i)s.slots[w.rows[i].slot]=s.rows[i];
    const auto old=s.active;s.active=s.staged;s.staged=old;
}
} // namespace veingine::physics::detail
