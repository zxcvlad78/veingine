#pragma once
#include <stdint.h>

namespace veingine::algorithm {

// The SplitMix64 output permutation (Steele, Lea and Flood).
// All arithmetic is unsigned modulo 2^64. This is only the stateless
// finalizer, not a random-state transition, byte hash or security primitive.
// Callers own their input encoding, seed advance and table reduction.
constexpr uint64_t splitmix64_finalize(uint64_t value) {
    value = (value ^ (value >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    value = (value ^ (value >> 27)) * UINT64_C(0x94d049bb133111eb);
    return value ^ (value >> 31);
}

} // namespace veingine::algorithm
