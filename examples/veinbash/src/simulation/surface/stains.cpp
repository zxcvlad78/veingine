#include "simulation/surface/stains.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::surface {
namespace {
constexpr uint32_t none=UINT32_MAX;
constexpr uint64_t rain_denominator=UINT16_MAX;
struct CellSlot {uint32_t cell,head;}; // head index+1, zero means empty
struct Observer {CellSlot *cells;uint32_t *next,*prior;size_t bytes;StainChanged changed;void *context;};
struct Entry {StainRecord record;uint64_t update_ns,rain_ns,expiry;uint32_t rule,heap_pos,hash_pos;bool expires;};
bool key_less(StainKey a,StainKey b){return a.cell!=b.cell?a.cell<b.cell:a.subcell!=b.subcell?a.subcell<b.subcell:a.fluid<b.fluid;}
bool key_equal(StainKey a,StainKey b){return a.cell==b.cell&&a.subcell==b.subcell&&a.fluid==b.fluid;}
bool pair_less(uint32_t f,uint32_t s,uint32_t fluid,uint32_t surface){return f!=fluid?f<fluid:s<surface;}
uint32_t rule_find(const StainConfig &c,uint32_t fluid,uint32_t surface){
    uint32_t lo=0,hi=c.rule_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;const auto &r=c.rules[mid];if(pair_less(r.fluid,r.surface,fluid,surface))lo=mid+1;else hi=mid;}
    return lo<c.rule_count&&c.rules[lo].fluid==fluid&&c.rules[lo].surface==surface?lo:none;
}
bool key_valid(const StainConfig &c,StainKey k){return k.cell<uint64_t(c.columns)*c.rows&&k.subcell<uint64_t(c.subcells_per_axis)*c.subcells_per_axis&&k.fluid<c.fluid_count;}
bool clock_valid(const StainClock &c){return c.rain_ns<=c.simulation_ns&&c.rain_fraction<rain_denominator&&
    (c.rain_ns<c.simulation_ns||!c.rain_fraction)&&(c.has_batch?c.last_batch_ns<=c.simulation_ns:!c.last_batch_ns);}
bool add_bytes(size_t &n,size_t count,size_t item){if(count>(SIZE_MAX-n)/item)return false;n+=count*item;return true;}
uint32_t table_capacity(uint32_t cap){
    if(!cap||cap>UINT32_MAX/2)return 0;
    uint32_t table=2;while(table<cap*2){if(table>UINT32_MAX/2)return 0;table*=2;}return table;
}
// FNV-1a over the three canonical u32 fields, then a power-of-two mask.
uint32_t hash_key(StainKey k){uint32_t h=UINT32_C(2166136261);const uint32_t words[]{k.cell,k.subcell,k.fluid};
    for(auto word:words)for(uint32_t i=0;i<sizeof(word);++i){h^=uint8_t(word>>(8*i));h*=UINT32_C(16777619);}
    return h;}
