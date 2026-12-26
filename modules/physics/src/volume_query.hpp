#pragma once
#include "body_cache.hpp"
#include "veingine/physics/sensor.hpp"
#include "veingine/physics/result.hpp"
#include "veingine/algorithm/radix_sort.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <string.h>

namespace veingine::physics::detail {
inline bool volume_output_valid(PhysicsVolumeHit *out,uint32_t capacity,uint32_t *count){
    if(!count||uintptr_t(count)%alignof(uint32_t)||(!out&&capacity)||capacity>SIZE_MAX/sizeof(PhysicsVolumeHit))return false;
    if(!capacity)return true;
    const uintptr_t a=uintptr_t(out),b=uintptr_t(count);const size_t bytes=size_t(capacity)*sizeof(*out);
    return !(a%alignof(PhysicsVolumeHit))&&bytes<=UINTPTR_MAX-a&&sizeof(*count)<=UINTPTR_MAX-b&&
        (a<=b?b-a>=bytes:a-b>=sizeof(*count));
}
struct VolumeStage {
    PhysicsVolumeHit *hits{};
    uint32_t capacity{},count{};
    PhysicsResult result{};
};
inline bool volume_stage_append(VolumeStage &s,PhysicsVolumeHit hit){
    if(s.count==s.capacity){s.result={PhysicsStatus::query_capacity,hit.entity};return false;}
    s.hits[s.count++]=hit;return true;
}
inline bool live_volume_root(ecs::EcsWorld *ecs,ecs::EcsComponent body,ecs::EcsEntity ent){
    return ecs::ecs_alive(ecs,ent)&&ecs::ecs_has(ecs,ent,body);
}
// Both dimensions use the same root slot/generation and physical filter contract.
template<class W> PhysicsResult query_ignore_slot(const W &w,ecs::EcsComponent body,ecs::EcsEntity ignore,uint32_t *slot){
    *slot=none;
    if(ignore.generation){
        if(!live_volume_root(w.ecs,body,ignore)||(*slot=slot_lookup(w,ignore))==none)return {PhysicsStatus::stale,ignore};
    }else if(ignore.index)return {PhysicsStatus::invalid,ignore};
    return {};
}
template<class W> PhysicsResult resolve_committed_root(W &w,uint32_t slot,SensorRayMode mode,uint32_t group,uint32_t mask,uint32_t ignore,PhysicsVolumeHit *out){
    if(slot>=w.config.max_bodies||!w.slots[slot].entity.generation||slot==ignore||
       !sensor_ray_matches(mode,w.slots[slot].sensor)||!(w.slots[slot].body.group&mask)||!(w.slots[slot].body.mask&group)){
        w.faulted=true;return {PhysicsStatus::backend_failed,{}};
    }
    *out={w.slots[slot].entity,w.slots[slot].sensor};return {};
}
template<class W,class Q> struct VolumeCapture {
    W *w{};const Q *query{};uint32_t ignored{};VolumeStage stage{};
};
template<class W,class Q> bool capture_volume(void *opaque,uint32_t slot){
    auto &c=*static_cast<VolumeCapture<W,Q> *>(opaque);
    if(c.stage.result.status!=PhysicsStatus::ok)return false;
    PhysicsVolumeHit hit{};
    c.stage.result=resolve_committed_root(*c.w,slot,c.query->sensors,c.query->group,c.query->mask,c.ignored,&hit);
    if(c.stage.result.status!=PhysicsStatus::ok)return false;
    return volume_stage_append(c.stage,hit);
}
inline PhysicsResult volume_publish(VolumeStage &s,ecs::EcsWorld *ecs,ecs::EcsComponent body,bool &faulted,PhysicsVolumeHit *out,uint32_t *count){
    if(s.result.status!=PhysicsStatus::ok)return s.result;
    // In-place unsigned entity index distribution: no extra result buffer.
    // At most one live generation per index; validate before caller publication.
    algorithm::radix_sort_u32(s.hits,s.count,[](const PhysicsVolumeHit &hit){return hit.entity.index;});
    for(uint32_t i=0;i<s.count;++i){
        const auto ent=s.hits[i].entity;
        if(!live_volume_root(ecs,body,ent))return {PhysicsStatus::stale,ent};
        if(i&&s.hits[i-1].entity==ent){faulted=true;return {PhysicsStatus::backend_failed,{}};}
    }
    if(s.count)memcpy(out,s.hits,size_t(s.count)*sizeof(*out));
    *count=s.count;return {};
}
}
