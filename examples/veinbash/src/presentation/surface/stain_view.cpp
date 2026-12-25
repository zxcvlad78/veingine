#include "presentation/surface/stain_view.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using surface::StainKey;using surface::StainRecord;
bool less(StainKey a,StainKey b){return a.cell!=b.cell?a.cell<b.cell:a.subcell!=b.subcell?a.subcell<b.subcell:a.fluid<b.fluid;}
bool equal(StainKey a,StainKey b){return !less(a,b)&&!less(b,a);}
bool bit(const uint8_t *bits,uint32_t i){return bits[i/8]&(1u<<(i%8));}
void bit_set(uint8_t *bits,uint32_t i,bool value){const auto mask=uint8_t(1u<<(i%8));if(value)bits[i/8]|=mask;else bits[i/8]&=uint8_t(~mask);}
bool add(size_t &n,size_t count,size_t item){if(count>(SIZE_MAX-n)/item)return false;n+=count*item;return true;}
uint64_t deadline(uint64_t now,uint64_t delta){return delta>UINT64_MAX-now?UINT64_MAX:now+delta;}
uint64_t minimum(uint64_t a,uint64_t b){return a<b?a:b;}
}
struct StainView {
    StainRuntime *runtime;const StainContent *catalog;StainRecord *rows;uint8_t *visible,*dirty;uint32_t *cells;
    uint32_t cell_count,count,dirty_count,capacity,dirty_capacity;size_t bit_bytes;
    uint64_t dry_due{UINT64_MAX},wash_due{UINT64_MAX};bool rebuild{},overflow{},changed{},observing{};StainViewStats stats{};
};
namespace {
void dirty(StainView &v,uint32_t cell){
    if(v.rebuild||bit(v.dirty,cell))return;
    if(v.dirty_count==v.dirty_capacity){v.rebuild=true;return;}
    bit_set(v.dirty,cell,true);v.cells[v.dirty_count++]=cell;
}
void observe(void *opaque,uint32_t cell){auto &v=*static_cast<StainView *>(opaque);if(cell<v.cell_count&&bit(v.visible,cell))dirty(v,cell);}
uint32_t lower(const StainView &v,StainKey key){uint32_t lo=0,hi=v.count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(less(v.rows[mid].key,key))lo=mid+1;else hi=mid;}return lo;}
bool add_row(void *opaque,const StainRecord &row){
    auto &v=*static_cast<StainView *>(opaque);const uint32_t at=lower(v,row.key);
    if(at<v.count&&equal(v.rows[at].key,row.key))return true;
    if(v.count==v.capacity){v.overflow=true;if(at==v.count)return true;--v.count;}
    memmove(v.rows+at+1,v.rows+at,size_t(v.count-at)*sizeof(StainRecord));v.rows[at]=row;++v.count;v.changed=true;return true;
}
bool read_cell(StainView &v,uint32_t cell){
    if(!bit(v.visible,cell))return true;
    ++v.stats.cell_reads;return surface::stain_visit_cell(stain_runtime_state(v.runtime),cell,add_row,&v);
}
bool refill(StainView &v,uint32_t first){
    for(uint32_t cell=first;cell<v.cell_count;++cell){
        if(!bit(v.visible,cell))continue;
        if(v.count==v.capacity&&cell>v.rows[v.count-1].key.cell){v.overflow=true;break;}
        if(!read_cell(v,cell))return false;
    }
    return true;
}
const surface::StainRule *rule(const StainView &v,const StainRecord &r){
    const auto &c=*v.catalog;uint32_t lo=0,hi=c.rule_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;const auto &b=c.rules[mid];if(b.fluid<r.key.fluid||(b.fluid==r.key.fluid&&b.surface<r.surface))lo=mid+1;else hi=mid;}
    return lo<c.rule_count&&c.rules[lo].fluid==r.key.fluid&&c.rules[lo].surface==r.surface?c.rules+lo:nullptr;
}
}
StainView *stain_view_create(StainRuntime *runtime,const StainContent &catalog,uint32_t count,StainViewConfig c){
    if(!runtime||!count||!stain_content_valid(catalog)||!catalog.fluid_count||!c.visible_limit||c.visible_limit>catalog.max_marks||!c.dirty_limit||c.dirty_limit>count)return nullptr;
    const size_t bits=size_t(count)/8+(count%8!=0);size_t bytes=sizeof(StainView);
    if(!add(bytes,bits,2)||!add(bytes,c.visible_limit,sizeof(StainRecord))||!add(bytes,c.dirty_limit,sizeof(uint32_t))||bytes>c.bytes)return nullptr;
    auto *v=static_cast<StainView *>(calloc(1,sizeof(StainView)));if(!v)return nullptr;
    v->runtime=runtime;v->catalog=&catalog;v->cell_count=count;v->bit_bytes=bits;v->capacity=c.visible_limit;v->dirty_capacity=c.dirty_limit;v->dry_due=v->wash_due=UINT64_MAX;
    v->visible=static_cast<uint8_t *>(calloc(bits,1));v->dirty=static_cast<uint8_t *>(calloc(bits,1));v->rows=static_cast<StainRecord *>(malloc(size_t(c.visible_limit)*sizeof(StainRecord)));v->cells=static_cast<uint32_t *>(malloc(size_t(c.dirty_limit)*sizeof(uint32_t)));
    if(!v->visible||!v->dirty||!v->rows||!v->cells||!stain_runtime_observe(runtime,c.bytes-bytes,observe,v)){stain_view_destroy(v);return nullptr;}
    v->observing=true;v->stats.bytes=bytes+surface::stain_observer_bytes(stain_runtime_state(runtime));v->rebuild=true;return v;
}
void stain_view_destroy(StainView *v){if(v){if(v->observing)stain_runtime_unobserve(v->runtime);free(v->visible);free(v->dirty);free(v->rows);free(v->cells);free(v);}}
bool stain_view_visibility(StainView *v,uint32_t cell,bool value){
    if(!v)return true;
    if(cell>=v->cell_count)return false;
    if(bit(v->visible,cell)!=value){bit_set(v->visible,cell,value);dirty(*v,cell);}return true;
}
bool stain_view_refresh(StainView *v){
    if(!v)return true;
    const auto *state=stain_runtime_state(v->runtime);const auto clock=surface::stain_clock(state);
    const bool due=clock.simulation_ns>=v->dry_due||clock.rain_ns>=v->wash_due;
    if(!v->rebuild&&!v->dirty_count&&!due)return true;
    v->changed=false;
    if(v->rebuild){v->changed=v->count!=0;v->count=0;v->overflow=false;++v->stats.rebuilds;if(!refill(*v,0))return false;}
    else if(v->dirty_count){
        const bool capped=v->overflow;const uint32_t previous_cutoff=v->count?v->rows[v->count-1].key.cell:0;
        uint32_t kept=0;for(uint32_t i=0;i<v->count;++i)if(!bit(v->dirty,v->rows[i].key.cell))v->rows[kept++]=v->rows[i];
        const bool removed=v->count!=kept;if(removed)v->changed=true;
        v->count=kept;
        for(uint32_t i=0;i<v->dirty_count;++i)if(!read_cell(*v,v->cells[i]))return false;
        // Previously omitted candidates start at the OLD cutoff, even
        // if a new later dirty mark filled the vacated slot. Revisit that
        // suffix so canonical smaller existing keys cannot be displaced.
        if(capped&&removed&&!refill(*v,previous_cutoff))return false;
    }
    memset(v->dirty,0,v->bit_bytes);v->dirty_count=0;v->rebuild=false;
    // Only selected marks are ever refreshed for actual due integer changes.
    // No whole-authority traversal; visible slice is explicitly bounded.
    v->dry_due=v->wash_due=UINT64_MAX;
    for(uint32_t i=0;i<v->count;++i){auto &r=v->rows[i];StainRecord current{};
        ++v->stats.due_reads;if(!surface::stain_find(state,r.key,&current))return false;
        if(current.volume_ul!=r.volume_ul||current.wet_ul!=r.wet_ul)v->changed=true;
        r=current;const auto *rate=rule(*v,r);if(!rate)return false;
        if(r.wet_ul&&rate->dry_ns_per_ul)v->dry_due=minimum(v->dry_due,deadline(clock.simulation_ns,rate->dry_ns_per_ul-r.dry_remainder_ns));
        if(r.volume_ul&&rate->wash_rain_ns_per_ul)v->wash_due=minimum(v->wash_due,deadline(clock.rain_ns,rate->wash_rain_ns_per_ul-r.wash_remainder_ns));
    }
    if(v->changed){if(v->stats.revision==UINT64_MAX)return false;++v->stats.revision;}
    return true;
}
const StainRecord *stain_view_rows(const StainView *v,uint32_t *count){if(count)*count=v?v->count:0;return v?v->rows:nullptr;}
StainViewStats stain_view_stats(const StainView *v){if(!v)return {};auto stats=v->stats;stats.overflow=v->overflow;stats.count=v->count;return stats;}
}
