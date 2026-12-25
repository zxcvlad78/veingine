#include "world_internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::physics {
namespace {
using detail::none;
PhysicsResult fault(PhysicsWorld &w,ecs::EcsEntity e={}){
    w.faulted=true;return {PhysicsStatus::backend_failed,e};
}
template<class T>const T *read_column(const ecs::EcsBatch &b,ecs::EcsComponent id){
    size_t stride{};const auto *v=static_cast<const T *>(ecs::ecs_batch_column_const(&b,id,&stride));
    return stride==sizeof(T)?v:nullptr;
}
template<class T>T *write_column(const ecs::EcsBatch &b,ecs::EcsComponent id){
    size_t stride{};auto *v=static_cast<T *>(ecs::ecs_batch_column(&b,id,&stride));
    return stride==sizeof(T)?v:nullptr;
}
PhysicsResult gather(PhysicsWorld &w,uint32_t *count){
    // Query every body, not an already-complete signature. A malformed
    // external mapping or missing required component must not hide a body.
    ecs::EcsQuery q{};if(ecs::ecs_query_begin(w.ecs,{&w.ids.body,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    ecs::EcsBatch b{};ecs::EcsStatus status{};*count=0;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        const auto *body=read_column<RigidBody3D>(b,w.ids.body);
        const auto *collider=read_column<Collider3D>(b,w.ids.collider);
        auto *velocity=write_column<Velocity3D>(b,w.ids.velocity);
        auto *transform=write_column<scene::Transform>(b,w.scene.local);
        const auto *parent=read_column<scene::Parent>(b,w.scene.parent);
        if(!body||!collider||!velocity||!transform||!parent)return {PhysicsStatus::invalid,b.count?b.entities[0]:ecs::EcsEntity{}};
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];
            if(*count==w.config.max_bodies)return {PhysicsStatus::capacity,e};
            if(!detail::body_within(w.config,body[i],collider[i])||!detail::finite(velocity[i])||
               (body[i].motion!=Motion3D::dynamic_body&&!detail::zero(velocity[i])))return {PhysicsStatus::invalid_body,e};
            const auto &t=transform[i];
            BodyState3D state{{t.translation,t.rotation},velocity[i]};
            if(parent[i].entity.generation||t.scale.x!=1||t.scale.y!=1||t.scale.z!=1||!detail::normalize(&state.pose)||!detail::point_within(w.config,state.pose.translation))
                return {PhysicsStatus::invalid_transform,e};
            if(!detail::state_within(w.config,state))return {PhysicsStatus::invalid_body,e};
            w.rows[(*count)++]={e,&body[i],&collider[i],&transform[i],&velocity[i],state,detail::lookup(w,e)};
        }
    }
    return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::invalid,{}};
}
void remove_slot(PhysicsWorld &w,uint32_t slot){
    auto &s=w.slots[slot];
    w.backend.remove(w.context,slot);
    detail::map_remove(w,slot);
    const auto moved=w.active[--w.count];w.active[s.dense]=moved;w.slots[moved].dense=s.dense;
    s={};s.next_free=w.free_head;w.free_head=slot;
}
bool add_slot(PhysicsWorld &w,detail::Row &r){
    const auto slot=w.free_head;if(slot==none)return false;
    if(!w.backend.add(w.context,slot,*r.body,*r.collider,r.state))return false;
    auto &s=w.slots[slot];w.free_head=s.next_free;
    s={};s.dense=w.count;s.entity=r.entity;s.body=*r.body;s.collider=*r.collider;
    s.last={{r.transform->translation,r.transform->rotation},*r.velocity};s.seen=true;
    w.active[w.count++]=slot;detail::map_insert(w,slot);r.slot=slot;return true;
}
}
namespace {
PhysicsResult step_internal(PhysicsWorld *w){
    // All ECS input validation and capacity preflight precede backend mutation.
    uint32_t count{};const auto preflight=gather(*w,&count);
    if(preflight.status!=PhysicsStatus::ok)return preflight;
    detail::LoadBatch loads{};
    const auto load_preflight=detail::gather_loads(*w,&loads);
    if(load_preflight.status!=PhysicsStatus::ok)return load_preflight;
    for(uint32_t i=0;i<w->count;++i)w->slots[w->active[i]].seen=false;
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.slot!=none&&detail::body_matches(w->slots[r.slot],r))w->slots[r.slot].seen=true;
        else r.slot=none; // absent or changed authored body; recreate from current ECS state
    }
    for(uint32_t i=0;i<w->count;){
        const auto slot=w->active[i];
        if(w->slots[slot].seen)++i;else remove_slot(*w,slot);
    }
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.slot==none){if(!add_slot(*w,r))return fault(*w,r.entity);}
        else {
            auto &s=w->slots[r.slot];
            if(!detail::state_matches(s,r)&&!w->backend.write(w->context,r.slot,r.state))return fault(*w,r.entity);
        }
    }
    const auto applied=detail::apply_loads(*w,loads);
    if(applied.status!=PhysicsStatus::ok)return fault(*w,applied.entity);
    const float dt=float(double(w->config.fixed_step_ns)*1e-9);
    if(!w->backend.step(w->context,dt))return fault(*w);
    // Staged dynamic outputs: all validated before any native ECS write.
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.body->motion==Motion3D::dynamic_body){
            if(!w->backend.read(w->context,r.slot,&r.state)||!detail::normalize(&r.state.pose)||!detail::state_within(w->config,r.state))
                return fault(*w,r.entity);
        }
    }
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.body->motion==Motion3D::dynamic_body){
            r.transform->translation=r.state.pose.translation;r.transform->rotation=r.state.pose.rotation;*r.velocity=r.state.velocity;
        }
        // Static and kinematic transforms are authored ECS inputs. Dynamic
        // outputs are committed once, the backend is only a solver cache.
        w->slots[r.slot].last={{r.transform->translation,r.transform->rotation},*r.velocity};
    }
    detail::consume_loads(loads);
    return {};
}
}
PhysicsResult physics_step(PhysicsWorld *w){
    if(!w)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    w->busy=true;const auto result=step_internal(w);w->busy=false;return result;
}
PhysicsResult physics_raycast(PhysicsWorld *w,const Ray3D &ray,PhysicsHit3D *out){
    if(!w||!out||!ray.group||!detail::point_within(w->config,ray.from)||!detail::point_within(w->config,ray.to)||
       (ray.from.x==ray.to.x&&ray.from.y==ray.to.y&&ray.from.z==ray.to.z))return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!(w->backend.capabilities&physics_rays))return {PhysicsStatus::unsupported,{}};
    BackendHit3D hit{};
    w->busy=true;const bool ok=w->backend.raycast(w->context,ray,&hit);w->busy=false;
    if(!ok)return fault(*w);
    if(!hit.hit){*out={};return {};}
    if(hit.slot>=w->config.max_bodies||!w->slots[hit.slot].entity.generation||
       !isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1||!detail::finite(hit.position)||!detail::finite(hit.normal))
        return fault(*w);
    const auto e=w->slots[hit.slot].entity;
    if(!ecs::ecs_alive(w->ecs,e)||!ecs::ecs_has(w->ecs,e,w->ids.body))return {PhysicsStatus::stale,e};
    *out={e,hit.fraction,hit.position,hit.normal,true};return {};
}
namespace {
struct ContactContext {PhysicsWorld *world;PhysicsContactVisitor visitor;void *user;PhysicsResult result{};};
bool contact_row(void *opaque,const BackendContact3D &c){
    auto &ctx=*static_cast<ContactContext *>(opaque);auto &w=*ctx.world;
    if(c.a>=w.config.max_bodies||c.b>=w.config.max_bodies||c.a==c.b||
       !w.slots[c.a].entity.generation||!w.slots[c.b].entity.generation||
       !isfinite(c.separation)||c.separation>0||!isfinite(c.normal_impulse)||c.normal_impulse<0||
       !detail::finite(c.point_a)||!detail::finite(c.point_b)||!detail::finite(c.normal_on_b)){
        ctx.result=fault(w);return false;
    }
    const auto a=w.slots[c.a].entity,b=w.slots[c.b].entity;
    if(!ecs::ecs_alive(w.ecs,a)||!ecs::ecs_has(w.ecs,a,w.ids.body)){ctx.result={PhysicsStatus::stale,a};return false;}
    if(!ecs::ecs_alive(w.ecs,b)||!ecs::ecs_has(w.ecs,b,w.ids.body)){ctx.result={PhysicsStatus::stale,b};return false;}
    return ctx.visitor(ctx.user,{a,b,c.point_a,c.point_b,c.normal_on_b,c.separation,c.normal_impulse});
}
}
PhysicsResult physics_visit_contacts(PhysicsWorld *w,PhysicsContactVisitor visitor,void *ctx){
    if(!w||!visitor)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    if(!(w->backend.capabilities&physics_contacts))return {PhysicsStatus::unsupported,{}};
    ContactContext context{w,visitor,ctx};
    w->busy=true;const bool ok=w->backend.contacts(w->context,contact_row,&context);w->busy=false;
    if(!ok)return fault(*w);
    return context.result;
}
uint32_t physics_capabilities(const PhysicsWorld *w){return w&&!w->faulted?w->backend.capabilities:0;}
} // namespace veingine::physics