// Whole-unit quotient plus exact fractional residual without overflowing
// delta+remainder. Disabled rates preserve no residual.
uint64_t elapsed_units(uint64_t delta,uint64_t rate,uint64_t &remainder){
    if(!rate){remainder=0;return 0;}
    uint64_t q=delta/rate,r=delta%rate;
    if(r>=rate-remainder){++q;r-=rate-remainder;}else r+=remainder;
    remainder=r;return q;
}
uint32_t subtract(uint32_t value,uint64_t amount){return amount>=value?0:value-uint32_t(amount);}
uint32_t saturate(uint32_t a,uint32_t b,uint32_t cap){return b>=cap-a?cap:a+b;}
StainRecord evaluate(const Entry &e,const StainRule &r,const StainClock &clock){
    auto out=e.record;
    const auto dry=elapsed_units(clock.simulation_ns-e.update_ns,r.dry_ns_per_ul,out.dry_remainder_ns);
    out.wet_ul=subtract(out.wet_ul,dry);
    const auto wash=elapsed_units(clock.rain_ns-e.rain_ns,r.wash_rain_ns_per_ul,out.wash_remainder_ns);
    out.volume_ul=subtract(out.volume_ul,wash);out.wet_ul=subtract(out.wet_ul,wash);
    if(!out.wet_ul)out.dry_remainder_ns=0;
    if(!out.volume_ul)out.wash_remainder_ns=0;
    return out;
}
void expiry(Entry &e,const StainRule &r){
    e.expires=false;e.expiry=0;
    const auto rate=r.wash_rain_ns_per_ul;if(!rate||!e.record.volume_ul)return;
    // Need volume*rate-remainder. Subtract the residual from the first
    // unit before multiplying the rest to allow exact boundary values.
    const uint64_t first=rate-e.record.wash_remainder_ns,rest=e.record.volume_ul-1;
    if(first>UINT64_MAX-e.rain_ns||rest>(UINT64_MAX-e.rain_ns-first)/rate)return;
    e.expiry=e.rain_ns+first+rest*rate;e.expires=true;
}
bool priority_less(const Entry &a,const Entry &b){
    if(a.expires!=b.expires)return a.expires;
    if(a.expires&&a.expiry!=b.expiry)return a.expiry<b.expiry;
    if(a.record.last_deposit_ns!=b.record.last_deposit_ns)return a.record.last_deposit_ns<b.record.last_deposit_ns;
    return key_less(a.record.key,b.record.key);
}
}
struct StainState {StainConfig config;StainClock clock;Entry *entries;uint32_t *hash,*heap;uint32_t count,table;size_t bytes;Observer *observer;};
namespace {
bool config_bytes(const StainConfig &c,size_t *out){
    const uint32_t table=table_capacity(c.max_marks);
    if(!table||!c.columns||!c.rows||uint64_t(c.columns)*c.rows>UINT32_MAX||!c.subcells_per_axis||
       uint64_t(c.subcells_per_axis)*c.subcells_per_axis>UINT32_MAX||!c.fluid_count||!c.surface_count||!c.rules||!c.rule_count)return false;
    for(uint32_t i=0;i<c.rule_count;++i){const auto &r=c.rules[i];
        if(r.fluid>=c.fluid_count||r.surface>=c.surface_count||!r.capacity_ul||
           (i&&!pair_less(c.rules[i-1].fluid,c.rules[i-1].surface,r.fluid,r.surface)))return false;
    }
    size_t bytes=sizeof(StainState);
    if(!add_bytes(bytes,c.max_marks,sizeof(Entry)+sizeof(uint32_t))||!add_bytes(bytes,table,sizeof(uint32_t))||bytes>c.byte_budget)return false;
    *out=bytes;return true;
}
uint32_t hash_slot(const StainState &s,StainKey key){
    const auto mask=s.table-1;uint32_t slot=hash_key(key)&mask;
    while(s.hash[slot]&&!key_equal(s.entries[s.hash[slot]-1].record.key,key))slot=(slot+1)&mask;
    return slot;
}
uint32_t find(const StainState &s,StainKey key){const auto i=s.hash[hash_slot(s,key)];return i?i-1:none;}
// Backward-shift deletion preserves the probe chain and keeps steady-state
// memory bounded; no tombstone buildup from repeated wet-weather evictions.
void hash_erase(StainState &s,uint32_t hole){
    const auto mask=s.table-1;uint32_t slot=(hole+1)&mask;
    while(s.hash[slot]){
        const uint32_t index=s.hash[slot]-1,home=hash_key(s.entries[index].record.key)&mask;
        if(((hole-home)&mask)<((slot-home)&mask)){s.hash[hole]=s.hash[slot];s.entries[index].hash_pos=hole;hole=slot;}
        slot=(slot+1)&mask;
    }
    s.hash[hole]=0;
}
void heap_swap(StainState &s,uint32_t a,uint32_t b){const auto x=s.heap[a],y=s.heap[b];s.heap[a]=y;s.heap[b]=x;s.entries[x].heap_pos=b;s.entries[y].heap_pos=a;}
void heap_up(StainState &s,uint32_t at){
    while(at){const auto parent=(at-1)/2;if(!priority_less(s.entries[s.heap[at]],s.entries[s.heap[parent]]))break;heap_swap(s,at,parent);at=parent;}
}
void heap_down(StainState &s,uint32_t at,uint32_t count){
    while(at<count/2){uint32_t child=at*2+1;
        if(child+1<count&&priority_less(s.entries[s.heap[child+1]],s.entries[s.heap[child]]))++child;
        if(!priority_less(s.entries[s.heap[child]],s.entries[s.heap[at]]))break;
        heap_swap(s,at,child);at=child;
    }
}
void heap_fix(StainState &s,uint32_t index){const auto pos=s.entries[index].heap_pos;heap_up(s,pos);heap_down(s,s.entries[index].heap_pos,s.count);}
uint32_t cell_hash(uint32_t cell){return cell*UINT32_C(2654435761);}
uint32_t cell_slot(const StainState &s,uint32_t cell){
    const uint32_t mask=s.table-1;uint32_t at=cell_hash(cell)&mask;const auto *cells=s.observer->cells;
    while(cells[at].head&&cells[at].cell!=cell)at=(at+1)&mask;
    return at;
}
void cell_insert(StainState &s,uint32_t index){
    auto &o=*s.observer;const uint32_t cell=s.entries[index].record.key.cell,at=cell_slot(s,cell);
    auto &bucket=o.cells[at];o.prior[index]=0;o.next[index]=bucket.head;
    if(bucket.head)o.prior[bucket.head-1]=index+1;
    bucket={cell,index+1};
}
void cell_remove_slot(StainState &s,uint32_t hole){
    auto &o=*s.observer;const uint32_t mask=s.table-1;uint32_t scan=(hole+1)&mask;
    while(o.cells[scan].head){const uint32_t home=cell_hash(o.cells[scan].cell)&mask;
        if(((hole-home)&mask)<((scan-home)&mask)){o.cells[hole]=o.cells[scan];hole=scan;}
        scan=(scan+1)&mask;
    }
    o.cells[hole]={};
}
void cell_erase(StainState &s,uint32_t index){
    auto &o=*s.observer;const uint32_t at=cell_slot(s,s.entries[index].record.key.cell);
    const uint32_t previous=o.prior[index],next=o.next[index];
    if(previous)o.next[previous-1]=next;else o.cells[at].head=next;
    if(next)o.prior[next-1]=previous;
    if(!o.cells[at].head)cell_remove_slot(s,at);
}
void cell_move(StainState &s,uint32_t from,uint32_t to){
    auto &o=*s.observer;const uint32_t at=cell_slot(s,s.entries[from].record.key.cell);
    const uint32_t previous=o.prior[from],next=o.next[from];
    if(previous)o.next[previous-1]=to+1;else o.cells[at].head=to+1;
    if(next)o.prior[next-1]=to+1;
    o.prior[to]=previous;o.next[to]=next;
}
void notify(StainState &s,uint32_t cell){if(s.observer&&s.observer->changed)s.observer->changed(s.observer->context,cell);}
void insert(StainState &s,Entry e){
    const uint32_t index=s.count++,slot=hash_slot(s,e.record.key);
    e.hash_pos=slot;e.heap_pos=index;s.entries[index]=e;s.hash[slot]=index+1;s.heap[index]=index;heap_up(s,index);
    if(s.observer)cell_insert(s,index);
    notify(s,e.record.key.cell);
}
void erase(StainState &s,uint32_t index){
    const uint32_t last=s.count-1,pos=s.entries[index].heap_pos,cell=s.entries[index].record.key.cell;
    if(s.observer)cell_erase(s,index);
    hash_erase(s,s.entries[index].hash_pos);
    if(pos!=last){const auto replacement=s.heap[last];s.heap[pos]=replacement;s.entries[replacement].heap_pos=pos;
        heap_up(s,pos);heap_down(s,s.entries[replacement].heap_pos,last);}
    if(index!=last){if(s.observer)cell_move(s,last,index);s.entries[index]=s.entries[last];const auto &moved=s.entries[index];s.heap[moved.heap_pos]=index;s.hash[moved.hash_pos]=index+1;}
    --s.count;notify(s,cell);
}
void prune(StainState &s){
    while(s.count){const auto index=s.heap[0];const auto &entry=s.entries[index];
        if(!entry.expires||entry.expiry>s.clock.rain_ns)break;
        erase(s,index);
    }
}
Entry fresh(const StainState &s,const StainEvent &event,uint32_t rule){
    Entry e{};const auto &r=s.config.rules[rule];const auto volume=event.volume_ul<r.capacity_ul?event.volume_ul:r.capacity_ul;
    e.record={event.key,event.surface,volume,volume,0,0,s.clock.simulation_ns};e.update_ns=s.clock.simulation_ns;e.rain_ns=s.clock.rain_ns;e.rule=rule;expiry(e,r);return e;
}
void merge(StainState &s,uint32_t index,const StainEvent &event){
    auto &e=s.entries[index];const auto &r=s.config.rules[e.rule];e.record=evaluate(e,r,s.clock);
    e.record.volume_ul=saturate(e.record.volume_ul,event.volume_ul,r.capacity_ul);
    e.record.wet_ul=saturate(e.record.wet_ul,event.volume_ul,e.record.volume_ul);
    e.record.last_deposit_ns=s.clock.simulation_ns;e.update_ns=s.clock.simulation_ns;e.rain_ns=s.clock.rain_ns;
    expiry(e,r);heap_fix(s,index);
}
bool canonical_valid(const StainConfig &c,const StainClock &clock,const StainRecord &row){
    if(!clock.has_batch||!key_valid(c,row.key)||row.surface>=c.surface_count||!row.volume_ul||row.wet_ul>row.volume_ul||row.last_deposit_ns>clock.last_batch_ns)return false;
    const uint32_t index=rule_find(c,row.key.fluid,row.surface);
    if(index==none)return false;
    const auto &rule=c.rules[index];
    return row.volume_ul<=rule.capacity_ul&&
        (row.wet_ul&&rule.dry_ns_per_ul?row.dry_remainder_ns<rule.dry_ns_per_ul:!row.dry_remainder_ns)&&
        (rule.wash_rain_ns_per_ul?row.wash_remainder_ns<rule.wash_rain_ns_per_ul:!row.wash_remainder_ns);
}
}
bool stain_config_valid(const StainConfig &c){size_t bytes{};return config_bytes(c,&bytes);}
StainState *stain_create(const StainConfig &c){
    size_t bytes{};if(!config_bytes(c,&bytes))return nullptr;
    auto *s=static_cast<StainState *>(calloc(1,sizeof(StainState)));if(!s)return nullptr;
    s->config=c;s->table=table_capacity(c.max_marks);s->bytes=bytes;
    s->entries=static_cast<Entry *>(malloc(size_t(c.max_marks)*sizeof(Entry)));
    s->hash=static_cast<uint32_t *>(calloc(s->table,sizeof(uint32_t)));
    s->heap=static_cast<uint32_t *>(malloc(size_t(c.max_marks)*sizeof(uint32_t)));
    if(!s->entries||!s->hash||!s->heap){stain_destroy(s);return nullptr;}return s;
}
void stain_destroy(StainState *s){if(s){stain_unobserve(s);free(s->entries);free(s->hash);free(s->heap);free(s);}}
size_t stain_allocated_bytes(const StainState *s){return s?s->bytes:0;}
uint32_t stain_count(const StainState *s){return s?s->count:0;}
StainClock stain_clock(const StainState *s){return s?s->clock:StainClock{};}
bool stain_rain_quantize(float intensity,uint16_t *out){if(!out||!isfinite(intensity)||intensity<0||intensity>1)return false;*out=uint16_t(double(intensity)*rain_denominator+.5);return true;}
bool stain_advance(StainState *s,uint64_t dt,uint16_t rain){
    if(!s||dt>UINT64_MAX-s->clock.simulation_ns)return false;
    const uint64_t partial=(dt%rain_denominator)*rain+s->clock.rain_fraction;
    // Divide before multiplying. Normalized exposure increment is <= dt.
    const uint64_t whole=(dt/rain_denominator)*rain+partial/rain_denominator;
    if(whole>UINT64_MAX-s->clock.rain_ns)return false;
    s->clock.simulation_ns+=dt;s->clock.rain_ns+=whole;s->clock.rain_fraction=uint16_t(partial%rain_denominator);
    prune(*s);return true;
}
bool stain_apply(StainState *s,StainEvent *events,uint32_t count,StainApplyStats *out){
    if(out)*out={};
    if(!s||(count&&!events)||(s->clock.has_batch&&s->clock.last_batch_ns==s->clock.simulation_ns))return false;
    StainApplyStats stats{};const auto &c=s->config;
    // Validate all coordinates and authored ordinals even for no-op inputs.
    for(uint32_t i=0;i<count;++i){const auto &e=events[i];if(e.key.cell>=uint64_t(c.columns)*c.rows||e.key.subcell>=uint64_t(c.subcells_per_axis)*c.subcells_per_axis||
        (e.key.fluid!=no_fluid&&e.key.fluid>=c.fluid_count)||e.surface>=c.surface_count)return false;}
    algorithm::heap_sort(events,count,[](const auto &a,const auto &b){return key_less(a.key,b.key)||(key_equal(a.key,b.key)&&a.surface<b.surface);});
    uint32_t used=0;
    for(uint32_t i=0;i<count;){
        auto e=events[i];uint32_t next=i+1;
        while(next<count&&key_equal(events[next].key,e.key)){if(events[next].surface!=e.surface)return false;
            e.volume_ul=saturate(e.volume_ul,events[next].volume_ul,UINT32_MAX);++next;}
        const auto rule=e.key.fluid==no_fluid?none:rule_find(c,e.key.fluid,e.surface);
        if(!e.volume_ul||rule==none)++stats.skipped;
        else {const auto existing=find(*s,e.key);
            // Same physical subcell surface throughout the commit. Later map
            // replacement integration must remove invalid old surface marks.
            if(existing!=none&&s->entries[existing].record.surface!=e.surface)return false;
            events[used++]=e;
        }
        i=next;
    }
    // No runtime writes before complete validation. Existing marks merge
    // before new-key eviction, independent of input permutation/attack order.
    for(uint32_t i=0;i<used;++i){const auto existing=find(*s,events[i].key);if(existing!=none){merge(*s,existing,events[i]);events[i].volume_ul=0;++stats.merged;}}
    for(uint32_t i=0;i<used;++i){const auto &e=events[i];if(!e.volume_ul)continue;const auto rule=rule_find(c,e.key.fluid,e.surface);auto entry=fresh(*s,e,rule);
        if(s->count==c.max_marks){const auto victim=s->heap[0];if(!priority_less(s->entries[victim],entry)){++stats.dropped;continue;}erase(*s,victim);++stats.evicted;}
        insert(*s,entry);++stats.inserted;
    }
    s->clock.last_batch_ns=s->clock.simulation_ns;s->clock.has_batch=true;if(out)*out=stats;return true;
}
bool stain_find(const StainState *s,StainKey key,StainRecord *out){
    if(!s||!out||!key_valid(s->config,key))return false;
    const auto i=find(*s,key);
    if(i==none)return false;
    const auto &e=s->entries[i];*out=evaluate(e,s->config.rules[e.rule],s->clock);return out->volume_ul!=0;
}
bool stain_capture(const StainState *s,StainRecord *out,uint32_t capacity,uint32_t *count,StainClock *clock){
    if(!count||!clock)return false;
    *count=0;
    if(!s||(!out&&capacity)||(out&&capacity<s->count))return false;
    if(out){for(uint32_t i=0;i<s->count;++i){const auto &e=s->entries[i];out[i]=evaluate(e,s->config.rules[e.rule],s->clock);}
        algorithm::heap_sort(out,s->count,[](const auto &a,const auto &b){return key_less(a.key,b.key);});}
    *count=s->count;*clock=s->clock;return true;
}
StainState *stain_restore(const StainConfig &c,const StainClock &clock,const StainRecord *rows,uint32_t count){
    if(!stain_config_valid(c)||!clock_valid(clock)||count>c.max_marks||(count&&!rows))return nullptr;
    for(uint32_t i=0;i<count;++i)if(!canonical_valid(c,clock,rows[i])||(i&&!key_less(rows[i-1].key,rows[i].key)))return nullptr;
    auto *s=stain_create(c);
    if(!s)return nullptr;
    s->clock=clock;
    for(uint32_t i=0;i<count;++i){Entry e{};e.record=rows[i];e.update_ns=clock.simulation_ns;e.rain_ns=clock.rain_ns;e.rule=rule_find(c,e.record.key.fluid,e.record.surface);
        expiry(e,c.rules[e.rule]);insert(*s,e);}
    return s;
}
bool stain_valid(const StainState *s){
    if(!s||!clock_valid(s->clock)||s->count>s->config.max_marks||!s->table||!s->entries||!s->hash||!s->heap)return false;
    uint32_t occupied=0;for(uint32_t i=0;i<s->table;++i)if(s->hash[i]){const auto index=s->hash[i]-1;if(index>=s->count||s->entries[index].hash_pos!=i)return false;++occupied;}
    if(occupied!=s->count)return false;
    for(uint32_t i=0;i<s->count;++i){const auto &e=s->entries[i];if(e.rule>=s->config.rule_count||e.heap_pos>=s->count||s->heap[e.heap_pos]!=i||e.hash_pos>=s->table||s->hash[e.hash_pos]!=i+1||
        e.update_ns>s->clock.simulation_ns||e.rain_ns>s->clock.rain_ns||e.record.last_deposit_ns>e.update_ns||e.rain_ns>e.update_ns||
        s->clock.rain_ns-e.rain_ns>s->clock.simulation_ns-e.update_ns||find(*s,e.record.key)!=i)return false;
        const auto &r=s->config.rules[e.rule];if(r.fluid!=e.record.key.fluid||r.surface!=e.record.surface||!canonical_valid(s->config,s->clock,e.record))return false;
        auto copy=e;expiry(copy,r);if(copy.expires!=e.expires||(copy.expires&&(copy.expiry!=e.expiry||copy.expiry<=s->clock.rain_ns)))return false;
        if(e.heap_pos&&priority_less(e,s->entries[s->heap[(e.heap_pos-1)/2]]))return false;
        if(!canonical_valid(s->config,s->clock,evaluate(e,r,s->clock)))return false;
    }
    if(s->observer){
        const auto &o=*s->observer;uint32_t visited=0;
        for(uint32_t slot=0;slot<s->table;++slot){const auto &bucket=o.cells[slot];if(!bucket.head)continue;
            if(cell_slot(*s,bucket.cell)!=slot)return false;
            uint32_t previous=0;for(uint32_t at=bucket.head;at;at=o.next[at-1]){
                if(at>s->count||++visited>s->count||o.prior[at-1]!=previous||s->entries[at-1].record.key.cell!=bucket.cell)return false;
                previous=at;
            }
        }
        if(visited!=s->count)return false;
    }
    return true;
}
bool stain_observe(StainState *s,size_t budget,StainChanged changed,void *context){
    if(!s||s->observer||!changed)return false;
    size_t bytes=sizeof(Observer);if(!add_bytes(bytes,s->table,sizeof(CellSlot))||!add_bytes(bytes,s->config.max_marks,2*sizeof(uint32_t))||bytes>budget)return false;
    auto *o=static_cast<Observer *>(calloc(1,sizeof(Observer)));if(!o)return false;
    o->cells=static_cast<CellSlot *>(calloc(s->table,sizeof(CellSlot)));
    o->next=static_cast<uint32_t *>(malloc(size_t(s->config.max_marks)*sizeof(uint32_t)));
    o->prior=static_cast<uint32_t *>(malloc(size_t(s->config.max_marks)*sizeof(uint32_t)));
    if(!o->cells||!o->next||!o->prior){free(o->cells);free(o->next);free(o->prior);free(o);return false;}
    o->bytes=bytes;o->changed=changed;o->context=context;s->observer=o;
    for(uint32_t i=0;i<s->count;++i)cell_insert(*s,i);
    return true;
}
void stain_unobserve(StainState *s){if(s&&s->observer){auto *o=s->observer;s->observer=nullptr;free(o->cells);free(o->next);free(o->prior);free(o);}}
size_t stain_observer_bytes(const StainState *s){return s&&s->observer?s->observer->bytes:0;}
bool stain_visit_cell(const StainState *s,uint32_t cell,StainVisitor visit,void *context){
    if(!s||!s->observer||!visit||cell>=uint64_t(s->config.columns)*s->config.rows)return false;
    const auto &o=*s->observer;uint32_t at=o.cells[cell_slot(*s,cell)].head,count=0;
    while(at){if(at>s->count||++count>s->count)return false;
        const auto &e=s->entries[at-1];if(e.record.key.cell!=cell)return false;
        const auto row=evaluate(e,s->config.rules[e.rule],s->clock);
        if(row.volume_ul&&!visit(context,row))return false;
        at=o.next[at-1];
    }
    return true;
}
}
