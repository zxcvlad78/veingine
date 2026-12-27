#include "box2d3_internal.hpp"
#include <stdlib.h>

namespace veingine::physics::box2d3_detail {
namespace {
bool indexed_sensor(const Context &c,b2ShapeId shape,uint32_t slot,uint32_t index){
    return b2Shape_IsValid(shape)&&b2Shape_IsSensor(shape)&&body_slot(c,b2Shape_GetBody(shape))==slot&&
        reinterpret_cast<uintptr_t>(b2Shape_GetUserData(shape))==uintptr_t(index)+1;
}
bool read_sensor_joints(Context &c,b2BodyId body,int *written){
    *written=0;
    if(!c.joint_count)return true;
    const int count=b2Body_GetJointCount(body);
    if(count<0||uint32_t(count)>c.joint_count)return false;
    if(!count)return true;
    if(!reserve_buffer(c.sensor_joints,c.sensor_joint_capacity,uint32_t(count),c.joint_capacity)||
       b2Body_GetJoints(body,c.sensor_joints,count)!=count)return false;
    *written=count;return true;
}
bool linked_collision_suppressed(const Context &c,b2BodyId other,int count){
    for(int i=0;i<count;++i){
        const auto joint=c.sensor_joints[i];
        if(!b2Joint_GetCollideConnected(joint)&&
           (B2_ID_EQUALS(b2Joint_GetBodyA(joint),other)||B2_ID_EQUALS(b2Joint_GetBodyB(joint),other)))return true;
    }
    return false;
}
bool read_hits(Context &c,b2ShapeId sensor,int *written){
    // SDK snapshots may retain destroyed shape IDs from the preceding
    // multi-fixture world until the next solve. The fixed configured
    // native shape budget bounds both live and historical neighbourhoods.
    const auto limit=c.shape_budget-1;
    int cached=0;
    if(c.sensor_hit_capacity){
        // The SDK returns min(actual count, caller capacity). A short read
        // is exact; only a full buffer needs a separate capacity query.
        cached=b2Shape_GetSensorOverlaps(sensor,c.sensor_hits,int(c.sensor_hit_capacity));
        if(cached<0||uint32_t(cached)>c.sensor_hit_capacity||uint32_t(cached)>limit)return false;
        if(uint32_t(cached)<c.sensor_hit_capacity){*written=cached;return true;}
    }
    const int count=b2Shape_GetSensorCapacity(sensor);
    if(count<cached||uint32_t(count)>limit)return false;
    if(!count){*written=0;return true;}
    const auto required=uint32_t(count);
    // Keep at most one extra detection slot before geometric growth. This
    // removes the redundant capacity read for stable one-hit sensors.
    const auto needed=required<limit?required+1:required;
    if(!reserve_buffer(c.sensor_hits,c.sensor_hit_capacity,needed,limit))return false;
    if(count>cached&&b2Shape_GetSensorOverlaps(sensor,c.sensor_hits,count)!=count)return false;
    *written=count;
    return true;
}

}
bool reserve_sensor(Context &c){
    return reserve_buffer(c.sensor_slots,c.sensor_capacity,c.sensor_count+1,c.capacity);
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
        b2ShapeId single{},*shapes{};
        if(!live(c,slot))return false;
        const auto body=c.bodies[slot];
        const int shape_count=root_shapes(c,body,&single,&shapes);
        if(!shape_count||!begin_seen(c))return false;
        int joint_count=0;bool loaded_joints=false;
        for(int k=0;k<shape_count;++k){
            const auto sensor=shapes[k];
            if(!b2Shape_IsSensor(sensor))return false;
            int written=0;
            if(!read_hits(c,sensor,&written))return false;
            // Native sensor queries ignore linked-body filters. Read the
            // actual root adjacency once, regardless of fixture count.
            if(written&&!loaded_joints){
                if(!read_sensor_joints(c,body,&joint_count))return false;
                loaded_joints=true;
                if(c.multi_shape_bodies){
                    // The epoch map also excludes suppressed root pairs.
                    for(int i=0;i<joint_count;++i){
                        const auto joint=c.sensor_joints[i];
                        if(b2Joint_GetCollideConnected(joint))continue;
                        const auto a=b2Joint_GetBodyA(joint),b=b2Joint_GetBodyB(joint);
                        if(!B2_ID_EQUALS(a,body)&&!B2_ID_EQUALS(b,body))return false;
                        const auto other=body_slot(c,B2_ID_EQUALS(a,body)?b:a);
                        if(other==UINT32_MAX||other==slot)return false;
                        duplicate(c,other);
                    }
                    joint_count=0;
                }
            }
            for(int j=0;j<written;++j){
                const auto shape=c.sensor_hits[j];
                // SDK overlap snapshots may retain destroyed shape IDs:
                // never resolve a stale generation to newly allocated data.
                if(!b2Shape_IsValid(shape))continue;
                const auto other_body=b2Shape_GetBody(shape);
                const auto other=body_slot(c,other_body);
                if(other==UINT32_MAX||other==slot)return false;
                if(other<slot&&b2Shape_IsSensor(shape))continue;
                if(duplicate(c,other))continue;
                if(joint_count&&linked_collision_suppressed(c,other_body,joint_count))continue;
                if(!visitor(user,{slot,other}))return true;
            }
        }
    }
    return true;
}
} // namespace veingine::physics::box2d3_detail
