#include "simulation/world/fog.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/threading/atomic.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stddef.h>
#include "content/content.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
struct FogScratch {
    double *line,*edges;
    uint32_t *envelope;
    threading::AtomicWord32 occupied;
    bool changed;
};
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
    FogScratch *scratch;
    uint32_t scratch_count;
    jobs::JobPool *pool; // borrowed, owner thread waits for both passes
};
void fog_destroy(Fog *f){
    if(!f)return;
    free(f->owners);free(f->owner_index);free(f->previous);free(f->current);
    free(f->state);free(f->revision);free(f->distance);free(f->line);free(f->edges);free(f->envelope);free(f->scratch);free(f);
}
static bool allocate_scratch(Fog *f,size_t line,uint32_t slots){
    f->scratch=static_cast<FogScratch *>(calloc(slots,sizeof(FogScratch)));
    f->line=static_cast<double *>(calloc(size_t(slots)*line,sizeof(double)));
    f->edges=static_cast<double *>(calloc(size_t(slots)*(line+1),sizeof(double)));
    f->envelope=static_cast<uint32_t *>(calloc(size_t(slots)*line,sizeof(uint32_t)));
    if(!f->scratch||!f->line||!f->edges||!f->envelope){
        free(f->scratch);free(f->line);free(f->edges);free(f->envelope);
        f->scratch=nullptr;f->line=f->edges=nullptr;f->envelope=nullptr;return false;
    }
    for(uint32_t i=0;i<slots;++i)f->scratch[i]={f->line+size_t(i)*line,f->edges+size_t(i)*(line+1),f->envelope+size_t(i)*line,0,false};
    f->scratch_count=slots;return true;
}
Fog *fog_create(const World &w,const ecs::EcsEntity *owners,uint32_t count,size_t budget,jobs::JobPool *pool){
    const uint32_t cells=map_cell_count(w.map),cols=map_columns(w.map),rows=map_rows(w.map);
    if(!w.ecs||!owners||!count||!cols||!rows||!cells||cells>=INT32_MAX||cols>=INT32_MAX||
       count>SIZE_MAX/cells)return nullptr;
    const size_t n=size_t(cells)*count, line=cols>rows?cols:rows;
    size_t bytes=sizeof(Fog);
    auto account=[&](size_t k,size_t stride){if(bytes>budget||k>(budget-bytes)/stride)return false;bytes+=k*stride;return true;};
    if(!account(count,sizeof(ecs::EcsEntity)+sizeof(uint64_t))||!account(w.max_entities,sizeof(uint32_t))||
       !account(n,2*sizeof(float)+sizeof(uint8_t))||!account(cells,sizeof(double)))return nullptr;
    // One line/edge/envelope scratch per simultaneous caller or worker,
    // never a second distance map. Respect the existing Fog byte budget;
    // when it cannot fit every participant, retain exact serial execution.
    const size_t base_bytes=bytes;
    if(!account(line,2*sizeof(double)+sizeof(uint32_t))||!account(1,sizeof(double)+sizeof(FogScratch)))return nullptr;
    const size_t per_slot=bytes-base_bytes;
    const uint32_t workers=jobs::job_worker_count(pool);
    const bool parallel=workers&&workers<UINT32_MAX&&size_t(workers+1)<=(budget-base_bytes)/per_slot&&
        (jobs::job_would_parallel(pool,rows,cols,jobs::job_auto)||jobs::job_would_parallel(pool,cols,rows,jobs::job_auto));
    uint32_t slots=parallel?workers+1:1;
    auto *f=static_cast<Fog *>(calloc(1,sizeof(Fog)));if(!f)return nullptr;
    f->world=w.ecs;f->cols=cols;f->rows=rows;f->cells=cells;f->players=count;f->entity_capacity=w.max_entities;f->bytes=bytes;
    f->owners=static_cast<ecs::EcsEntity *>(calloc(count,sizeof(ecs::EcsEntity)));
    f->owner_index=static_cast<uint32_t *>(calloc(w.max_entities,sizeof(uint32_t)));
    f->previous=static_cast<float *>(calloc(n,sizeof(float)));f->current=static_cast<float *>(calloc(n,sizeof(float)));
    f->state=static_cast<uint8_t *>(calloc(n,1));f->revision=static_cast<uint64_t *>(calloc(count,sizeof(uint64_t)));
    f->distance=static_cast<double *>(calloc(cells,sizeof(double)));
    if(!f->owners||!f->owner_index||!f->previous||!f->current||!f->state||!f->revision||!f->distance){fog_destroy(f);return nullptr;}
    if(!allocate_scratch(f,line,slots)){
        if(slots==1||!allocate_scratch(f,line,1)){fog_destroy(f);return nullptr;}
        slots=1;
    }
    f->bytes=base_bytes+size_t(slots)*per_slot;f->pool=slots>1?pool:nullptr;
    for(uint32_t i=0;i<count;++i){
        if(!ecs::ecs_alive(w.ecs,owners[i])||owners[i].index>=w.max_entities||f->owner_index[owners[i].index]||
           !ecs::ecs_get_const(w.ecs,owners[i],w.player)){fog_destroy(f);return nullptr;}
        f->owners[i]=owners[i];f->owner_index[owners[i].index]=i+1;f->revision[i]=1;
    }
    return f;
}
static void emitter(Fog *f,const World &w,ecs::EcsEntity owner,scene::Vec3 p,double sight,
                    double cell_size,double max_radius){
    if(!(sight>0)||!isfinite(sight)||owner.index>=f->entity_capacity)return;
    const uint32_t i=f->owner_index[owner.index];uint32_t cell{};
    if(!i||(owner != f->owners[i-1])||!map_world_to_cell(w.map,p.x,p.z,&cell))return;
    // Clamp to the map diagonal before any integer conversion. Multiple
    // emitters in one cell collapse to the greatest radius; no per-unit disk.
    const float r=float(fmin(sight/cell_size,max_radius));
    auto &v=f->current[size_t(i-1)*f->cells+cell];v=fmaxf(v,r);
}
static bool collect(Fog *f,const World &w,float sight_scale){
    // The map geometry is immutable during this collection. Compute its
    // cell size and diagonal once, not once for every vision emitter.
    const double cell_size=map_cell_size(w.map),max_radius=hypot(double(f->cols),double(f->rows));
    const ecs::EcsComponent ids[]{w.scene.local,w.owner,w.vision};ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{ids,3},{&w.corpse,1},&q)!=ecs::ECS_OK)return false;
    ecs::EcsStatus result;
    while((result=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t a{},t{},h{},s{},c{};
        const auto *v=static_cast<const Owner *>(ecs::ecs_batch_column_const(&b,w.owner,&a));
        const auto *p=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&b,w.scene.local,&t));
        const auto *hp=static_cast<const Health *>(ecs::ecs_batch_column_const(&b,w.health,&h));
        const auto *sight=static_cast<const Vision *>(ecs::ecs_batch_column_const(&b,w.vision,&s));
        const auto *site=static_cast<const ConstructionState *>(ecs::ecs_batch_column_const(&b,w.construction_state,&c));
        if(!v||!p||!sight||a!=sizeof(Owner)||t!=sizeof(scene::Transform)||(hp&&h!=sizeof(Health))||s!=sizeof(Vision)||(site&&c!=sizeof(ConstructionState)))return false;
        for(uint32_t i=0;i<b.count;++i)if((!site||site[i].finished)&&(!hp||hp[i].hp>0))emitter(f,w,v[i].owner,p[i].translation,double(sight[i].sight)*sight_scale,cell_size,max_radius);
    }
    return result==ecs::ECS_END;
}
// Exact lower envelope of weighted one-dimensional parabolas f[i]+(x-i)^2.
// The separable squared Euclidean distance transform computes the union of
// arbitrary-radius disks in O(map cells), regardless of emitter count/radius.
// Finite source weights are negative squared radii; infinity means absent.
// Envelope vertices and breakpoints are monotonically increasing.
static uint32_t lower_envelope(FogScratch *f,uint32_t n,uint32_t origin){
    uint32_t count=0;
    for(uint32_t q=0;q<n;++q){
        const double weight=f->line[q];if(!isfinite(weight))continue;
        double edge=-INFINITY;
        while(count){
            const auto v=f->envelope[count-1];
            // Keep the original absolute-coordinate arithmetic even when
            // scratch holds a smaller interval. This preserves tie behavior.
            const uint32_t aq=q+origin,av=v+origin;
            edge=((weight+double(aq)*aq)-(f->line[v]+double(av)*av))/(2.*(double(aq)-av));
            if(edge>f->edges[count-1])break;
            --count;
        }
        f->envelope[count]=q;f->edges[count]=count?edge:-INFINITY;
        ++count;
    }
    f->edges[count]=INFINITY;return count;
}
static double distance_at(FogScratch *f,uint32_t count,uint32_t x,uint32_t origin,uint32_t &k){
    if(!count)return INFINITY;
    const uint32_t ax=x+origin;
    while(k+1<count&&f->edges[k+1]<double(ax))++k;
    const auto v=f->envelope[k];const double dx=double(ax)-(v+origin);
    return f->line[v]+dx*dx;
}
static bool prepare(Fog *f,const World &w,float sight_scale){
    if(!f||f->world!=w.ecs||!w.content||!isfinite(sight_scale)||sight_scale<0||map_cell_count(w.map)!=f->cells||map_columns(w.map)!=f->cols)return false;
    const size_t n=size_t(f->cells)*f->players;
    memset(f->current,0,n*sizeof(float));
    // Player lifetime is checked once per player, not once per emitter.
    for(uint32_t i=0;i<f->players;++i){
        const auto owner=f->owners[i];
        f->owner_index[owner.index]=ecs::ecs_alive(w.ecs,owner)&&ecs::ecs_get_const(w.ecs,owner,w.player)?i+1:0;
    }
    return collect(f,w,sight_scale);
}
// The JobPool has at most worker_count + caller concurrent callbacks.
// Each range leases one preallocated line scratch until it completes. Slots
// remain independent even when another participant steals later ranges.
static FogScratch *acquire_scratch(Fog *f){
    if(f->scratch_count==1)return f->scratch;
    for(;;)for(uint32_t i=0;i<f->scratch_count;++i){
        uint32_t expected=0;
        if(threading::atomic_compare_exchange_acquire(f->scratch[i].occupied,expected,1))
            return f->scratch+i;
    }
}
static void release_scratch(Fog *f,FogScratch *scratch){
    if(f->scratch_count>1)threading::atomic_store_release(scratch->occupied,0);
}
struct FogRect {uint32_t x0,z0,x1,z1;};
// All visible cells lie inside the extrema of the actual positive sources
// expanded by the largest physical radius in cells (rounded outward).
// Empty sources give an empty rectangle. No new per-cell data or storage.
static FogRect visible_bounds(const Fog &f,const float *src){
    uint32_t x0=f.cols,z0=f.rows,x1=0,z1=0;float radius=0;
    for(uint32_t z=0;z<f.rows;++z){
        const auto *row=src+size_t(z)*f.cols;bool occupied=false;
        for(uint32_t x=0;x<f.cols;++x){const float r=row[x];if(!(r>0))continue;
            occupied=true;if(x<x0)x0=x;if(x+1>x1)x1=x+1;if(r>radius)radius=r;
        }
        if(occupied){if(z<z0)z0=z;z1=z+1;}
        // If the conservative box already covers the whole map, further
        // sources cannot change it. This keeps full-coverage cases cheap.
        if(occupied&&double(x0)<=radius&&double(z0)<=radius&&
           double(f.cols-x1)<=radius&&double(f.rows-z1)<=radius)return {0,0,f.cols,f.rows};
    }
    if(!x1)return {};
    const uint64_t pad=uint64_t(ceil(double(radius)));
    return {x0>pad?uint32_t(x0-pad):0,z0>pad?uint32_t(z0-pad):0,
            uint32_t(uint64_t(x1)+pad<f.cols?uint64_t(x1)+pad:f.cols),
            uint32_t(uint64_t(z1)+pad<f.rows?uint64_t(z1)+pad:f.rows)};
}
static bool clear_visible(uint8_t *state,uint32_t count){
    bool changed=false;
    for(uint32_t i=0;i<count;++i)if(state[i]==FOG_VISIBLE){state[i]=FOG_EXPLORED;changed=true;}
    return changed;
}
static bool clear_outside(const Fog &f,uint8_t *state,FogRect b){
    if(!b.x0&&!b.z0&&b.x1==f.cols&&b.z1==f.rows)return false;
    bool changed=false;
    // Outside the new box no current emitter can see a cell. Retain all
    // exploration history, including formerly visible cells after motion,
    // death, owner removal or reduced sight. No old rectangle cache needed.
    for(uint32_t z=0;z<f.rows;++z){
        auto *row=state+size_t(z)*f.cols;
        if(z<b.z0||z>=b.z1)changed|=clear_visible(row,f.cols);
        else{changed|=clear_visible(row,b.x0);changed|=clear_visible(row+b.x1,f.cols-b.x1);}
    }
    return changed;
}
struct FogPass {Fog *fog;const float *src;uint8_t *state;FogRect rect;};
static void distance_rows(void *opaque,size_t begin,size_t end){
    auto &pass=*static_cast<FogPass *>(opaque);auto *f=pass.fog;auto *scratch=acquire_scratch(f);
    const auto b=pass.rect;const uint32_t width=b.x1-b.x0;
    for(size_t line=begin;line<end;++line){
        const size_t base=(line+b.z0)*f->cols+b.x0;
        for(uint32_t x=0;x<width;++x){const double r=pass.src[base+x];scratch->line[x]=r>0?-r*r:INFINITY;}
        const auto count=lower_envelope(scratch,width,b.x0);uint32_t k=0;
        for(uint32_t x=0;x<width;++x)f->distance[base+x]=distance_at(scratch,count,x,b.x0,k);
    }
    release_scratch(f,scratch);
}
static void distance_columns(void *opaque,size_t begin,size_t end){
    auto &pass=*static_cast<FogPass *>(opaque);auto *f=pass.fog;auto *scratch=acquire_scratch(f);
    const auto b=pass.rect;const uint32_t height=b.z1-b.z0;
    bool changed=false;
    for(size_t line=begin;line<end;++line){
        const size_t base=size_t(b.z0)*f->cols+b.x0+line;
        for(uint32_t z=0;z<height;++z)scratch->line[z]=f->distance[base+size_t(z)*f->cols];
        const auto count=lower_envelope(scratch,height,b.z0);uint32_t k=0;
        for(uint32_t z=0;z<height;++z){
            auto &cell=pass.state[base+size_t(z)*f->cols];
            const uint8_t next=distance_at(scratch,count,z,b.z0,k)<=0?FOG_VISIBLE:cell==FOG_UNKNOWN?FOG_UNKNOWN:FOG_EXPLORED;
            changed|=cell!=next;cell=next;
        }
    }
    scratch->changed|=changed;
    release_scratch(f,scratch);
}
static void distance_pass(Fog *f,size_t lines,uint64_t points,jobs::JobRangeFn fn,FogPass *pass){
    // Cost per line derives from the actual transform length. Synchronous
    // JobSystem completion is the barrier before processing columns or
    // publishing state/revision. Small/busy pool paths remain serial.
    if(f->pool&&jobs::job_worker_count(f->pool)<f->scratch_count&&
       jobs::job_would_parallel(f->pool,lines,points,jobs::job_auto)&&
       jobs::job_parallel_for(f->pool,lines,points,jobs::job_auto,fn,pass).status==jobs::job_ok)return;
    fn(pass,0,lines);
}
static void apply(Fog *f,bool force){
    for(uint32_t p=0;p<f->players;++p){
        const auto *src=f->current+size_t(p)*f->cells;auto *old=f->previous+size_t(p)*f->cells;
        if(!force&&!memcmp(src,old,size_t(f->cells)*sizeof(float)))continue;
        const auto rect=visible_bounds(*f,src);
        FogPass pass{f,src,f->state+size_t(p)*f->cells,rect};
        const uint32_t width=rect.x1-rect.x0,height=rect.z1-rect.z0;
        bool changed=clear_outside(*f,pass.state,rect);
        if(width&&height){
            distance_pass(f,height,width,distance_rows,&pass);
            for(uint32_t i=0;i<f->scratch_count;++i)f->scratch[i].changed=false;
            distance_pass(f,width,height,distance_columns,&pass);
            for(uint32_t i=0;i<f->scratch_count;++i)changed|=f->scratch[i].changed;
        }
        memcpy(old,src,size_t(f->cells)*sizeof(float));
        if(changed||force)++f->revision[p];
    }
}
bool fog_update(Fog *f,const World &w,float sight_scale){
    if(!prepare(f,w,sight_scale))return false;
    apply(f,false);return true;
}
FogCell fog_at(const Fog *f,uint32_t p,uint32_t cell){return f&&p<f->players&&cell<f->cells?FogCell(f->state[size_t(p)*f->cells+cell]):FOG_UNKNOWN;}
FogCell fog_point(const Fog *f,const World &w,uint32_t p,float x,float z){uint32_t i{};return f&&f->world==w.ecs&&map_world_to_cell(w.map,x,z,&i)?fog_at(f,p,i):FOG_UNKNOWN;}
const uint8_t *fog_cells(const Fog *f,uint32_t p){return f&&p<f->players?f->state+size_t(p)*f->cells:nullptr;}
uint64_t fog_revision(const Fog *f,uint32_t p){return f&&p<f->players?f->revision[p]:0;}
size_t fog_bytes(const Fog *f){return f?f->bytes:0;}
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property checkpoint_fields[]{
    {"player","Player",PropertyType::u64,offsetof(FogCheckpointRow,player),0},
    {"columns","Terrain columns",PropertyType::u32,offsetof(FogCheckpointRow,columns),0},
    {"rows","Terrain rows",PropertyType::u32,offsetof(FogCheckpointRow,rows),0}};
