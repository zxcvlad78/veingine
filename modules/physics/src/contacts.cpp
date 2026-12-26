#include "world_internal.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>

namespace veingine::physics {
namespace detail {
bool contact_history_create(PhysicsWorld &w){return pair_history_create(w.config.max_contact_pairs,&w.bytes,&w.contacts)&&pair_history_create(w.config.max_overlap_pairs,&w.bytes,&w.overlaps);}
void contact_history_stats(const PhysicsWorld &w,PhysicsStats *out){
    if(w.contacts){out->contact_pairs=w.contacts->current_count;out->contact_capacity=w.config.max_contact_pairs;out->contact_step=w.contacts->step;}
    if(w.overlaps){out->overlap_pairs=w.overlaps->current_count;out->overlap_capacity=w.config.max_overlap_pairs;out->overlap_step=w.overlaps->step;}
}
namespace {
bool resolve(const PhysicsWorld &w,const BackendContact3D &c,float max_separation,ecs::EcsEntity *a,ecs::EcsEntity *b){
    if(c.a>=w.config.max_bodies||c.b>=w.config.max_bodies||c.a==c.b||
       !w.slots[c.a].entity.generation||!w.slots[c.b].entity.generation||w.slots[c.a].sensor||w.slots[c.b].sensor||
       !isfinite(c.separation)||c.separation>max_separation||!isfinite(c.normal_impulse)||c.normal_impulse<0||
       !finite(c.point_a)||!finite(c.point_b)||!finite(c.normal_on_b))return false;
    *a=w.slots[c.a].entity;*b=w.slots[c.b].entity;return true;
}
bool resolve_overlap(const PhysicsWorld &w,const BackendOverlap &p,PhysicsOverlap *out){
    return p.a<w.config.max_bodies&&p.b<w.config.max_bodies&&resolve_sensor_pair(w.slots[p.a],w.slots[p.b],out);
}
struct Capture {PhysicsWorld *world;PairCapture pairs;PhysicsResult result{};};
bool capture_row(void *opaque,const BackendContact3D &c){
    auto &ctx=*static_cast<Capture *>(opaque);auto &w=*ctx.world;
    if(ctx.result.status!=PhysicsStatus::ok)return false;
    ecs::EcsEntity a{},b{};
    if(!resolve(w,c,w.config.contact_release_distance,&a,&b)){ctx.result=fault(w);return false;}
    // Speculative positive separation may preserve an existing pair only.
    if(!pair_capture_add(ctx.pairs,a,b,c.separation>0)){
        w.faulted=true;ctx.result={PhysicsStatus::contact_capacity,a};return false;
    }
    return true;
}
bool capture_overlap(void *opaque,const BackendOverlap &p){
    auto &ctx=*static_cast<Capture *>(opaque);auto &w=*ctx.world;
    if(ctx.result.status!=PhysicsStatus::ok)return false;
    PhysicsOverlap pair{};if(!resolve_overlap(w,p,&pair)){ctx.result=fault(w);return false;}
    if(!pair_capture_add(ctx.pairs,pair.a,pair.b)){w.faulted=true;ctx.result={PhysicsStatus::overlap_capacity,pair.a};return false;}
    return true;
}
struct ContactContext {PhysicsWorld *world;PhysicsContactVisitor visitor;void *user;PhysicsResult result{};};
bool contact_row(void *opaque,const BackendContact3D &c){
    auto &ctx=*static_cast<ContactContext *>(opaque);auto &w=*ctx.world;
    if(ctx.result.status!=PhysicsStatus::ok)return false;
    ecs::EcsEntity a{},b{};
    if(!resolve(w,c,0,&a,&b)){ctx.result=fault(w);return false;}
    if(!ecs::ecs_alive(w.ecs,a)||!ecs::ecs_has(w.ecs,a,w.ids.body)){ctx.result={PhysicsStatus::stale,a};return false;}
    if(!ecs::ecs_alive(w.ecs,b)||!ecs::ecs_has(w.ecs,b,w.ids.body)){ctx.result={PhysicsStatus::stale,b};return false;}
    return ctx.visitor(ctx.user,{a,b,c.point_a,c.point_b,c.normal_on_b,c.separation,c.normal_impulse});
}
}
PhysicsResult capture_pairs(PhysicsWorld &w){
    if(!w.contacts&&!w.overlaps)return {};
    Capture contacts{&w,{w.contacts}},overlaps{&w,{w.overlaps}};
    if(w.contacts){
        const bool ok=w.backend.contacts(w.context,w.config.contact_release_distance,capture_row,&contacts);
        pair_capture_clear_hash(contacts.pairs);
        if(contacts.result.status!=PhysicsStatus::ok)return contacts.result;
        if(!ok||!pair_capture_can_commit(contacts.pairs))return fault(w);
    }
    if(w.overlaps){
        const bool ok=w.backend.overlaps(w.context,capture_overlap,&overlaps);
        pair_capture_clear_hash(overlaps.pairs);
        if(overlaps.result.status!=PhysicsStatus::ok)return overlaps.result;
        if(!ok||!pair_capture_can_commit(overlaps.pairs))return fault(w);
    }
    pair_capture_commit(contacts.pairs);pair_capture_commit(overlaps.pairs);return {};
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
namespace {
struct OverlapContext {PhysicsWorld *world;PhysicsOverlapVisitor visitor;void *user;PhysicsResult result{};};
bool overlap_bridge(void *opaque,const BackendOverlap &p){
    auto &c=*static_cast<OverlapContext *>(opaque);auto &w=*c.world;
    if(c.result.status!=PhysicsStatus::ok)return false;
    PhysicsOverlap pair{};if(!detail::resolve_overlap(w,p,&pair)){c.result=detail::fault(w);return false;}
    if(!ecs::ecs_alive(w.ecs,pair.a)||!ecs::ecs_has(w.ecs,pair.a,w.ids.body)){c.result={PhysicsStatus::stale,pair.a};return false;}
    if(!ecs::ecs_alive(w.ecs,pair.b)||!ecs::ecs_has(w.ecs,pair.b,w.ids.body)){c.result={PhysicsStatus::stale,pair.b};return false;}
    return c.visitor(c.user,pair);
}
}
PhysicsResult physics_visit_overlaps(PhysicsWorld *w,PhysicsOverlapVisitor visitor,void *user){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!(w->backend.capabilities&physics_sensors))return {PhysicsStatus::unsupported,{}};
    OverlapContext context{w,visitor,user};w->busy=true;
    const bool ok=w->backend.overlaps(w->context,overlap_bridge,&context);w->busy=false;
    if(!ok)return detail::fault(*w);
    return context.result;
}
namespace {
PhysicsResult visit_events(PhysicsWorld *w,detail::ContactHistory *history,PhysicsContactEventVisitor visitor,void *ctx){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!history)return {PhysicsStatus::unsupported,{}};
    w->busy=true;detail::pair_history_visit(*history,visitor,ctx);
    w->busy=false;return {};
}
}
PhysicsResult physics_visit_contact_events(PhysicsWorld *w,PhysicsContactEventVisitor visitor,void *ctx){
    return visit_events(w,w?w->contacts:nullptr,visitor,ctx);
}
PhysicsResult physics_visit_overlap_events(PhysicsWorld *w,PhysicsContactEventVisitor visitor,void *ctx){
    return visit_events(w,w?w->overlaps:nullptr,visitor,ctx);
}
} // namespace veingine::physics
