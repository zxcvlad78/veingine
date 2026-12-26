#pragma once
#include "veingine/physics/backend2d.hpp"
#include <box2d/box2d.h>
#include <string.h>
namespace veingine::physics::detail {
struct NativeWorld2D {
    b2World *world{};
    b2Body **bodies{};
    b2Joint **joints{};uint32_t joint_capacity{};
    uint32_t *sensor_slots{};
    uint32_t *overlap_stamp{},overlap_epoch{},multi_proxy_bodies{},max_children_per_body{};
    b2Vec2 *chain_scratch{};uint32_t chain_vertices{};
    uint32_t capacity{},velocity_iterations{},position_iterations{},sensors{};
    bool stepped{},volume_queries{};
};
inline b2Vec2 native(Vec2 v){return {v.x,v.y};}
inline Vec2 engine(b2Vec2 v){return {v.x,v.y};}
inline uint32_t body_slot(const NativeWorld2D &w,b2Body *body){
    const auto id=body->GetUserData().pointer;
    if(!id||id>w.capacity||w.bodies[id-1]!=body)return UINT32_MAX;
    return uint32_t(id-1);
}
inline bool matches_filter(const b2Filter &f,uint32_t group,uint32_t mask){
    return (uint32_t(f.categoryBits)&mask)&&(uint32_t(f.maskBits)&group);
}
inline bool begin_overlap_epoch(NativeWorld2D &w){
    if(!w.overlap_stamp)return false;
    if(++w.overlap_epoch==0){memset(w.overlap_stamp,0,size_t(w.capacity)*sizeof(uint32_t));++w.overlap_epoch;}
    return true;
}
const b2Shape *native_shape(const BackendCompoundChild2D &,b2PolygonShape &,b2CircleShape &,b2EdgeShape &);
bool native_raycast2(void *,const Ray2D &,BackendHit2D *);
bool native_sweep2(void *,const Sweep2D &,uint32_t ignored_slot,BackendHit2D *);
bool native_volume2(void *,const OverlapQuery2D &,uint32_t ignored_slot,BackendVolumeVisitor2D,void *);
} // namespace veingine::physics::detail
