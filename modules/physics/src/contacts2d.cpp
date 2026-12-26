#include "world2d_internal.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::physics {
namespace detail {
namespace {
bool resolve_contact(const PhysicsWorld2D &w,const BackendContact2D &p,ecs::EcsEntity *a,ecs::EcsEntity *b){
    if(!valid_slot2(w,p.a)||!valid_slot2(w,p.b)||p.a==p.b||w.slots[p.a].sensor||w.slots[p.b].sensor||
       !finite2(p.point)||!finite2(p.normal_a_to_b)||!isfinite(p.separation)||p.separation>0||
       !isfinite(p.normal_impulse)||p.normal_impulse<0)return false;
    *a=w.slots[p.a].entity;*b=w.slots[p.b].entity;return true;
}
bool resolve_overlap(const PhysicsWorld2D &w,const BackendOverlap2D &p,PhysicsOverlap2D *out){
    if(!valid_slot2(w,p.a)||!valid_slot2(w,p.b)||p.a==p.b||
       (!w.slots[p.a].sensor&&!w.slots[p.b].sensor))return false;
    const auto &a=w.slots[p.a],&b=w.slots[p.b];
    // Unordered pair identity and matching sensor flags stay canonical.
    *out=entity_less(a.entity,b.entity)?PhysicsOverlap2D{a.entity,b.entity,a.sensor,b.sensor}:
        PhysicsOverlap2D{b.entity,a.entity,b.sensor,a.sensor};
    return true;
}
struct Capture2D {PhysicsWorld2D *w;PairCapture pairs;PhysicsResult result{};};
bool capture_contact(void *opaque,const BackendContact2D &p){
    auto &c=*static_cast<Capture2D *>(opaque);
    if(c.result.status!=PhysicsStatus::ok)return false;
    ecs::EcsEntity a{},b{};
    if(!resolve_contact(*c.w,p,&a,&b)){c.result=fault2(*c.w);return false;}
    if(!pair_capture_add(c.pairs,a,b)){c.w->faulted=true;c.result={PhysicsStatus::contact_capacity,a};return false;}
    return true;
}
bool capture_overlap(void *opaque,const BackendOverlap2D &p){
    auto &c=*static_cast<Capture2D *>(opaque);
    if(c.result.status!=PhysicsStatus::ok)return false;
    PhysicsOverlap2D pair{};
    if(!resolve_overlap(*c.w,p,&pair)){c.result=fault2(*c.w);return false;}
    if(!pair_capture_add(c.pairs,pair.a,pair.b)){c.w->faulted=true;c.result={PhysicsStatus::overlap_capacity,pair.a};return false;}
    return true;
}
bool live_body(const PhysicsWorld2D &w,ecs::EcsEntity e){
    return ecs::ecs_alive(w.ecs,e)&&ecs::ecs_has(w.ecs,e,w.ids.body2d);
}
struct ContactBridge2 {PhysicsWorld2D *w;PhysicsContactVisitor2D visitor;void *user;PhysicsResult result{};};
bool contact_bridge2(void *opaque,const BackendContact2D &p){
    auto &c=*static_cast<ContactBridge2 *>(opaque);
    if(c.result.status!=PhysicsStatus::ok)return false;
    ecs::EcsEntity a{},b{};
    if(!resolve_contact(*c.w,p,&a,&b)){c.result=fault2(*c.w);return false;}
    if(!live_body(*c.w,a)){c.result={PhysicsStatus::stale,a};return false;}
    if(!live_body(*c.w,b)){c.result={PhysicsStatus::stale,b};return false;}
    return c.visitor(c.user,{a,b,p.point,p.normal_a_to_b,p.separation,p.normal_impulse});
}
struct OverlapBridge2 {PhysicsWorld2D *w;PhysicsOverlapVisitor2D visitor;void *user;PhysicsResult result{};};
bool overlap_bridge2(void *opaque,const BackendOverlap2D &p){
    auto &c=*static_cast<OverlapBridge2 *>(opaque);
    if(c.result.status!=PhysicsStatus::ok)return false;
    PhysicsOverlap2D pair{};
    if(!resolve_overlap(*c.w,p,&pair)){c.result=fault2(*c.w);return false;}
    if(!live_body(*c.w,pair.a)){c.result={PhysicsStatus::stale,pair.a};return false;}
    if(!live_body(*c.w,pair.b)){c.result={PhysicsStatus::stale,pair.b};return false;}
    return c.visitor(c.user,pair);
}
}
PhysicsResult capture_pairs2(PhysicsWorld2D &w){
    if(!w.contacts&&!w.overlaps)return {};
    Capture2D contacts{&w,{w.contacts}},overlaps{&w,{w.overlaps}};
    if(w.contacts){
        const bool ok=w.backend.contacts(w.context,capture_contact,&contacts);
        pair_capture_clear_hash(contacts.pairs);
        if(contacts.result.status!=PhysicsStatus::ok)return contacts.result;
        if(!ok||!pair_capture_can_commit(contacts.pairs))return fault2(w);
    }
    if(w.overlaps){
        const bool ok=w.backend.overlaps(w.context,capture_overlap,&overlaps);
        pair_capture_clear_hash(overlaps.pairs);
        if(overlaps.result.status!=PhysicsStatus::ok)return overlaps.result;
        if(!ok||!pair_capture_can_commit(overlaps.pairs))return fault2(w);
    }
    // Both histories commit together only after native outputs and both
    // pair snapshots are validated. Any post-solve failure faults the world.
    pair_capture_commit(contacts.pairs);pair_capture_commit(overlaps.pairs);return {};
}
}
PhysicsResult physics2d_visit_contacts(PhysicsWorld2D *w,PhysicsContactVisitor2D visitor,void *user){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!(w->backend.capabilities&physics2d_contacts))return {PhysicsStatus::unsupported,{}};
    detail::ContactBridge2 bridge{w,visitor,user};w->busy=true;
    const bool ok=w->backend.contacts(w->context,detail::contact_bridge2,&bridge);w->busy=false;
    if(!ok)return detail::fault2(*w);
    return bridge.result;
}
PhysicsResult physics2d_visit_overlaps(PhysicsWorld2D *w,PhysicsOverlapVisitor2D visitor,void *user){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!(w->backend.capabilities&physics2d_sensors))return {PhysicsStatus::unsupported,{}};
    detail::OverlapBridge2 bridge{w,visitor,user};w->busy=true;
    const bool ok=w->backend.overlaps(w->context,detail::overlap_bridge2,&bridge);w->busy=false;
    if(!ok)return detail::fault2(*w);
    return bridge.result;
}
namespace {
PhysicsResult visit_events(PhysicsWorld2D *w,detail::ContactHistory *history,PhysicsContactEventVisitor visitor,void *user){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!history)return {PhysicsStatus::unsupported,{}};
    w->busy=true;detail::pair_history_visit(*history,visitor,user);w->busy=false;return {};
}
}
PhysicsResult physics2d_visit_contact_events(PhysicsWorld2D *w,PhysicsContactEventVisitor2D visitor,void *user){
    return visit_events(w,w?w->contacts:nullptr,visitor,user);
}
PhysicsResult physics2d_visit_overlap_events(PhysicsWorld2D *w,PhysicsOverlapEventVisitor2D visitor,void *user){
    return visit_events(w,w?w->overlaps:nullptr,visitor,user);
}
} // namespace veingine::physics
