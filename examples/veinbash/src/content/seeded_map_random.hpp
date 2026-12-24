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
}
