#pragma once
#include <math.h>

namespace veingine::animation::detail {
// Durations originate from validated clips; rig and atlas use different
// endpoint conventions. Both are safely far below DBL_MAX/2.
inline bool normalize_time(double duration,double time,bool loop,double *out){
    if(!isfinite(time)||!isfinite(duration)||duration<0||(loop&&duration<=0))return false;
    if(loop){
        if(time<0||time>=duration)time=fmod(time,duration);
        if(time<0)time+=duration;
        if(time>=duration)time=0;
    }else{
        if(time<0)time=0;
        if(time>duration)time=duration;
    }
    *out=time;return true;
}
inline bool advance_time(double duration,double time,double delta,bool loop,double *out){
    double normalized{};
    if(!isfinite(delta)||!normalize_time(duration,time,loop,&normalized))return false;
    if(loop&&(delta<=-duration||delta>=duration))delta=fmod(delta,duration);
    return normalize_time(duration,normalized+delta,loop,out);
}
} // namespace veingine::animation::detail
