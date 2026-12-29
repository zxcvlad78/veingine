#include "veingine/algorithm/mix64.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace {
using veingine::algorithm::splitmix64_finalize;
// Fixed independent integer-reference vectors, including wrap/high bits.
static_assert(splitmix64_finalize(0) == 0);
static_assert(splitmix64_finalize(1) == UINT64_C(0x5692161d100b05e5));
static_assert(splitmix64_finalize(2) == UINT64_C(0xdbd238973a2b148a));
static_assert(splitmix64_finalize(3) == UINT64_C(0x1e535eede31428f0));
static_assert(splitmix64_finalize(UINT64_MAX) == UINT64_C(0xb4d055fcf2cbbd7b));
static_assert(splitmix64_finalize(UINT64_C(0x8000000000000000)) == UINT64_C(0x25c26ea579cea98a));
static_assert(splitmix64_finalize(UINT64_C(0x0123456789abcdef)) == UINT64_C(0xb2c058e4ebb5112c));
static_assert(splitmix64_finalize(UINT64_C(0xfedcba9876543210)) == UINT64_C(0xee128d82ce22fe61));
static_assert(splitmix64_finalize(UINT64_C(0x9e3779b97f4a7c15)) == UINT64_C(0xe220a8397b1dcdaf));
static_assert(splitmix64_finalize(UINT64_C(0x0000000100000001)) == UINT64_C(0x106e11b2223f6961));
}
int main() {
    // Independent LCG fixture, then hash the output bytes in fixed little
    // endian order; the expected digest was generated with arbitrary
    // precision arithmetic and explicit modulo, not this implementation.
    constexpr uint32_t count = 1000000;
    uint64_t seed = UINT64_C(0x5d9c4a366284653a), digest = UINT64_C(0xcbf29ce484222325);
    for (uint32_t i = 0; i < count; ++i) {
        seed = seed * UINT64_C(6364136223846793005) + UINT64_C(1442695040888963407);
        const uint64_t value = splitmix64_finalize(seed);
        for (uint32_t bit = 0; bit < 64; bit += 8)
            digest = (digest ^ ((value >> bit) & 255)) * UINT64_C(0x100000001b3);
    }
    const bool match = digest == UINT64_C(0xf07cf2a785f774fb);
    printf("SplitMix64 finalizer: %u values, digest %016llx, %s\n", count,
           static_cast<unsigned long long>(digest), match ? "exact" : "mismatch");
    return match ? 0 : 1;
}
