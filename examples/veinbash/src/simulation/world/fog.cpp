#include "simulation/world/fog.hpp"
#include "content/content.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
struct Fog {
    const ecs::EcsWorld *world;
    uint32_t cols, rows, cells, players, entity_capacity;
    size_t bytes;
    ecs::EcsEntity *owners;
    uint32_t *owner_index;
    float *previous, *current;
    uint8_t *state;
    uint64_t *revision;
    double *distance,*line,*edges;
    uint32_t *envelope;
};
void fog_destroy(Fog *f){
    if(!f)return;
    free(f->owners);free(f->owner_index);free(f->previous);free(f->current);
    free(f->state);free(f->revision);free(f->distance);free(f->line);free(f->edges);free(f->envelope);free(f);
}
Fog *fog_create(const World &w,const ecs::EcsEntity *owners,uint32_t count,size_t budget){
    const uint32_t cells=map_cell_count(w.map),cols=map_columns(w.map),rows=map_rows(w.map);
    if(!w.ecs||!owners||!count||!cols||!rows||!cells||cells>=INT32_MAX||cols>=INT32_MAX||
       count>SIZE_MAX/cells)return nullptr;
    const size_t n=size_t(cells)*count, line=cols>rows?cols:rows;
    size_t bytes=sizeof(Fog);
    auto account=[&](size_t k,size_t stride){if(bytes>budget||k>(budget-bytes)/stride)return false;bytes+=k*stride;return true;};
    if(!account(count,sizeof(ecs::EcsEntity)+sizeof(uint64_t))||!account(w.max_entities,sizeof(uint32_t))||
       !account(n,2*sizeof(float)+sizeof(uint8_t))||!account(cells,sizeof(double))||
       !account(line,2*sizeof(double)+sizeof(uint32_t))||!account(1,sizeof(double)))return nullptr;
    auto *f=static_cast<Fog *>(calloc(1,sizeof(Fog)));if(!f)return nullptr;
    f->world=w.ecs;f->cols=cols;f->rows=rows;f->cells=cells;f->players=count;f->entity_capacity=w.max_entities;f->bytes=bytes;
    f->owners=static_cast<ecs::EcsEntity *>(calloc(count,sizeof(ecs::EcsEntity)));
    f->owner_index=static_cast<uint32_t *>(calloc(w.max_entities,sizeof(uint32_t)));
    f->previous=static_cast<float *>(calloc(n,sizeof(float)));f->current=static_cast<float *>(calloc(n,sizeof(float)));
    f->state=static_cast<uint8_t *>(calloc(n,1));f->revision=static_cast<uint64_t *>(calloc(count,sizeof(uint64_t)));
    f->distance=static_cast<double *>(calloc(cells,sizeof(double)));
    f->line=static_cast<double *>(calloc(line,sizeof(double)));
    f->edges=static_cast<double *>(calloc(line+1,sizeof(double)));
    f->envelope=static_cast<uint32_t *>(calloc(line,sizeof(uint32_t)));
    if(!f->owners||!f->owner_index||!f->previous||!f->current||!f->state||!f->revision||!f->distance||!f->line||!f->edges||!f->envelope){fog_destroy(f);return nullptr;}
    for(uint32_t i=0;i<count;++i){
        if(!ecs::ecs_alive(w.ecs,owners[i])||owners[i].index>=w.max_entities||f->owner_index[owners[i].index]||
           !ecs::ecs_get_const(w.ecs,owners[i],w.player)){fog_destroy(f);return nullptr;}
        f->owners[i]=owners[i];f->owner_index[owners[i].index]=i+1;f->revision[i]=1;
    }
    return f;
}
static void emitter(Fog *f,const World &w,ecs::EcsEntity owner,scene::Vec3 p,double sight){
    if(!(sight>0)||!isfinite(sight)||owner.index>=f->entity_capacity)return;
    const uint32_t i=f->owner_index[owner.index];uint32_t cell{};
    if(!i||(owner != f->owners[i-1])||!map_world_to_cell(w.map,p.x,p.z,&cell))return;
    // Clamp to the map diagonal before any integer conversion. Multiple
    // emitters in one cell collapse to the greatest radius; no per-unit disk.
    const float r=float(fmin(sight/map_cell_size(w.map),hypot(double(f->cols),double(f->rows))));
    auto &v=f->current[size_t(i-1)*f->cells+cell];v=fmaxf(v,r);
}
static bool collect(Fog *f,const World &w,float sight_scale){
    const ecs::EcsComponent ids[]{w.scene.local,w.owner,w.vision};ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{ids,3},{&w.corpse,1},&q)!=ecs::ECS_OK)return false;
    ecs::EcsStatus result;
    while((result=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t a{},t{},h{},s{},c{};
        const auto *v=static_cast<const Owner *>(ecs::ecs_batch_column(&b,w.owner,&a));
        const auto *p=static_cast<const scene::Transform *>(ecs::ecs_batch_column(&b,w.scene.local,&t));
        const auto *hp=static_cast<const Health *>(ecs::ecs_batch_column(&b,w.health,&h));
        const auto *sight=static_cast<const Vision *>(ecs::ecs_batch_column(&b,w.vision,&s));
        const auto *site=static_cast<const ConstructionState *>(ecs::ecs_batch_column(&b,w.construction_state,&c));
        if(!v||!p||!sight||a!=sizeof(Owner)||t!=sizeof(scene::Transform)||(hp&&h!=sizeof(Health))||s!=sizeof(Vision)||(site&&c!=sizeof(ConstructionState)))return false;
        for(uint32_t i=0;i<b.count;++i)if((!site||site[i].finished)&&(!hp||hp[i].hp>0))emitter(f,w,v[i].owner,p[i].translation,double(sight[i].sight)*sight_scale);
    }
    return result==ecs::ECS_END;
}
// Exact lower envelope of weighted one-dimensional parabolas f[i]+(x-i)^2.
// The separable squared Euclidean distance transform computes the union of
// arbitrary-radius disks in O(map cells), regardless of emitter count/radius.
// Finite source weights are negative squared radii; infinity means absent.
// Envelope vertices and breakpoints are monotonically increasing.
static uint32_t lower_envelope(Fog *f,uint32_t n){
    uint32_t count=0;
    for(uint32_t q=0;q<n;++q){
        const double weight=f->line[q];if(!isfinite(weight))continue;
        double edge=-INFINITY;
        while(count){
            const auto v=f->envelope[count-1];
            edge=((weight+double(q)*q)-(f->line[v]+double(v)*v))/(2.*(double(q)-v));
            if(edge>f->edges[count-1])break;
            --count;
        }
        f->envelope[count]=q;f->edges[count]=count?edge:-INFINITY;
        ++count;
    }
    f->edges[count]=INFINITY;return count;
}
static double distance_at(Fog *f,uint32_t count,uint32_t x,uint32_t &k){
    if(!count)return INFINITY;
    while(k+1<count&&f->edges[k+1]<double(x))++k;
    const auto v=f->envelope[k];const double dx=double(x)-v;
    return f->line[v]+dx*dx;
}
bool fog_update(Fog *f,const World &w,float sight_scale){
    if(!f||f->world!=w.ecs||!w.content||!isfinite(sight_scale)||sight_scale<0||map_cell_count(w.map)!=f->cells||map_columns(w.map)!=f->cols)return false;
    const size_t n=size_t(f->cells)*f->players;
    memset(f->current,0,n*sizeof(float));
    // Player lifetime is checked once per player, not once per emitter.
    for(uint32_t i=0;i<f->players;++i){
        const auto owner=f->owners[i];
        f->owner_index[owner.index]=ecs::ecs_alive(w.ecs,owner)&&ecs::ecs_get_const(w.ecs,owner,w.player)?i+1:0;
    }
    if(!collect(f,w,sight_scale))return false;
    for(uint32_t p=0;p<f->players;++p){
        const auto *src=f->current+size_t(p)*f->cells;auto *old=f->previous+size_t(p)*f->cells;
        if(!memcmp(src,old,size_t(f->cells)*sizeof(float)))continue;
        // First pass along x; second pass along z uses the same scratch and
        // exact lower-envelope transform. One full-map scratch, not per player.
        for(uint32_t z=0;z<f->rows;++z){
            for(uint32_t x=0;x<f->cols;++x){
                const double r=src[size_t(z)*f->cols+x];f->line[x]=r>0?-r*r:INFINITY;
            }
            const auto count=lower_envelope(f,f->cols);uint32_t k=0;
            for(uint32_t x=0;x<f->cols;++x)f->distance[size_t(z)*f->cols+x]=distance_at(f,count,x,k);
        }
        auto *state=f->state+size_t(p)*f->cells;bool changed=false;
        for(uint32_t x=0;x<f->cols;++x){
            for(uint32_t z=0;z<f->rows;++z)f->line[z]=f->distance[size_t(z)*f->cols+x];
            const auto count=lower_envelope(f,f->rows);uint32_t k=0;
            for(uint32_t z=0;z<f->rows;++z){
                auto &cell=state[size_t(z)*f->cols+x];
                const uint8_t next=distance_at(f,count,z,k)<=0?FOG_VISIBLE:cell==FOG_UNKNOWN?FOG_UNKNOWN:FOG_EXPLORED;
                changed|=cell!=next;cell=next;
            }
        }
        memcpy(old,src,size_t(f->cells)*sizeof(float));
        if(changed)++f->revision[p];
    }
    return true;
}
FogCell fog_at(const Fog *f,uint32_t p,uint32_t cell){return f&&p<f->players&&cell<f->cells?FogCell(f->state[size_t(p)*f->cells+cell]):FOG_UNKNOWN;}
FogCell fog_point(const Fog *f,const World &w,uint32_t p,float x,float z){uint32_t i{};return f&&f->world==w.ecs&&map_world_to_cell(w.map,x,z,&i)?fog_at(f,p,i):FOG_UNKNOWN;}
const uint8_t *fog_cells(const Fog *f,uint32_t p){return f&&p<f->players?f->state+size_t(p)*f->cells:nullptr;}
uint64_t fog_revision(const Fog *f,uint32_t p){return f&&p<f->players?f->revision[p]:0;}
size_t fog_bytes(const Fog *f){return f?f->bytes:0;}
}
