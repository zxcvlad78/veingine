#pragma once
#include "veingine/physics/physics2d.hpp"
#include "body_cache.hpp"
#include "pair_history.hpp"
#include <math.h>

namespace veingine::physics {
namespace detail {
template<class P>struct JointState;
using ConstraintState2D=JointState<Constraint2D>;
struct CompoundChild2D;
template<class Child,class Native>struct CompoundCache;
using CompoundState2D=CompoundCache<CompoundChild2D,BackendCompoundChild2D>;
struct PolygonState2D;
struct ChainState2D;
struct PolygonStage2D {ecs::EcsEntity entity{};const Polygon2D *source{};double radius{};Pose2D local{};bool changed{},child{};};
struct Slot2D {
    ecs::EcsEntity entity{};
    RigidBody2D body{};
    Collider2D collider{};
    // Exact authored/committed planar transform and velocity, not unwrapped native angle.
    Vec2 last_position{};
    float last_z{},last_w{};
    Velocity2D last_velocity{};
    uint32_t dense{},next_free{};
    bool seen{},sensor{},ccd{};
};
struct Row2D {
    ecs::EcsEntity entity{};
    const RigidBody2D *body{};
    const Collider2D *collider{};
    scene::Transform *transform{};
    Velocity2D *velocity{};
    BodyState2D state{};
    uint32_t slot{none};bool sensor{};
};
inline bool finite2(Vec2 v){return isfinite(v.x)&&isfinite(v.y);}
inline bool same2(Vec2 a,Vec2 b){return a.x==b.x&&a.y==b.y;}
inline double squared2(Vec2 v){return double(v.x)*v.x+double(v.y)*v.y;}
inline bool within_speed2(Vec2 v,float bound){return finite2(v)&&squared2(v)<=double(bound)*bound;}
inline bool zero2(Vec2 v){return v.x==0&&v.y==0;}
inline bool zero2(Velocity2D v){return zero2(v.linear)&&v.angular==0;}
bool point_within2(const PhysicsConfig2D &,Vec2);
bool state_within2(const PhysicsConfig2D &,const BodyState2D &);
bool collider_within2(const PhysicsConfig2D &,const Collider2D &);
bool body_within2(const PhysicsConfig2D &,const RigidBody2D &,const Collider2D &);
bool pose_from_transform(const scene::Transform &,Pose2D *);
}
struct PhysicsWorld2D {
    ecs::EcsWorld *ecs{};
    scene::SceneComponents scene{};
    PhysicsComponents ids{};
    PhysicsConfig2D config{};
    Backend2D backend{};
    void *context{};
    detail::Slot2D *slots{};
    detail::Row2D *rows{};
    detail::ContactHistory *contacts{},*overlaps{};
    detail::ConstraintState2D *constraints{};
    detail::CompoundState2D *compounds{};
    detail::PolygonState2D *polygons{};
    detail::ChainState2D *chains{};
    PhysicsVolumeHit2D *query_hits{};
    uint32_t *active{},*map{};
    uint32_t map_size{},count{},free_head{},sensors{},ccd_bodies{};
    size_t bytes{};
    bool faulted{},busy{},direct_map{};
};
namespace detail {
inline bool valid_slot2(const PhysicsWorld2D &w,uint32_t slot){return slot<w.config.max_bodies&&w.slots[slot].entity.generation!=0;}
PhysicsResult capture_pairs2(PhysicsWorld2D &);
bool chain_config_valid2(const ChainConfig2D &,uint32_t max_bodies);
bool chain_state_create2(PhysicsWorld2D &);
void chain_state_destroy2(ChainState2D *);
void chain_state_stats2(const PhysicsWorld2D &,PhysicsStats2D *);
PhysicsResult gather_chains2(PhysicsWorld2D &);
const assets::ChainData2D *chain_stage2(const PhysicsWorld2D &,ecs::EcsEntity);
bool chain_matches2(const PhysicsWorld2D &,ecs::EcsEntity);
void commit_chains2(PhysicsWorld2D &);
void discard_chains2(PhysicsWorld2D &);
bool polygon_state_create2(PhysicsWorld2D &);
void polygon_state_destroy2(PolygonState2D *);
void polygon_state_stats2(const PhysicsWorld2D &,PhysicsStats2D *);
PhysicsResult gather_polygons2(PhysicsWorld2D &);
const PolygonStage2D *polygon_stage2(const PhysicsWorld2D &,ecs::EcsEntity);
bool polygon_matches2(const PhysicsWorld2D &,ecs::EcsEntity);
void commit_polygons2(PhysicsWorld2D &);
void discard_polygons2(PhysicsWorld2D &);
bool compound_state_create2(PhysicsWorld2D &);
void compound_state_destroy2(CompoundState2D *);
void compound_state_stats2(const PhysicsWorld2D &,PhysicsStats2D *);
PhysicsResult gather_compounds2(PhysicsWorld2D &,uint32_t count);
bool compound_matches2(const PhysicsWorld2D &,const Row2D &);
bool add_compound_body2(PhysicsWorld2D &,uint32_t slot,const Row2D &);
void commit_compounds2(PhysicsWorld2D &);
bool constraint_state_create2(PhysicsWorld2D &);
void constraint_state_destroy2(ConstraintState2D *);
void constraint_state_stats2(const PhysicsWorld2D &,PhysicsStats2D *);
PhysicsResult gather_constraints2(PhysicsWorld2D &);
PhysicsResult retire_constraints2(PhysicsWorld2D &);
PhysicsResult sync_constraints2(PhysicsWorld2D &);
inline PhysicsResult fault2(PhysicsWorld2D &w,ecs::EcsEntity entity={}){w.faulted=true;return {PhysicsStatus::backend_failed,entity};}
}
} // namespace veingine::physics
