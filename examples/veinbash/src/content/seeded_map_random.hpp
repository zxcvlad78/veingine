#pragma once
#include <stdint.h>
namespace veingine::examples::veinbash::map_random {
// Stable integer avalanche. Independent streams keep terrain and placement
// sampling reproducible when the number of vegetation templates changes.
inline uint32_t mix(uint32_t x){
    x^=x>>16;x*=UINT32_C(0x7feb352d);x^=x>>15;x*=UINT32_C(0x846ca68b);return x^(x>>16);
}
inline uint32_t sample(uint32_t seed,uint32_t x,uint32_t z,uint32_t stream){
    return mix(seed ^ mix(x+UINT32_C(0x9e3779b9)) ^ mix(z+UINT32_C(0x85ebca6b)) ^ mix(stream));
}
inline uint32_t interpolate(uint32_t a,uint32_t b,uint32_t f,uint32_t unit){
    return uint32_t((uint64_t(a)*(unit-f)+uint64_t(b)*f)/unit);
}
inline uint32_t noise(uint32_t seed,uint32_t x,uint32_t z,uint32_t period,uint32_t stream){
    const uint32_t sx=x/period,sz=z/period,fx=x%period,fz=z%period;
    const auto a=sample(seed,sx,sz,stream)>>16,b=sample(seed,sx+1,sz,stream)>>16;
    const auto c=sample(seed,sx,sz+1,stream)>>16,d=sample(seed,sx+1,sz+1,stream)>>16;
    return interpolate(interpolate(a,b,fx,period),interpolate(c,d,fx,period),fz,period);
}
}
