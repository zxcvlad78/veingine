#pragma once
#include "veingine/physics/limits.hpp"
#include "veingine/physics/body.hpp"
#include <math.h>
#include <float.h>
#include <stdint.h>
namespace veingine::physics::detail {
inline bool positive(float v){return isfinite(v)&&v>0;}
inline bool nonnegative(float v){return isfinite(v)&&v>=0;}
inline bool body_limits(const RigidBody &b,const PhysicsLimits &l){
    return b.friction<=l.max_friction&&(b.motion!=Motion::dynamic_body||(b.mass>=l.min_mass&&b.mass<=l.max_mass));
}
inline bool limits_valid(const PhysicsLimits &l,uint64_t step_ns,float max_anchor){
    if(!positive(l.max_position)||!positive(l.min_extent)||!positive(l.max_extent)||
       l.min_extent>l.max_extent||!positive(l.min_mass)||!positive(l.max_mass)||l.min_mass>l.max_mass||
       !positive(l.max_linear_speed)||!positive(l.max_angular_speed)||!positive(l.max_acceleration)||!positive(l.max_friction)||
       !nonnegative(l.max_force)||!nonnegative(l.max_torque)||!nonnegative(l.max_impulse)||!nonnegative(l.max_angular_impulse)||
       !nonnegative(max_anchor))return false;
    // Leave room for representative squared distance/inertia calculations
    // and their inverses in a float backend. This is not a solver guarantee.
    const double extent_max=l.max_extent,extent_min=l.min_extent;
    const double span=2*double(l.max_position)+4*extent_max+2*double(l.max_linear_speed)+double(l.max_acceleration)+4*double(max_anchor);
    // Conservative representability bounds for combined one-tick loads,
    // small mass and small principal inertia. Real solver results still
    // have to pass the configured velocity/position bounds.
    const double seconds=double(step_ns)*1e-9;
    const double linear=(l.max_force*seconds+l.max_impulse)/l.min_mass;
    const double angular=(l.max_torque*seconds+l.max_angular_impulse)/(double(l.min_mass)*extent_min*extent_min/16);
    const double raw_linear=double(l.max_force)+l.max_impulse,raw_angular=double(l.max_torque)+l.max_angular_impulse;
    return span*span<FLT_MAX&&linear*linear<FLT_MAX&&angular*angular<FLT_MAX&&
           raw_linear*raw_linear<FLT_MAX&&raw_angular*raw_angular<FLT_MAX&&
           double(l.max_mass)*extent_max*extent_max*16<FLT_MAX&&
           double(l.min_mass)*extent_min*extent_min/16>FLT_MIN&&
           double(l.max_angular_speed)*l.max_angular_speed<FLT_MAX&&double(l.max_friction)*l.max_friction<FLT_MAX&&
           double(l.max_mass)/l.min_mass<FLT_MAX&&1./l.min_mass<FLT_MAX&&1./l.min_extent<FLT_MAX;
}
} // namespace veingine::physics::detail
