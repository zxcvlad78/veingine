#pragma once
#include "veingine/audio/spatial.hpp"
#include <math.h>

namespace veingine::audio::detail {
inline bool valid_level(float gain){return isfinite(gain)&&gain>=0.f&&gain<=1.f;}
inline bool valid_gain(float volume,float pan){return valid_level(volume)&&isfinite(pan)&&fabsf(pan)<=1.f;}
inline bool finite_vec(const AudioVec3 &v){return isfinite(v.x)&&isfinite(v.y)&&isfinite(v.z);}
inline bool valid_distance(float reference,float maximum){
    return isfinite(reference)&&isfinite(maximum)&&reference>0.f&&maximum>reference;
}
inline bool valid_source(const AudioSpatial &s){
    return finite_vec(s.position)&&valid_distance(s.reference_distance,s.max_distance);
}
inline bool valid_listener(const AudioListener &l){
    return finite_vec(l.position)&&finite_vec(l.right)&&(l.right.x!=0.f||l.right.y!=0.f||l.right.z!=0.f);
}
// Mixer configuration is immutable for its entire lifetime.
uint32_t bus_capacity(const AudioMixer *);
}
