#pragma once
#include "veingine/physics/backend2d.hpp"
#include <box2d/box2d.h>
#include <stdlib.h>
namespace veingine::physics::box2d3_detail {
struct Context {
    b2WorldId world{};
    b2BodyId *bodies{};
    uint32_t capacity{},substeps{};
    // Only sensors consume dense index entries; shared scratch follows the
    // high-water mark of one native neighbourhood, not all body slots.
    uint32_t *sensor_slots{};
    b2ShapeId *sensor_hits{};
    uint32_t sensor_count{},sensor_capacity{},sensor_hit_capacity{};
    // A solid contact requires at least one dynamic body. Only track those
    // actual roots once contact history or raw enumeration is requested.
    uint32_t *contact_slots{};
    b2ContactData *contact_hits{};
    uint32_t contact_count{},contact_capacity{},contact_hit_capacity{};
    bool stepped{},contact_tracking{};
};
template<class T> bool reserve_buffer(T *&data,uint32_t &capacity,uint32_t required,uint32_t limit){
    if(required>limit)return false;
    if(required<=capacity)return true;
    uint32_t next=capacity>limit/2?limit:capacity*2;
    if(next<required)next=required;
    if(uint64_t(next)*sizeof(T)>SIZE_MAX)return false;
    auto *memory=static_cast<T *>(realloc(data,size_t(next)*sizeof(T)));
    if(!memory)return false;
    data=memory;capacity=next;return true;
}
inline b2Vec2 native(Vec2 p){return {p.x,p.y};}
inline Vec2 engine(b2Vec2 p){return {p.x,p.y};}
inline bool live(const Context &c,uint32_t slot){
    return slot<c.capacity&&B2_IS_NON_NULL(c.bodies[slot]);
}
inline uint32_t body_slot(const Context &c,b2BodyId id){
    // Native user-data refers to a stable, preallocated slot, not ECS memory.
    const auto key=reinterpret_cast<uintptr_t>(b2Body_GetUserData(id));
    if(!key||key>c.capacity)return UINT32_MAX;
    const auto slot=uint32_t(key-1);
    return live(c,slot)&&B2_ID_EQUALS(c.bodies[slot],id)?slot:UINT32_MAX;
}
bool reserve_sensor(Context &);
bool reserve_contact(Context &);
bool remove_contact(Context &,uint32_t slot);
bool contacts(void *,BackendContactVisitor2D,void *);
bool remove_sensor(Context &,uint32_t slot);
bool overlaps(void *,BackendOverlapVisitor2D,void *);
bool raycast(void *,const Ray2D &,BackendHit2D *);
bool sweep(void *,const Sweep2D &,uint32_t ignored_slot,BackendHit2D *);
bool query_overlap(void *,const OverlapQuery2D &,uint32_t ignored_slot,BackendVolumeVisitor2D,void *);
} // namespace veingine::physics::box2d3_detail
