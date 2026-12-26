#include "world2d_internal.hpp"
#include "constraint_cache.hpp"
namespace veingine::physics::detail {
namespace {
bool valid(const PhysicsConfig2D &c,const Constraint2D &p){
    if(!constraint2d_valid(p)||squared2(p.anchor_a)>double(c.max_constraint_anchor)*c.max_constraint_anchor||
       squared2(p.anchor_b)>double(c.max_constraint_anchor)*c.max_constraint_anchor)return false;
    if(p.kind==ConstraintKind2D::distance)return p.length>=c.limits.min_extent&&p.length<=c.max_constraint_length;
    return fabsf(p.reference_angle)<=c.max_constraint_angle&&fabsf(p.lower_angle)<=c.max_constraint_angle&&fabsf(p.upper_angle)<=c.max_constraint_angle&&
        fabsf(p.motor_speed)<=c.limits.max_angular_speed&&p.max_motor_torque<=c.limits.max_torque;
}
bool same_parameters(const Constraint2D &a,const Constraint2D &b){
    return a.kind==b.kind&&a.collide_connected==b.collide_connected&&a.enable_limit==b.enable_limit&&a.enable_motor==b.enable_motor&&
        same2(a.anchor_a,b.anchor_a)&&same2(a.anchor_b,b.anchor_b)&&a.length==b.length&&a.reference_angle==b.reference_angle&&
        a.lower_angle==b.lower_angle&&a.upper_angle==b.upper_angle&&a.motor_speed==b.motor_speed&&a.max_motor_torque==b.max_motor_torque;
}
}
bool constraint_state_create2(PhysicsWorld2D &w){return joint_state_create(w,&w.constraints);}
void constraint_state_destroy2(ConstraintState2D *s){joint_state_destroy(s);}
void constraint_state_stats2(const PhysicsWorld2D &w,PhysicsStats2D *out){joint_stats(w,w.constraints,out);}
PhysicsResult gather_constraints2(PhysicsWorld2D &w){return gather_joints(w,w.constraints,w.ids.constraint2d,w.ids.constraint,w.ids.body2d,valid);}
PhysicsResult retire_constraints2(PhysicsWorld2D &w){return retire_joints(w,w.constraints,same_parameters);}
PhysicsResult sync_constraints2(PhysicsWorld2D &w){return sync_joints(w,w.constraints,[](Constraint2D *){return true;});}
} // namespace veingine::physics::detail
