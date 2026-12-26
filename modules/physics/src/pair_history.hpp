#pragma once
#include "veingine/physics/pair_events.hpp"
#include "veingine/physics/sensor.hpp"
#include <stddef.h>

namespace veingine::physics::detail {
struct ContactPair {ecs::EcsEntity a,b;};
struct ContactHistory {
    ContactPair *previous{},*current{};
    uint32_t *hash{},*touched{};
    uint32_t previous_count{},current_count{},hash_size{},capacity{};
    uint64_t step{};
};
struct PairCapture {
    ContactHistory *history{};
    uint32_t count{};
};
inline bool entity_less(ecs::EcsEntity a,ecs::EcsEntity b){return a.index<b.index||(a.index==b.index&&a.generation<b.generation);}
template<class Slot> bool resolve_sensor_pair(const Slot &a,const Slot &b,PhysicsOverlap *out){
    if(!a.entity.generation||!b.entity.generation||a.entity==b.entity||(!a.sensor&&!b.sensor))return false;
    *out=entity_less(a.entity,b.entity)?PhysicsOverlap{a.entity,b.entity,a.sensor,b.sensor}:PhysicsOverlap{b.entity,a.entity,b.sensor,a.sensor};
    return true;
}
bool pair_history_create(uint32_t capacity,size_t *bytes,ContactHistory **out);
void pair_history_destroy(ContactHistory *);
bool pair_capture_add(PairCapture &,ecs::EcsEntity,ecs::EcsEntity,bool existing_only=false);
void pair_capture_clear_hash(const PairCapture &);
bool pair_capture_can_commit(const PairCapture &);
void pair_capture_commit(const PairCapture &);
void pair_history_visit(const ContactHistory &,PhysicsContactEventVisitor,void *);
} // namespace veingine::physics::detail
