#pragma once
#include "veingine/physics/backend2d.hpp"
#include <box2d/box2d.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::physics::box2d3_detail {
// Pinned 3.1.1 src/constants.h, SI length units (no global scale changes).
inline constexpr float native_linear_slop=.005f;
struct Geometry;
struct NativeJobs;
enum class RootKind : uintptr_t {primitive,compound,chain};
inline constexpr uintptr_t root_kind_bits=2,root_kind_mask=(uintptr_t(1)<<root_kind_bits)-1;
struct Context {
    b2WorldId world{};
    NativeJobs *jobs{};
    b2BodyId *bodies{};
    uint32_t capacity{},substeps{};
    float min_extent{},max_extent{};
    CompoundConfig compounds{};
    uint32_t compound_roots{},compound_children{},multi_shape_bodies{},shape_budget{};
    uint32_t chain_root_limit{},chain_vertex_limit{},chain_segment_limit{},chain_roots{},chain_segments{};
    b2Vec2 *chain_points{};uint32_t chain_point_capacity{};
    Geometry *geometry_scratch{};
    b2ShapeId *shape_scratch{};
    uint32_t geometry_capacity{},shape_scratch_capacity{};
    uint32_t *seen_slots{};
    uint32_t seen_epoch{};
    b2JointId *joints{};
    uint32_t joint_capacity{},joint_count{};
    b2JointId *sensor_joints{};
    uint32_t sensor_joint_capacity{};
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
    const auto key=reinterpret_cast<uintptr_t>(b2Body_GetUserData(id))>>root_kind_bits;
    if(!key||key>c.capacity)return UINT32_MAX;
    const auto slot=uint32_t(key-1);
    return live(c,slot)&&B2_ID_EQUALS(c.bodies[slot],id)?slot:UINT32_MAX;
}
inline void *body_key(uint32_t slot,RootKind kind){return reinterpret_cast<void *>(((uintptr_t(slot)+1)<<root_kind_bits)|uintptr_t(kind));}
inline RootKind root_kind(b2BodyId id){return RootKind(reinterpret_cast<uintptr_t>(b2Body_GetUserData(id))&root_kind_mask);}
inline int root_shapes(Context &c,b2BodyId body,b2ShapeId *single,b2ShapeId **out){
    const int count=c.multi_shape_bodies?b2Body_GetShapeCount(body):1;
    if(count<=0)return 0;
    *out=count==1?single:c.shape_scratch;
    if(count>1&&uint32_t(count)>c.shape_scratch_capacity)return 0;
    return b2Body_GetShapes(body,*out,count)==count?count:0;
}
// Native traversal is synchronous/non-reentrant. One lazy epoch map is
// shared for root-level volume, sensor and contact-pair dedup with multi-proxies.
inline bool begin_seen(Context &c){
    if(!c.multi_shape_bodies)return true;
    if(!c.seen_slots){
        if(uint64_t(c.capacity)*sizeof(uint32_t)>SIZE_MAX)return false;
        c.seen_slots=static_cast<uint32_t *>(calloc(c.capacity,sizeof(uint32_t)));
        if(!c.seen_slots)return false;
    }
    if(++c.seen_epoch==0){memset(c.seen_slots,0,size_t(c.capacity)*sizeof(uint32_t));c.seen_epoch=1;}
    return true;
}
inline bool seen(const Context &c,uint32_t slot){
    return c.multi_shape_bodies&&c.seen_slots[slot]==c.seen_epoch;
}
inline void mark_seen(Context &c,uint32_t slot){
    if(c.multi_shape_bodies)c.seen_slots[slot]=c.seen_epoch;
}
inline bool duplicate(Context &c,uint32_t slot){
    if(seen(c,slot))return true;
    mark_seen(c,slot);return false;
}
bool configure_jobs(Context &,jobs::JobPool *,b2WorldDef &);
void destroy_jobs(Context &);
PhysicsStatus begin_step(void *);
void end_step(void *);
bool jobs_ready(const Context &);
b2BodyId create_native_body(Context &,uint32_t,const RigidBody2D &,const BodyState2D &,RootKind);
void set_native_velocity(b2BodyId,Motion,const Velocity2D &);
void wake_near(Context &,b2BodyId);
bool add(void *,uint32_t,const RigidBody2D &,const Collider2D &,const BodyState2D &,bool);
bool add_chain(void *,uint32_t,const RigidBody2D &,const BodyState2D &,const assets::ChainData2D &);
bool add_compound(void *,uint32_t,const RigidBody2D &,const BodyState2D &,const BackendCompoundChild2D *,uint32_t,bool);
bool add_polygon(void *,uint32_t,const RigidBody2D &,const BodyState2D &,const Polygon2D &,bool);
bool add_constraint(void *,uint32_t slot,uint32_t a,uint32_t b,const Constraint2D &);
bool remove_constraint(void *,uint32_t slot);
bool reserve_sensor(Context &);
bool reserve_contact(Context &);
bool remove_contact(Context &,uint32_t slot);
bool contacts(void *,BackendContactVisitor2D,void *);
bool contact_pairs(void *,BackendContactVisitor2D,void *);
bool remove_sensor(Context &,uint32_t slot);
bool overlaps(void *,BackendOverlapVisitor2D,void *);
bool raycast(void *,const Ray2D &,BackendHit2D *);
bool sweep(void *,const Sweep2D &,uint32_t ignored_slot,BackendHit2D *);
bool query_overlap(void *,const OverlapQuery2D &,uint32_t ignored_slot,BackendVolumeVisitor2D,void *);
} // namespace veingine::physics::box2d3_detail
