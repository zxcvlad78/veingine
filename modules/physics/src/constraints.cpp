#include "world_internal.hpp"
#include "constraint_cache.hpp"
namespace veingine::physics::detail {
namespace {
bool same_parameters(const Constraint3D &a,const Constraint3D &b){
    return a.kind==b.kind&&a.collide_connected==b.collide_connected&&same(a.anchor_a,b.anchor_a)&&same(a.anchor_b,b.anchor_b)&&
        same(a.rotation_a,b.rotation_a)&&same(a.rotation_b,b.rotation_b);
}
bool within_anchor(scene::Vec3 p,float limit){return double(p.x)*p.x+double(p.y)*p.y+double(p.z)*p.z<=double(limit)*limit;}
bool valid(const PhysicsConfig &c,const Constraint3D &p){return constraint_valid(p)&&within_anchor(p.anchor_a,c.max_constraint_anchor)&&within_anchor(p.anchor_b,c.max_constraint_anchor);}
bool prepare(Constraint3D *p){
    Pose3D a{p->anchor_a,p->rotation_a},b{p->anchor_b,p->rotation_b};
    if(!normalize(&a)||!normalize(&b))return false;
    p->rotation_a=a.rotation;p->rotation_b=b.rotation;return true;
}
}
bool constraint_state_create(PhysicsWorld &w){return joint_state_create(w,&w.constraints);}
void constraint_state_destroy(ConstraintState *s){joint_state_destroy(s);}
void constraint_state_stats(const PhysicsWorld &w,PhysicsStats *out){joint_stats(w,w.constraints,out);}
PhysicsResult gather_constraints(PhysicsWorld &w){return gather_joints(w,w.constraints,w.ids.constraint,w.ids.constraint2d,w.ids.body,valid);}
PhysicsResult retire_constraints(PhysicsWorld &w){return retire_joints(w,w.constraints,same_parameters);}
PhysicsResult sync_constraints(PhysicsWorld &w){return sync_joints(w,w.constraints,prepare);}
} // namespace veingine::physics::detail
