#pragma once
#include "veingine/threading/atomic.hpp"

namespace veingine::algorithm {
// Thread-safe process-local monotonically increasing identity. Counter is
// caller-owned and initially zero. Zero return means permanent exhaustion;
// no wraparound or reuse. Only use this for allocation, never hot iteration.
inline uint64_t next_identity(uint64_t &counter){
    uint64_t id=threading::atomic_load_relaxed(counter);
    while(id!=UINT64_MAX){
        if(threading::atomic_compare_exchange_relaxed(counter,id,id+1))return id+1;
    }
    return 0;
}
} // namespace veingine::algorithm
