#pragma once
#include <stdint.h>

namespace veingine::algorithm {
// Thread-safe process-local monotonically increasing identity. Counter is
// caller-owned and initially zero. Zero return means permanent exhaustion;
// no wraparound or reuse. Only use this for allocation, never hot iteration.
inline uint64_t next_identity(uint64_t &counter){
    uint64_t id=__atomic_load_n(&counter,__ATOMIC_RELAXED);
    while(id!=UINT64_MAX){
        if(__atomic_compare_exchange_n(&counter,&id,id+1,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return id+1;
    }
    return 0;
}
} // namespace veingine::algorithm
