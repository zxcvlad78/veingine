#pragma once
#include "veingine/algorithm/heap_sort.hpp"
namespace veingine::algorithm {
namespace detail {
inline constexpr uint32_t radix_width=256; // one byte of an unsigned key
template<class T,class Key>
void radix_partition(T *items,uint32_t count,uint32_t shift,Key key){
    // For fewer records than buckets, use the existing allocation-free
    // comparison sort rather than clearing more counters than records.
    if(count<radix_width){heap_sort(items,count,[&](const T &a,const T &b){return key(a)<key(b);});return;}
    uint32_t end[radix_width]{},next[radix_width]{};
    for(uint32_t i=0;i<count;++i)++end[(key(items[i])>>shift)&(radix_width-1)];
    uint32_t sum=0;
    for(uint32_t k=0;k<radix_width;++k){next[k]=sum;sum+=end[k];end[k]=sum;}
    // American-flag distribution in place, each swap fills a position in
    // its owned bucket. No second record array, no per-record allocation.
    for(uint32_t k=0;k<radix_width;++k){
        while(next[k]<end[k]){
            const uint32_t from=next[k],bucket=(key(items[from])>>shift)&(radix_width-1);
            if(bucket==k){++next[k];continue;}
            const uint32_t to=next[bucket]++;
            const T value=items[from];items[from]=items[to];items[to]=value;
        }
    }
    if(!shift)return;
    for(uint32_t k=0;k<radix_width;++k){
        const uint32_t begin=k?end[k-1]:0,n=end[k]-begin;
        if(n>1)radix_partition(items+begin,n,shift-8,key);
    }
}
template<class UInt,class T,class Key>
inline bool radix_sort_unsigned(T *items,uint32_t count,Key key){
    if(count<radix_width)return heap_sort(items,count,[&](const T &a,const T &b){return key(a)<key(b);});
    const UInt first=key(items[0]);UInt previous=first,difference=0;bool sorted=true;
    for(uint32_t i=1;i<count;++i){
        const UInt current=key(items[i]);sorted&=previous<=current;difference|=first^current;previous=current;
    }
    if(sorted)return false;
    uint32_t shift=sizeof(UInt)*8-8;while(shift&&!(difference>>shift))shift-=8;
    radix_partition(items,count,shift,key);return true;
}
}
// Ascending in-place unstable sort of assignable records under a pure
// uint32_t key. No heap/second record buffer; at most four recursive byte
// levels, two 256-counter arrays each. Equal keys have no promised order.
// Returns true if an unordered input was permuted, false if already ordered.
template<class T,class Key>
inline bool radix_sort_u32(T *items,uint32_t count,Key key){
    return detail::radix_sort_unsigned<uint32_t>(items,count,key);
}
// Same in-place distribution, up to eight byte levels for a 64-bit key.
template<class T,class Key>
inline bool radix_sort_u64(T *items,uint32_t count,Key key){
    return detail::radix_sort_unsigned<uint64_t>(items,count,key);
}
} // namespace veingine::algorithm
