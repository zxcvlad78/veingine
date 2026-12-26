#include "world_internal.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::physics::detail {
namespace {
struct Key {
    assets::AssetHandle handle{};
    uint64_t revision{};
    float margin{};
    Shape3D kind{};
};
struct Record {
    Key key{};
    uint32_t backend_slot{none};
    double radius{}; // conservative local Bounding sphere, including margin
    ecs::EcsEntity source_entity{}; // representative authored row for native preflight diagnostics
};
struct Cache {
    Record *records{};
    uint32_t *map{};
    uint32_t count{},convex_count{};
};
bool equal(const Key &a,const Key &b){
    return a.handle.owner==b.handle.owner&&a.handle.slot==b.handle.slot&&a.handle.generation==b.handle.generation&&
        a.revision==b.revision&&a.margin==b.margin&&a.kind==b.kind;
}
uint64_t hash(const Key &key){
    uint32_t bits{};const float margin=key.margin==0?0:key.margin;memcpy(&bits,&margin,sizeof(bits));
    uint64_t h=key.handle.owner^(uint64_t(key.handle.slot)<<32)^key.handle.generation;
    h^=uint64_t(key.kind)*UINT64_C(0xd6e8feb86659fd93);h^=key.revision*UINT64_C(0x9e3779b97f4a7c15);h^=uint64_t(bits)*UINT64_C(0xbf58476d1ce4e5b9);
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
bool position_valid(Point p,double limit){
    return isfinite(p.x)&&isfinite(p.y)&&isfinite(p.z)&&fabs(p.x)<=limit&&fabs(p.y)<=limit&&fabs(p.z)<=limit;
}
bool convex_valid(const PhysicsConfig &cfg,const assets::MeshData &mesh,float margin,double limit,double *radius){
    if(mesh.count<4)return false;
    const Point origin=point(mesh,0);
    Point lo=origin,hi=origin,edge{};double farthest=0;
    for(uint32_t i=0;i<mesh.count;++i){
        const auto p=point(mesh,i);if(!position_valid(p,limit))return false;
        lo={fmin(lo.x,p.x),fmin(lo.y,p.y),fmin(lo.z,p.z)};
        hi={fmax(hi.x,p.x),fmax(hi.y,p.y),fmax(hi.z,p.z)};
        const auto d=difference(p,origin);const double dist=dot(d,d);
        if(dist>farthest){farthest=dist;edge=d;}
    }
    const double min_extent=cfg.limits.min_extent,min_squared=min_extent*min_extent;
    const double half_width=.5*fmin(hi.x-lo.x,fmin(hi.y-lo.y,hi.z-lo.z));
    const Point far{fmax(fabs(lo.x),fabs(hi.x)),fmax(fabs(lo.y),fabs(hi.y)),fmax(fabs(lo.z),fabs(hi.z))};
    *radius=sqrt(dot(far,far))+margin;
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
bool triangles_valid(const PhysicsConfig &cfg,const assets::MeshData &mesh,double limit){
    const uint32_t count=mesh.index_count?mesh.index_count:mesh.count;
    if(count<3||count%3||count/3>cfg.mesh_colliders.max_triangles||(mesh.index_count&&!mesh.indices))return false;
    for(uint32_t i=0;i<mesh.count;++i)if(!position_valid(point(mesh,i),limit))return false;
    const double min_squared=double(cfg.limits.min_extent)*cfg.limits.min_extent;
    for(uint32_t i=0;i<count;i+=3){
        const uint32_t a=mesh.index_count?mesh.indices[i]:i,b=mesh.index_count?mesh.indices[i+1]:i+1,c=mesh.index_count?mesh.indices[i+2]:i+2;
        if(a>=mesh.count||b>=mesh.count||c>=mesh.count)return false;
        const auto pa=point(mesh,a),pb=point(mesh,b),pc=point(mesh,c);
        const auto ab=difference(pb,pa),ac=difference(pc,pa),bc=difference(pc,pb);
        const double longest=fmax(dot(ab,ab),fmax(dot(ac,ac),dot(bc,bc)));
        const auto n=cross(ab,ac);
        // Absent/collinear/repeated/too thin triangles are rejected, not
        // silently discarded. Minimum altitude is authored in metres.
        const double normal_squared=dot(n,n);
        if(longest<min_squared||normal_squared<longest*min_squared||normal_squared<double(FLT_EPSILON)*FLT_EPSILON||normal_squared>FLT_MAX)return false;
        // Bullet's ordinary float triangle normal must also survive float
        // subtraction/cross/normalization, not just ideal double geometry.
        const scene::Vec3 abf{float(pb.x)-float(pa.x),float(pb.y)-float(pa.y),float(pb.z)-float(pa.z)};
        const scene::Vec3 acf{float(pc.x)-float(pa.x),float(pc.y)-float(pa.y),float(pc.z)-float(pa.z)};
        const scene::Vec3 nf{abf.y*acf.z-abf.z*acf.y,abf.z*acf.x-abf.x*acf.z,abf.x*acf.y-abf.y*acf.x};
        const float sq=nf.x*nf.x+nf.y*nf.y+nf.z*nf.z;
        if(!isfinite(sq)||sq<FLT_EPSILON*FLT_EPSILON)return false;
    }
    return true;
}
bool geometry_valid(const PhysicsConfig &cfg,const assets::MeshData &mesh,const Key &key,double *radius){
    if(mesh.frames!=1||!mesh.count||mesh.count>cfg.mesh_colliders.max_vertices||!mesh.vertices)return false;
    const double limit=double(cfg.limits.max_extent)-key.margin;
    return limit>0&&(key.kind==Shape3D::convex_mesh?convex_valid(cfg,mesh,key.margin,limit,radius):triangles_valid(cfg,mesh,limit));
}
}
struct MeshColliderState {
    Cache active{},staged{};
    uint32_t *rows{},*slots{};
    bool *reserved{};
    uint32_t map_size{},source_count{},gathered{};
};
bool mesh_state_create(PhysicsWorld &w){
    const uint32_t cap=w.config.mesh_colliders.max_shapes;if(!cap)return true;
    uint32_t map_size=2;while(map_size<cap*2u)map_size*=2u;
    const uint64_t bytes=sizeof(MeshColliderState)+uint64_t(cap)*(2*sizeof(Record)+sizeof(bool))+
        uint64_t(map_size)*2*sizeof(uint32_t)+uint64_t(w.config.max_bodies)*2*sizeof(uint32_t);
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<MeshColliderState *>(calloc(1,sizeof(MeshColliderState)));if(!s)return false;w.mesh_state=s;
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
void mesh_state_destroy(MeshColliderState *s){
    if(!s)return;
    free(s->reserved);free(s->slots);free(s->rows);free(s->active.map);free(s->staged.map);
    free(s->active.records);free(s->staged.records);free(s);
}
void mesh_state_stats(const PhysicsWorld &w,PhysicsStats *out){
    if(w.mesh_state){
        out->mesh_shapes=w.mesh_state->active.count;out->mesh_shape_capacity=w.config.mesh_colliders.max_shapes;
        out->convex_shapes=w.mesh_state->active.convex_count;out->triangle_shapes=out->mesh_shapes-out->convex_shapes;
    }
}
PhysicsResult mesh_begin(PhysicsWorld &w){
    // One dense sparse batch, no per-body source lookup in primitive worlds.
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.mesh_source,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status!=ecs::ECS_OK&&status!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    if(!w.mesh_state)return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::unsupported,b.count?b.entities[0]:ecs::EcsEntity{}};
    auto &s=*w.mesh_state;s.staged.count=0;s.staged.convex_count=0;s.source_count=b.count;s.gathered=0;
    memset(s.staged.map,0,size_t(s.map_size)*sizeof(uint32_t));
    memset(s.reserved,0,size_t(w.config.mesh_colliders.max_shapes)*sizeof(bool));return {};
}
PhysicsResult stage_mesh_reference(PhysicsWorld &w,ecs::EcsEntity entity,const Collider3D &collider,uint32_t *record){
    *record=none;
    const bool is_mesh=mesh_shape(collider.shape);
    if(!is_mesh)return {};
    if(!w.mesh_state)return {PhysicsStatus::unsupported,entity};
    auto &s=*w.mesh_state;
    const bool convex=collider.shape==Shape3D::convex_mesh;
    if(!(w.backend.capabilities&(convex?physics_convex_mesh_any:physics_triangle_mesh))||
       (!convex&&!w.config.mesh_colliders.max_triangles)||
       (convex&&collider.convex_margin!=0&&!(w.backend.capabilities&physics_convex_mesh)))return {PhysicsStatus::unsupported,entity};
    const auto *source=static_cast<const MeshColliderSource3D *>(ecs::ecs_get_const(w.ecs,entity,w.ids.mesh_source));
    const auto invalid=PhysicsResult{PhysicsStatus::invalid_mesh,entity};
    if(!source)return invalid;
    ++s.gathered;
    const auto &cfg=w.config.mesh_colliders;
    const auto *end=static_cast<const char *>(memchr(source->path,0,sizeof(source->path)));
    if(!end||end==source->path||!assets::asset_matches_key(cfg.server,source->handle,cfg.type,source->path,size_t(end-source->path),source->variant))return invalid;
    assets::AssetInfo info{};
    if(assets::asset_info(cfg.server,source->handle,&info)!=assets::ASSET_OK||info.state!=assets::ASSET_READY||!info.revision)return invalid;
    const Key key{source->handle,info.revision,collider.convex_margin,collider.shape};
    const uint32_t pos=home(s.staged,s.map_size-1,key);
    if(s.staged.map[pos]){*record=s.staged.map[pos]-1;return {};}
    if(s.staged.count==cfg.max_shapes)return {PhysicsStatus::mesh_capacity,entity};
    const uint32_t previous=home(s.active,s.map_size-1,key);uint32_t backend_slot=none;double radius=0;
    if(s.active.map[previous]){
        const auto &old=s.active.records[s.active.map[previous]-1];
        backend_slot=old.backend_slot;radius=old.radius;s.reserved[backend_slot]=true;
    }else{
        const auto *mesh=static_cast<const assets::MeshData *>(assets::asset_get(cfg.server,source->handle,cfg.type));
        if(!schema::schema_value_valid(mesh_collider_source_schema(),source)||!mesh||!geometry_valid(w.config,*mesh,key,&radius))return invalid;
    }
    const uint32_t next=s.staged.count++;if(convex)++s.staged.convex_count;
    s.staged.records[next]={key,backend_slot,radius,entity};s.staged.map[pos]=next+1;*record=next;return {};
}
PhysicsResult gather_mesh(PhysicsWorld &w,uint32_t row,ecs::EcsEntity entity,const Collider3D &collider){
    if(!w.mesh_state)return {mesh_shape(collider.shape)?PhysicsStatus::unsupported:PhysicsStatus::ok,mesh_shape(collider.shape)?entity:ecs::EcsEntity{}};
    return stage_mesh_reference(w,entity,collider,&w.mesh_state->rows[row]);
}
PhysicsResult skip_orphan_mesh(PhysicsWorld &w,ecs::EcsEntity entity,const Collider3D &collider){
    // Inactive child never uses a solver resource; the source can remain
    // unresolved until explicitly rebound to a live compound root.
    if(!mesh_shape(collider.shape))return {};
    if(!w.mesh_state||!(w.backend.capabilities&physics_convex_mesh_any))return {PhysicsStatus::unsupported,entity};
    if(!ecs::ecs_has(w.ecs,entity,w.ids.mesh_source))return {PhysicsStatus::invalid_mesh,entity};
    ++w.mesh_state->gathered;return {};
}
PhysicsResult prepare_meshes(PhysicsWorld &w){
    if(!w.mesh_state)return {};
    auto &s=*w.mesh_state;
    // A source on a primitive or missing body must not silently disappear.
    // Normal case proved by exact count; only malformed mappings need a scan.
    if(s.source_count!=s.gathered){
        ecs::EcsQuery q{};ecs::EcsBatch b{};
        if(ecs::ecs_query_begin(w.ecs,{&w.ids.mesh_source,1},{},&q)!=ecs::ECS_OK||
           ecs::ecs_query_next(&q,&b)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];
            const auto *c=static_cast<const Collider3D *>(ecs::ecs_get_const(w.ecs,e,w.ids.collider));
            if(!c||(!ecs::ecs_has(w.ecs,e,w.ids.body)&&!ecs::ecs_has(w.ecs,e,w.ids.compound_child))||!mesh_shape(c->shape))return {PhysicsStatus::invalid_mesh,e};
        }
        return {PhysicsStatus::invalid,{}};
    }
    uint32_t slot=0;
    for(uint32_t i=0;i<s.staged.count;++i){
        auto &record=s.staged.records[i];if(record.backend_slot!=none)continue;
        while(slot<w.config.mesh_colliders.max_shapes&&s.reserved[slot])++slot;
        if(slot==w.config.mesh_colliders.max_shapes)return {PhysicsStatus::invalid,{}};
        record.backend_slot=slot;s.reserved[slot++]=true;
        if(w.backend.prepare_mesh){
            const auto &cfg=w.config.mesh_colliders;
            const auto *mesh=static_cast<const assets::MeshData *>(assets::asset_get(cfg.server,record.key.handle,cfg.type));
            const Collider3D collider{record.key.kind,{},record.key.margin};
            if(!mesh||!w.backend.prepare_mesh(w.context,record.backend_slot,collider,*mesh))
                return {PhysicsStatus::invalid_mesh,record.source_entity};
        }
    }
    return {};
}
bool mesh_reference_matches(const PhysicsWorld &w,uint32_t staged,uint32_t active){
    if(staged==none||active==none)return staged==active;
    const auto &s=*w.mesh_state;
    return equal(s.staged.records[staged].key,s.active.records[active].key);
}
bool mesh_matches(const PhysicsWorld &w,uint32_t row,uint32_t slot){
    if(!w.mesh_state)return true;
    const auto &s=*w.mesh_state;return mesh_reference_matches(w,s.rows[row],s.slots[slot]);
}
double mesh_reference_radius(const PhysicsWorld &w,uint32_t staged){
    return w.mesh_state->staged.records[staged].radius;
}
const assets::MeshData *mesh_reference_payload(const PhysicsWorld &w,uint32_t staged,uint32_t *backend_slot){
    const auto &record=w.mesh_state->staged.records[staged];
    const auto &cfg=w.config.mesh_colliders;*backend_slot=record.backend_slot;
    return static_cast<const assets::MeshData *>(assets::asset_get(cfg.server,record.key.handle,cfg.type));
}
bool add_mesh_body(PhysicsWorld &w,uint32_t row,uint32_t slot,const Row &r,bool sensor){
    uint32_t backend_slot{};const auto *mesh=mesh_reference_payload(w,w.mesh_state->rows[row],&backend_slot);
    return mesh&&w.backend.add_mesh(w.context,slot,backend_slot,*r.body,*r.collider,r.state,*mesh,sensor);
}
void commit_meshes(PhysicsWorld &w,uint32_t row_count){
    if(!w.mesh_state)return;
    auto &s=*w.mesh_state;
    for(uint32_t i=0;i<row_count;++i)s.slots[w.rows[i].slot]=s.rows[i];
    const auto old=s.active;s.active=s.staged;s.staged=old;
}
} // namespace veingine::physics::detail
