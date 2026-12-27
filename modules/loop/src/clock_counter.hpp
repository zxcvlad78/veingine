#pragma once
#include <stdint.h>

namespace veingine::loop::detail {
inline constexpr uint64_t ns_per_second=UINT64_C(1000000000);
inline constexpr uint64_t ns_per_waitable_tick=100; // Windows relative timer unit, nanoseconds.

// floor(remainder * 1e9 / frequency). Rare large-frequency case: binary
// long division of the product without a 128-bit compiler extension.
inline uint64_t fractional_ns(uint64_t remainder,uint64_t frequency){
    if(remainder<=UINT64_MAX/ns_per_second)return remainder*ns_per_second/frequency;
    uint64_t quotient=0,residue=0;
    // Highest bit of 1e9 is bit 29. All intermediate residuals remain < frequency.
    for(uint64_t bit=UINT64_C(1)<<29;bit;bit>>=1){
        quotient*=2;
        if(residue>=frequency-residue){residue-=frequency-residue;++quotient;}
        else residue+=residue;
        if(ns_per_second&bit){
            if(residue>=frequency-remainder){residue-=frequency-remainder;++quotient;}
            else residue+=remainder;
        }
    }
    return quotient;
}
inline bool counter_ns(uint64_t ticks,uint64_t frequency,uint64_t *out){
    if(!out||!frequency)return false;
    const uint64_t whole=ticks/frequency;
    if(whole>UINT64_MAX/ns_per_second)return false;
    const uint64_t fractional=fractional_ns(ticks%frequency,frequency);
    const uint64_t base=whole*ns_per_second;
    if(fractional>UINT64_MAX-base)return false;
    *out=base+fractional;return true;
}
// Round up a positive nanosecond duration; even UINT64_MAX fits in signed
// 100ns timer units. Never schedule an earlier deadline by truncation.
inline uint64_t waitable_ticks(uint64_t remaining_ns){
    return remaining_ns/ns_per_waitable_tick+(remaining_ns%ns_per_waitable_tick!=0);
}
} // namespace veingine::loop::detail
