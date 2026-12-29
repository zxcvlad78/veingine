#pragma once
#include <stdint.h>
namespace veingine::algorithm {
// Nonzero input. GCC/Clang use a native bit index; other compilers use
// six narrowing steps without a platform-specific dependency.
inline uint32_t first_bit64(uint64_t value){
#if defined(__GNUC__) || defined(__clang__)
    return uint32_t(__builtin_ctzll(value));
#else
    uint32_t index=0;
    for(uint32_t half=32;half;half/=2){
        const uint64_t mask=(uint64_t(1)<<half)-1;
        if(!(value&mask)){index+=half;value>>=half;}
    }
    return index;
#endif
}
}
