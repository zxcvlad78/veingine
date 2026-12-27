#pragma once
#include "veingine/ecs/types.hpp"
#include "veingine/physics/body.hpp"
namespace veingine::physics::detail {
inline constexpr uint32_t none=UINT32_MAX;
inline bool same_body_properties(const RigidBody &a,const RigidBody &b){
    return a.motion==b.motion&&a.mass==b.mass&&a.friction==b.friction&&a.restitution==b.restitution&&
        a.linear_damping==b.linear_damping&&a.angular_damping==b.angular_damping&&a.group==b.group&&a.mask==b.mask;
}
inline uint32_t slot_map_size(uint32_t capacity){
    uint32_t size=2;while(size<capacity*2u)size*=2u;return size;
}
struct SlotMapLayout {uint32_t size;bool direct;};
inline SlotMapLayout slot_map_layout(uint32_t capacity,uint32_t entity_capacity){
    const auto hashed=slot_map_size(capacity);
    // Direct indexing is never larger than the existing bounded hash table.
    // Large sparse ECS worlds retain the hash and pay only by body capacity.
    return entity_capacity<=hashed?SlotMapLayout{entity_capacity,true}:SlotMapLayout{hashed,false};
}
template<class W> uint32_t slot_home(const W &w,uint32_t index){return (index*2654435761u)&(w.map_size-1);}
template<class W> uint32_t slot_lookup(const W &w,ecs::EcsEntity entity){
    if(w.direct_map){
        if(entity.index>=w.map_size)return none;
        const uint32_t entry=w.map[entity.index];
        return entry&&w.slots[entry-1].entity==entity?entry-1:none;
    }
    const uint32_t mask=w.map_size-1;
    for(uint32_t pos=slot_home(w,entity.index);w.map[pos];pos=(pos+1)&mask){
        const uint32_t slot=w.map[pos]-1;
        if(w.slots[slot].entity==entity)return slot;
    }
    return none;
}
template<class W> void slot_link(W &w,uint32_t slot,ecs::EcsEntity entity){
    auto &s=w.slots[slot];w.free_head=s.next_free;s={};s.dense=w.count;s.entity=entity;s.seen=true;
    uint32_t pos=entity.index;
    if(!w.direct_map){
        const uint32_t mask=w.map_size-1;pos=slot_home(w,entity.index);
        while(w.map[pos])pos=(pos+1)&mask;
    }
    w.map[pos]=slot+1;w.active[w.count++]=slot;
}
template<class W> void slot_unlink(W &w,uint32_t slot){
    auto &s=w.slots[slot];uint32_t hole=s.entity.index;
    if(!w.direct_map){
        const uint32_t mask=w.map_size-1;hole=slot_home(w,s.entity.index);
        while(w.map[hole]!=slot+1)hole=(hole+1)&mask;
        for(uint32_t pos=(hole+1)&mask;w.map[pos];pos=(pos+1)&mask){
            const uint32_t start=slot_home(w,w.slots[w.map[pos]-1].entity.index);
            if(((pos-start)&mask)>=((pos-hole)&mask)){w.map[hole]=w.map[pos];hole=pos;}
        }
    }
    w.map[hole]=0;
    const auto moved=w.active[--w.count];w.active[s.dense]=moved;w.slots[moved].dense=s.dense;
    s={};s.next_free=w.free_head;w.free_head=slot;
}
template<class W> void slot_free_list(W &w,uint32_t capacity){
    for(uint32_t i=0;i<capacity;++i)w.slots[i].next_free=i+1<capacity?i+1:none;
}
} // namespace veingine::physics::detail
