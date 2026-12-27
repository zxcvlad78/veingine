#include "box2d3_internal.hpp"

namespace veingine::physics::box2d3_detail {
bool add_constraint(void *opaque,uint32_t slot,uint32_t a,uint32_t b,const Constraint2D &p){
    auto &c=*static_cast<Context *>(opaque);
    if(slot>=c.joint_capacity||B2_IS_NON_NULL(c.joints[slot])||a==b||
       !live(c,a)||!live(c,b)||!constraint2d_valid(p))return false;
    const auto body_a=c.bodies[a],body_b=c.bodies[b];
    if(b2Body_GetType(body_a)!=b2_dynamicBody&&b2Body_GetType(body_b)!=b2_dynamicBody)return false;
    b2JointId joint{};
    if(p.kind==ConstraintKind2D::distance){
        // Native distance joint without spring is a rigid rod; the SDK
        // clamps rest length to its SI linear slop (src/constants.h).
        if(p.length<native_linear_slop)return false;
        auto def=b2DefaultDistanceJointDef();
        def.bodyIdA=body_a;def.bodyIdB=body_b;def.collideConnected=p.collide_connected;
        def.localAnchorA=native(p.anchor_a);def.localAnchorB=native(p.anchor_b);
        def.length=p.length;def.enableSpring=false;
        joint=b2CreateDistanceJoint(c.world,&def);
    }else{
        // Native 3.1.1 uses wrapped rotations and clamps reference angle.
        // Reject unrepresentable authored limits rather than change them.
        constexpr float angle_limit=.99f*B2_PI;
        if(p.reference_angle< -B2_PI||p.reference_angle>B2_PI||
           p.lower_angle< -angle_limit||p.upper_angle>angle_limit)return false;
        auto def=b2DefaultRevoluteJointDef();
        def.bodyIdA=body_a;def.bodyIdB=body_b;def.collideConnected=p.collide_connected;
        def.localAnchorA=native(p.anchor_a);def.localAnchorB=native(p.anchor_b);
        def.referenceAngle=p.reference_angle;def.enableSpring=false;
        def.enableLimit=p.enable_limit;def.lowerAngle=p.lower_angle;def.upperAngle=p.upper_angle;
        def.enableMotor=p.enable_motor;def.motorSpeed=p.motor_speed;def.maxMotorTorque=p.max_motor_torque;
        joint=b2CreateRevoluteJoint(c.world,&def);
    }
    if(B2_IS_NULL(joint))return false;
    c.joints[slot]=joint;++c.joint_count;
    // Creation can join sleeping islands. Authored edits must wake them.
    b2Joint_WakeBodies(joint);
    return true;
}
bool remove_constraint(void *opaque,uint32_t slot){
    auto &c=*static_cast<Context *>(opaque);
    if(slot>=c.joint_capacity||B2_IS_NULL(c.joints[slot])||!b2Joint_IsValid(c.joints[slot]))return false;
    const auto joint=c.joints[slot];
    // Native removal wakes both endpoints but does not buffer their proxies.
    // The public collision setter buffers one endpoint when re-enabled;
    // remaining native suppressing joints and masks still govern new pairs.
    if(!b2Joint_GetCollideConnected(joint))b2Joint_SetCollideConnected(joint,true);
    b2DestroyJoint(joint);c.joints[slot]={};--c.joint_count;
    return true;
}
} // namespace veingine::physics::box2d3_detail
