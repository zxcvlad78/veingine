#include "world_internal.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>

namespace veingine::physics {
namespace detail {
bool contact_history_create(PhysicsWorld &w){return pair_history_create(w.config.max_contact_pairs,&w.bytes,&w.contacts);}
void contact_history_stats(const PhysicsWorld &w,PhysicsStats *out){
    if(w.contacts){out->contact_pairs=w.contacts->current_count;out->contact_capacity=w.config.max_contact_pairs;out->contact_step=w.contacts->step;}
}
namespace {
bool resolve(const PhysicsWorld &w,const BackendContact3D &c,float max_separation,ecs::EcsEntity *a,ecs::EcsEntity *b){
    if(c.a>=w.config.max_bodies||c.b>=w.config.max_bodies||c.a==c.b||
       !w.slots[c.a].entity.generation||!w.slots[c.b].entity.generation||
       !isfinite(c.separation)||c.separation>max_separation||!isfinite(c.normal_impulse)||c.normal_impulse<0||
       !finite(c.point_a)||!finite(c.point_b)||!finite(c.normal_on_b))return false;
    *a=w.slots[c.a].entity;*b=w.slots[c.b].entity;return true;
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
    Capture context{&w,{w.contacts}};
    const bool ok=w.backend.contacts(w.context,w.config.contact_release_distance,capture_row,&context);
    pair_capture_clear_hash(context.pairs);
    if(context.result.status!=PhysicsStatus::ok)return context.result;
    if(!ok||!pair_capture_can_commit(context.pairs))return fault(w);
    pair_capture_commit(context.pairs);return {};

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
    w->busy=true;detail::pair_history_visit(*w->contacts,visitor,ctx);
    w->busy=false;return {};
}
} // namespace veingine::physics