bool checkpoint_valid(const void *p){const auto &r=*static_cast<const FogCheckpointRow *>(p);return r.player&&r.columns&&r.rows;}
size_t stride(const Fog &f){return size_t(f.cells)/8+(f.cells%8!=0);}
uint32_t find_row(const FogCheckpointRow *rows,uint32_t count,uint64_t id){
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(rows[mid].player<id)lo=mid+1;else hi=mid;}
    return lo<count&&rows[lo].player==id?lo:UINT32_MAX;
}
bool compatible(const Fog *f,const World &w,uint32_t count,size_t bytes){
    return f&&count&&f->world==w.ecs&&world_identity_enabled(w)&&count==f->players&&
        f->cols==map_columns(w.map)&&f->rows==map_rows(w.map)&&f->cells==map_cell_count(w.map)&&
        stride(*f)<=SIZE_MAX/count&&bytes==stride(*f)*count;
}
}
const schema::Schema fog_checkpoint_schema{"veinbash.save.fog","Fog history",checkpoint_fields,nullptr,
    {sizeof(FogCheckpointRow),alignof(FogCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(checkpoint_fields)/sizeof(*checkpoint_fields)),false,checkpoint_valid,1};
bool fog_checkpoint_size(const Fog *f,uint32_t *players,size_t *total_bytes){
    if(!f||!players||!total_bytes||!f->players||stride(*f)>SIZE_MAX/f->players)return false;
    *players=f->players;*total_bytes=stride(*f)*f->players;return true;
}
bool fog_checkpoint_capture(const Fog *f,const World &w,FogCheckpointRow *rows,uint32_t count,uint8_t *bits,size_t bytes){
    if(!rows||!bits||!compatible(f,w,count,bytes))return false;
    for(uint32_t i=0;i<count;++i){
        const auto owner=f->owners[i];const auto id=world_identity(w,owner);
        if(!id||!ecs::ecs_has(w.ecs,owner,w.player))return false;
        rows[i]={id,f->cols,f->rows};
    }
    algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){return a.player<b.player;});
    memset(bits,0,bytes);
    const auto n=stride(*f);
    for(uint32_t i=0;i<count;++i){
        const auto row=find_row(rows,count,world_identity(w,f->owners[i]));
        if(row==UINT32_MAX)return false;
        auto *dst=bits+size_t(row)*n;const auto *src=f->state+size_t(i)*f->cells;
        for(uint32_t j=0;j<f->cells;++j){
            if(src[j]>FOG_VISIBLE)return false;
            if(src[j]!=FOG_UNKNOWN)dst[j/8]|=uint8_t(1u<<(j%8));
        }
    }
    return true;
}
bool fog_checkpoint_restore(Fog *f,const World &w,float sight_scale,const FogCheckpointRow *rows,uint32_t count,
                            const uint8_t *bits,size_t bytes){
    if(!rows||!bits||!compatible(f,w,count,bytes))return false;
    const auto n=stride(*f);const auto tail=f->cells%8;
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];
        if(!schema::schema_value_valid(fog_checkpoint_schema,&r)||r.columns!=f->cols||r.rows!=f->rows||
           (i&&rows[i-1].player>=r.player)||(tail&&(bits[size_t(i)*n+n-1]&uint8_t(0xffu<<tail))))return false;
    }
    // Every actual candidate player must occur exactly once; sorted unique
    // input of equal cardinality excludes unknown/foreign extra rows.
    for(uint32_t i=0;i<count;++i){
        const auto e=f->owners[i];const auto id=world_identity(w,e);
        if(!id||!ecs::ecs_has(w.ecs,e,w.player)||find_row(rows,count,id)==UINT32_MAX)return false;
    }
    if(!prepare(f,w,sight_scale))return false; // only derived scratch changed on failure
    for(uint32_t i=0;i<count;++i){
        const auto row=find_row(rows,count,world_identity(w,f->owners[i]));
        auto *dst=f->state+size_t(i)*f->cells;const auto *src=bits+size_t(row)*n;
        for(uint32_t j=0;j<f->cells;++j)dst[j]=(src[j/8]&(1u<<(j%8)))?FOG_EXPLORED:FOG_UNKNOWN;
    }
    apply(f,true);return true;
}
}
