#pragma once
#include "veingine/threading/native.hpp"

namespace veingine::threading {
// Naturally aligned mutable uint64_t storage, initialized before publication.
// Concurrent accesses must all use these operations. The minimum guarantee is
// relaxed ordering: Windows Interlocked operations are stronger. A relaxed
// value is not a publication barrier for unrelated memory.
static_assert(alignof(uint64_t)>=8, "64-bit atomic storage must be naturally aligned");
#if defined(_WIN32)
inline uint64_t atomic_load_relaxed(uint64_t &value){
    static_assert(sizeof(LONG64)==sizeof(uint64_t));
    return static_cast<uint64_t>(InterlockedCompareExchange64(
        reinterpret_cast<volatile LONG64 *>(&value),0,0));
}
inline bool atomic_compare_exchange_relaxed(uint64_t &value,uint64_t &expected,uint64_t desired){
    const auto old=static_cast<uint64_t>(InterlockedCompareExchange64(
        reinterpret_cast<volatile LONG64 *>(&value),static_cast<LONG64>(desired),static_cast<LONG64>(expected)));
    if(old==expected)return true;
    expected=old;
    return false;
}
#else
static_assert(__atomic_always_lock_free(sizeof(uint64_t),nullptr), "64-bit atomics must be lock-free");
inline uint64_t atomic_load_relaxed(uint64_t &value){return __atomic_load_n(&value,__ATOMIC_RELAXED);}
inline bool atomic_compare_exchange_relaxed(uint64_t &value,uint64_t &expected,uint64_t desired){
    return __atomic_compare_exchange_n(&value,&expected,desired,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
#endif
} // namespace veingine::threading
