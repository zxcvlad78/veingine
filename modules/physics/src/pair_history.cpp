#include "pair_history.hpp"
#include "veingine/algorithm/radix_sort.hpp"
#include <stdlib.h>

namespace veingine::physics::detail {
bool pair_history_create(uint32_t capacity,size_t *bytes,ContactHistory **out){
    if(!capacity)return true;
    if(capacity>UINT32_MAX/4)return false;
    uint32_t hash_size=2;while(hash_size<capacity*2u)hash_size*=2u;
    const uint64_t allocated=sizeof(ContactHistory)+uint64_t(capacity)*(2*sizeof(ContactPair)+sizeof(uint32_t))+
        uint64_t(hash_size)*sizeof(uint32_t);
    if(allocated>SIZE_MAX-*bytes)return false;
    auto *h=static_cast<ContactHistory *>(calloc(1,sizeof(ContactHistory)));if(!h)return false;
    h->hash_size=hash_size;h->capacity=capacity;
    h->previous=static_cast<ContactPair *>(calloc(capacity,sizeof(ContactPair)));
    h->current=static_cast<ContactPair *>(calloc(capacity,sizeof(ContactPair)));
    h->hash=static_cast<uint32_t *>(calloc(hash_size,sizeof(uint32_t)));
    h->touched=static_cast<uint32_t *>(calloc(capacity,sizeof(uint32_t)));
    if(!h->previous||!h->current||!h->hash||!h->touched){pair_history_destroy(h);return false;}
    *out=h;*bytes+=size_t(allocated);return true;
}
void pair_history_destroy(ContactHistory *h){if(h){free(h->touched);free(h->hash);free(h->current);free(h->previous);free(h);}}
namespace {
bool pair_less(ContactPair a,ContactPair b){return entity_less(a.a,b.a)||(a.a==b.a&&entity_less(a.b,b.b));}
bool equal(ContactPair a,ContactPair b){return a.a==b.a&&a.b==b.b;}
uint64_t entity_key(ecs::EcsEntity e){return (uint64_t(e.index)<<32)|e.generation;}
void sort_pairs(ContactPair *pairs,uint32_t count){
    // Native traversal is often already in exact canonical order.
    // Avoid a second key/group walk in this common case.
    uint32_t i=1;while(i<count&&!pair_less(pairs[i],pairs[i-1]))++i;
    if(i>=count)return;
    // One radix byte has 256 buckets. Below that, a single comparison
    // sort is cheaper than two separate key sorts.
    if(count<=UINT8_MAX){algorithm::heap_sort(pairs,count,pair_less);return;}
    algorithm::radix_sort_u64(pairs,count,[](const ContactPair &p){return entity_key(p.a);});
    // The first pass moves equal first keys arbitrarily. Sort the whole
    // second key inside each equal-a run (including both generations).
    for(uint32_t begin=0;begin<count;){
        uint32_t end=begin+1;while(end<count&&pairs[begin].a==pairs[end].a)++end;
        if(end-begin>1)algorithm::radix_sort_u64(pairs+begin,end-begin,[](const ContactPair &p){return entity_key(p.b);});
        begin=end;
    }
}

ContactPair canonical(ecs::EcsEntity a,ecs::EcsEntity b){return entity_less(a,b)?ContactPair{a,b}:ContactPair{b,a};}
// The captured snapshot has exactly one live generation per ECS index.
// Exact equality/sort still includes the generation.
uint32_t pair_hash(ContactPair p){
    uint32_t h=(p.a.index*0x9e3779b1u)^(p.b.index*0x85ebca6bu);return h^(h>>16);
}
bool contains(const ContactHistory &h,ContactPair pair){
    uint32_t lo=0,hi=h.current_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(pair_less(h.current[mid],pair))lo=mid+1;else hi=mid;}
    return lo<h.current_count&&equal(h.current[lo],pair);
}
}
bool pair_capture_add(PairCapture &capture,ecs::EcsEntity a,ecs::EcsEntity b,bool existing_only){
    auto &h=*capture.history;
    const auto pair=canonical(a,b);const uint32_t mask=h.hash_size-1;
    uint32_t bucket=pair_hash(pair)&mask;
    for(;h.hash[bucket];bucket=(bucket+1)&mask)if(equal(h.previous[h.hash[bucket]-1],pair))return true;
    if(existing_only&&!contains(h,pair))return true;
    if(capture.count==h.capacity)return false;
    // The oldest snapshot is scratch after a native solve. A post-solve
    // failure faults its world and cannot expose overwritten event data.
    h.previous[capture.count]=pair;h.touched[capture.count]=bucket;h.hash[bucket]=++capture.count;return true;
}
void pair_capture_clear_hash(const PairCapture &capture){
    if(!capture.history)return;
    auto &h=*capture.history;
    for(uint32_t i=0;i<capture.count;++i)h.hash[h.touched[i]]=0;
}
bool pair_capture_can_commit(const PairCapture &capture){return !capture.history||capture.history->step!=UINT64_MAX;}
void pair_capture_commit(const PairCapture &capture){
    if(!capture.history)return;
    auto &h=*capture.history;
    sort_pairs(h.previous,capture.count);
    auto *old=h.current;h.current=h.previous;h.previous=old;
    h.previous_count=h.current_count;h.current_count=capture.count;++h.step;
}
void pair_history_visit(const ContactHistory &h,PhysicsContactEventVisitor visitor,void *ctx){
    // Merge canonical unique snapshots without allocating an event array.
    // Historical end identities are values, not live ECS pointers.
    uint32_t a=0,b=0;
    while(a<h.previous_count||b<h.current_count){
        PhysicsContactEvent3D event{};
        if(a<h.previous_count&&(b==h.current_count||pair_less(h.previous[a],h.current[b]))){
            const auto pair=h.previous[a++];event={pair.a,pair.b,ContactPhase::end};
        }else if(b<h.current_count&&(a==h.previous_count||pair_less(h.current[b],h.previous[a]))){
            const auto pair=h.current[b++];event={pair.a,pair.b,ContactPhase::begin};
        }else{
            const auto pair=h.current[b++];++a;event={pair.a,pair.b,ContactPhase::persist};
        }
        if(!visitor(ctx,event))break;
    }
}
} // namespace veingine::physics::detail
