#include "box2d3_internal.hpp"
#include <stdlib.h>

namespace veingine::physics::box2d3_detail {
namespace {
template<class T> bool reserve(T *&data,uint32_t &capacity,uint32_t required,uint32_t limit){
    if(required>limit)return false;
    if(required<=capacity)return true;
    uint32_t next=capacity>limit/2?limit:capacity*2;
    if(next<required)next=required;
    if(uint64_t(next)*sizeof(T)>SIZE_MAX)return false;
    auto *memory=static_cast<T *>(realloc(data,size_t(next)*sizeof(T)));
    if(!memory)return false;
    data=memory;capacity=next;return true;
}
bool indexed_sensor(const Context &c,b2ShapeId shape,uint32_t slot,uint32_t index){
    return b2Shape_IsValid(shape)&&b2Shape_IsSensor(shape)&&body_slot(c,b2Shape_GetBody(shape))==slot&&
        reinterpret_cast<uintptr_t>(b2Shape_GetUserData(shape))==uintptr_t(index)+1;
}
bool read_hits(Context &c,b2ShapeId sensor,int *written){
    const auto limit=c.capacity-1;
    int cached=0;
    if(c.sensor_hit_capacity){
        // The SDK returns min(actual count, caller capacity). A short read
        // is exact; only a full buffer needs a separate capacity query.
        cached=b2Shape_GetSensorOverlaps(sensor,c.sensor_hits,int(c.sensor_hit_capacity));
        if(cached<0||uint32_t(cached)>c.sensor_hit_capacity)return false;
        if(uint32_t(cached)<c.sensor_hit_capacity){*written=cached;return true;}
    }
    const int count=b2Shape_GetSensorCapacity(sensor);
    if(count<cached||uint32_t(count)>limit)return false;
    if(!count){*written=0;return true;}
    const auto required=uint32_t(count);
    // Keep at most one extra detection slot before geometric growth. This
    // removes the redundant capacity read for stable one-hit sensors.
    const auto needed=required<limit?required+1:required;
    if(!reserve(c.sensor_hits,c.sensor_hit_capacity,needed,limit))return false;
    if(count>cached&&b2Shape_GetSensorOverlaps(sensor,c.sensor_hits,count)!=count)return false;
    *written=count;
    return true;
}

}
bool reserve_sensor(Context &c){
    return reserve(c.sensor_slots,c.sensor_capacity,c.sensor_count+1,c.capacity);
}
bool remove_sensor(Context &c,uint32_t slot){
    if(!c.sensor_count)return true;
    b2ShapeId shape{};
    if(!live(c,slot)||b2Body_GetShapes(c.bodies[slot],&shape,1)!=1)return false;
    if(!b2Shape_IsSensor(shape))return true;
    const auto key=reinterpret_cast<uintptr_t>(b2Shape_GetUserData(shape));
    if(!key||key>c.sensor_count||c.sensor_slots[key-1]!=slot)return false;
    const auto index=uint32_t(key-1),last=c.sensor_count-1,moved=c.sensor_slots[last];
    if(index!=last){
        b2ShapeId other{};
        if(!live(c,moved)||b2Body_GetShapes(c.bodies[moved],&other,1)!=1||
           !indexed_sensor(c,other,moved,last))return false;
        b2Shape_SetUserData(other,reinterpret_cast<void *>(key));
        c.sensor_slots[index]=moved;
    }
    --c.sensor_count;
    return true;
}
bool overlaps(void *opaque,BackendOverlapVisitor2D visitor,void *user){
    auto &c=*static_cast<Context *>(opaque);
    if(!visitor)return false;
    for(uint32_t i=0;i<c.sensor_count;++i){
        const auto slot=c.sensor_slots[i];
        b2ShapeId sensor{};
        // Add/remove maintain the dense slot and native shape user-data
        // invariant. A fresh shape ID obtained from a live native body is
        // already current; don't resolve the same source identity again.
        if(!live(c,slot)||b2Body_GetShapes(c.bodies[slot],&sensor,1)!=1||!b2Shape_IsSensor(sensor))return false;
        // Exact SDK post-step overlaps; one shared high-water scratch.
        int written=0;
        if(!read_hits(c,sensor,&written))return false;
        for(int j=0;j<written;++j){
            const auto shape=c.sensor_hits[j];
            // The SDK expressly permits destroyed shape IDs in its overlap
            // snapshot. They are not current native shapes and must never
            // resolve to a newly allocated generation.
            if(!b2Shape_IsValid(shape))continue;
            const auto other=body_slot(c,b2Shape_GetBody(shape));
            if(other==UINT32_MAX||other==slot)return false;
            // Each sensor pair may be present in two native sensor lists.
            // One root per shape in this backend; emit exactly one pair.
            if(other<slot&&b2Shape_IsSensor(shape))continue;
            if(!visitor(user,{slot,other}))return true;
        }
    }
    return true;
}
} // namespace veingine::physics::box2d3_detail
