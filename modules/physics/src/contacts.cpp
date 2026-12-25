#include "world_internal.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <stdlib.h>

namespace veingine::physics {
namespace detail {
struct ContactPair {ecs::EcsEntity a,b;};
struct ContactHistory {
    ContactPair *previous{},*current{};
    uint32_t *hash{},*touched{};
    uint32_t previous_count{},current_count{},hash_size{};
    uint64_t step{};
};
bool contact_history_create(PhysicsWorld &w){
    const uint32_t capacity=w.config.max_contact_pairs;
    if(!capacity)return true;
    uint32_t hash_size=2;while(hash_size<capacity*2u)hash_size*=2u;
    const uint64_t bytes=sizeof(ContactHistory)+uint64_t(capacity)*(2*sizeof(ContactPair)+sizeof(uint32_t))+
        uint64_t(hash_size)*sizeof(uint32_t);
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *h=static_cast<ContactHistory *>(calloc(1,sizeof(ContactHistory)));if(!h)return false;
    w.contacts=h;h->hash_size=hash_size;
    h->previous=static_cast<ContactPair *>(calloc(capacity,sizeof(ContactPair)));
    h->current=static_cast<ContactPair *>(calloc(capacity,sizeof(ContactPair)));
    h->hash=static_cast<uint32_t *>(calloc(hash_size,sizeof(uint32_t)));
    h->touched=static_cast<uint32_t *>(calloc(capacity,sizeof(uint32_t)));
    if(!h->previous||!h->current||!h->hash||!h->touched)return false;
    w.bytes+=size_t(bytes);return true;
}
void contact_history_destroy(ContactHistory *h){if(h){free(h->touched);free(h->hash);free(h->current);free(h->previous);free(h);}}
void contact_history_stats(const PhysicsWorld &w,PhysicsStats *out){
    if(w.contacts){out->contact_pairs=w.contacts->current_count;out->contact_capacity=w.config.max_contact_pairs;out->contact_step=w.contacts->step;}
}
namespace {
bool entity_less(ecs::EcsEntity a,ecs::EcsEntity b){return a.index<b.index||(a.index==b.index&&a.generation<b.generation);}
bool pair_less(ContactPair a,ContactPair b){return entity_less(a.a,b.a)||(a.a==b.a&&entity_less(a.b,b.b));}
bool equal(ContactPair a,ContactPair b){return a.a==b.a&&a.b==b.b;}
ContactPair canonical(ecs::EcsEntity a,ecs::EcsEntity b){return entity_less(a,b)?ContactPair{a,b}:ContactPair{b,a};}
// Current snapshot contains one live generation per ECS index. Generations
// participate in exact equality and sorting; index hash is sufficient here.
uint32_t pair_hash(ContactPair p){
    uint32_t h=(p.a.index*0x9e3779b1u)^(p.b.index*0x85ebca6bu);return h^(h>>16);
}
bool resolve(const PhysicsWorld &w,const BackendContact3D &c,float max_separation,ecs::EcsEntity *a,ecs::EcsEntity *b){
    if(c.a>=w.config.max_bodies||c.b>=w.config.max_bodies||c.a==c.b||
       !w.slots[c.a].entity.generation||!w.slots[c.b].entity.generation||
       !isfinite(c.separation)||c.separation>max_separation||!isfinite(c.normal_impulse)||c.normal_impulse<0||
       !finite(c.point_a)||!finite(c.point_b)||!finite(c.normal_on_b))return false;
    *a=w.slots[c.a].entity;*b=w.slots[c.b].entity;return true;
}
bool contains(const ContactHistory &h,ContactPair pair){
    uint32_t lo=0,hi=h.current_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(pair_less(h.current[mid],pair))lo=mid+1;else hi=mid;}
    return lo<h.current_count&&equal(h.current[lo],pair);
}
struct Capture {PhysicsWorld *world;uint32_t count{};PhysicsResult result{};};
bool capture_row(void *opaque,const BackendContact3D &c){
    auto &ctx=*static_cast<Capture *>(opaque);auto &w=*ctx.world;auto &h=*w.contacts;
    if(ctx.result.status!=PhysicsStatus::ok)return false;
    ecs::EcsEntity a{},b{};
    if(!resolve(w,c,w.config.contact_release_distance,&a,&b)){ctx.result=fault(w);return false;}
    // These are current synchronized slots, not a delayed query over mutable
    // ECS. Exact generation IDs come from the already preflighted body set.
    const auto pair=canonical(a,b);const uint32_t mask=h.hash_size-1;
    uint32_t bucket=pair_hash(pair)&mask;
    for(;h.hash[bucket];bucket=(bucket+1)&mask)if(equal(h.previous[h.hash[bucket]-1],pair))return true;
    // A real positive-separation manifold point may preserve an existing
    // contact, but must never fabricate the beginning of a new contact.
    if(c.separation>0&&!contains(h,pair))return true;
    if(ctx.count==w.config.max_contact_pairs){w.faulted=true;ctx.result={PhysicsStatus::contact_capacity,a};return false;}
    // The oldest snapshot is scratch only after a real solver step. Any
    // post-solve failure faults the world; it cannot expose overwritten data.
    h.previous[ctx.count]=pair;h.touched[ctx.count]=bucket;h.hash[bucket]=++ctx.count;return true;
}
struct ContactContext {PhysicsWorld *world;PhysicsContactVisitor visitor;void *user;PhysicsResult result{};};
bool contact_row(void *opaque,const BackendContact3D &c){
    auto &ctx=*static_cast<ContactContext *>(opaque);auto &w=*ctx.world;
    ecs::EcsEntity a{},b{};
    if(!resolve(w,c,0,&a,&b)){ctx.result=fault(w);return false;}
    if(!ecs::ecs_alive(w.ecs,a)||!ecs::ecs_has(w.ecs,a,w.ids.body)){ctx.result={PhysicsStatus::stale,a};return false;}
    if(!ecs::ecs_alive(w.ecs,b)||!ecs::ecs_has(w.ecs,b,w.ids.body)){ctx.result={PhysicsStatus::stale,b};return false;}
    return ctx.visitor(ctx.user,{a,b,c.point_a,c.point_b,c.normal_on_b,c.separation,c.normal_impulse});
}
}
PhysicsResult capture_contacts(PhysicsWorld &w){
    auto &h=*w.contacts;Capture context{&w};
    const bool ok=w.backend.contacts(w.context,w.config.contact_release_distance,capture_row,&context);
    // Clear only occupied buckets, proportional to observed unique pairs.
    for(uint32_t i=0;i<context.count;++i)h.hash[h.touched[i]]=0;
    if(context.result.status!=PhysicsStatus::ok)return context.result;
    if(!ok||h.step==UINT64_MAX)return fault(w);
    algorithm::heap_sort(h.previous,context.count,pair_less);
    auto *old=h.current;h.current=h.previous;h.previous=old;
    h.previous_count=h.current_count;h.current_count=context.count;++h.step;return {};
}
} // namespace detail
PhysicsResult physics_visit_contacts(PhysicsWorld *w,PhysicsContactVisitor visitor,void *ctx){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!(w->backend.capabilities&physics_contacts))return {PhysicsStatus::unsupported,{}};
    detail::ContactContext context{w,visitor,ctx};
    w->busy=true;const bool ok=w->backend.contacts(w->context,0,detail::contact_row,&context);w->busy=false;
    if(!ok)return detail::fault(*w);
    return context.result;
}
PhysicsResult physics_visit_contact_events(PhysicsWorld *w,PhysicsContactEventVisitor visitor,void *ctx){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!w->contacts)return {PhysicsStatus::unsupported,{}};
    const auto &h=*w->contacts;uint32_t a=0,b=0;w->busy=true;
    // Merge the two canonical unique snapshots without allocating an event
    // array. Historical end identities are values, not live ECS pointers.
    while(a<h.previous_count||b<h.current_count){
        PhysicsContactEvent3D event{};
        if(a<h.previous_count&&(b==h.current_count||detail::pair_less(h.previous[a],h.current[b]))){
            const auto pair=h.previous[a++];event={pair.a,pair.b,ContactPhase::end};
        }else if(b<h.current_count&&(a==h.previous_count||detail::pair_less(h.current[b],h.previous[a]))){
            const auto pair=h.current[b++];event={pair.a,pair.b,ContactPhase::begin};
        }else{
            const auto pair=h.current[b++];++a;event={pair.a,pair.b,ContactPhase::persist};
        }
        if(!visitor(ctx,event))break;
    }
    w->busy=false;return {};
}
} // namespace veingine::physics
