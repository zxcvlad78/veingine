#pragma once
#include <stdint.h>

namespace veingine::algorithm {
// Insert into an ascending caller-owned prefix. Caller provides at least
// count + 1 entries; value is copied before moving any existing element.
// Intended for bounded small ordinal lists, no allocation or second buffer.
inline void insert_sorted_u32(uint32_t *items,uint32_t count,uint32_t value){
    while(count&&items[count-1]>value){
        items[count]=items[count-1];--count;
    }
    items[count]=value;
}
} // namespace veingine::algorithm
