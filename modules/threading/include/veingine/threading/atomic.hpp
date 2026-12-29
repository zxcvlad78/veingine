#pragma once
#include "veingine/threading/native.hpp"

namespace veingine::threading {
// Naturally aligned mutable AtomicWord32/uint64_t storage, initialized before publication.
// Concurrent accesses must all use these operations. The minimum guarantee is
// requested ordering: Windows Interlocked operations are stronger. A relaxed
// value is not a publication barrier for unrelated memory.
// Use the exact native storage type on Windows, not a same-width unrelated
// C++ integer type cast to LONG*. Values are exposed as unsigned bit patterns.
#if defined(_WIN32)
using AtomicWord32=LONG;
#else
using AtomicWord32=uint32_t;
#endif
static_assert(sizeof(AtomicWord32)==4&&alignof(AtomicWord32)>=4, "32-bit atomic storage must be naturally aligned");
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
inline void atomic_sub_relaxed(uint64_t &value,uint64_t amount){
    InterlockedExchangeAdd64(reinterpret_cast<volatile LONG64 *>(&value),static_cast<LONG64>(uint64_t(0)-amount));
}
inline uint32_t atomic_load_relaxed(AtomicWord32 &value){
    static_assert(sizeof(LONG)==sizeof(uint32_t));
    return static_cast<uint32_t>(InterlockedCompareExchange(&value,0,0));
}
inline bool atomic_compare_exchange_relaxed(AtomicWord32 &value,uint32_t &expected,uint32_t desired){
    const auto old=static_cast<uint32_t>(InterlockedCompareExchange(
        &value,static_cast<LONG>(desired),static_cast<LONG>(expected)));
    if(old==expected)return true;
    expected=old;
    return false;
}
inline void atomic_sub_relaxed(AtomicWord32 &value,uint32_t amount){
    InterlockedExchangeAdd(&value,static_cast<LONG>(uint32_t(0)-amount));
}
inline bool atomic_compare_exchange_acquire(AtomicWord32 &value,uint32_t &expected,uint32_t desired){
    return atomic_compare_exchange_relaxed(value,expected,desired); // stronger native ordering
}
inline uint64_t atomic_sub_fetch_acq_rel(uint64_t &value,uint64_t amount){
    const auto old=static_cast<uint64_t>(InterlockedExchangeAdd64(
        reinterpret_cast<volatile LONG64 *>(&value),static_cast<LONG64>(uint64_t(0)-amount)));
    return old-amount;
}
inline uint32_t atomic_load_acquire(AtomicWord32 &value){return atomic_load_relaxed(value);}
inline void atomic_store_release(AtomicWord32 &value,uint32_t desired){
    InterlockedExchange(&value,static_cast<LONG>(desired));
}

#else
static_assert(__atomic_always_lock_free(sizeof(AtomicWord32),nullptr), "32-bit atomics must be lock-free");
static_assert(__atomic_always_lock_free(sizeof(uint64_t),nullptr), "64-bit atomics must be lock-free");
inline uint64_t atomic_load_relaxed(uint64_t &value){return __atomic_load_n(&value,__ATOMIC_RELAXED);}
inline bool atomic_compare_exchange_relaxed(uint64_t &value,uint64_t &expected,uint64_t desired){
    return __atomic_compare_exchange_n(&value,&expected,desired,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
inline void atomic_sub_relaxed(uint64_t &value,uint64_t amount){__atomic_fetch_sub(&value,amount,__ATOMIC_RELAXED);}
inline uint32_t atomic_load_relaxed(AtomicWord32 &value){return __atomic_load_n(&value,__ATOMIC_RELAXED);}
inline bool atomic_compare_exchange_relaxed(AtomicWord32 &value,uint32_t &expected,uint32_t desired){
    return __atomic_compare_exchange_n(&value,&expected,desired,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
inline void atomic_sub_relaxed(AtomicWord32 &value,uint32_t amount){__atomic_fetch_sub(&value,amount,__ATOMIC_RELAXED);}
inline bool atomic_compare_exchange_acquire(AtomicWord32 &value,uint32_t &expected,uint32_t desired){
    return __atomic_compare_exchange_n(&value,&expected,desired,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
inline uint64_t atomic_sub_fetch_acq_rel(uint64_t &value,uint64_t amount){
    return __atomic_sub_fetch(&value,amount,__ATOMIC_ACQ_REL);
}
inline uint32_t atomic_load_acquire(AtomicWord32 &value){return __atomic_load_n(&value,__ATOMIC_ACQUIRE);}
inline void atomic_store_release(AtomicWord32 &value,uint32_t desired){__atomic_store_n(&value,desired,__ATOMIC_RELEASE);}

#endif
} // namespace veingine::threading
