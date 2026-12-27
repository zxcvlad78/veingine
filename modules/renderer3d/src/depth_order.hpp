#pragma once
#include "veingine/algorithm/group_sort.hpp"
#include <float.h>
#include <stdint.h>
#include <string.h>

namespace veingine::renderer3d::detail {
inline bool native_binary64(){
    if constexpr(sizeof(double)==sizeof(uint64_t)&&FLT_RADIX==2&&DBL_MANT_DIG==53&&DBL_MAX_EXP==1024){
        // Binary64 value model alone does not require the native byte layout.
        const double positive=1.,negative=-1.;uint64_t p{},n{};
        memcpy(&p,&positive,sizeof(p));memcpy(&n,&negative,sizeof(n));
        return p==UINT64_C(0x3ff0000000000000)&&n==UINT64_C(0xbff0000000000000);
    }
    return false;
}
inline uint64_t descending_depth_bits(double depth){
    constexpr uint64_t sign=UINT64_C(1)<<63;
    // Canonicalize signed zero for the same tie semantics as finite comparison.
    const double value=depth==0?0.0:depth;
    uint64_t bits{};
    if constexpr(sizeof(double)==sizeof(bits))memcpy(&bits,&value,sizeof(bits));
    return (bits&sign)?bits:~(bits^sign);
}
// Physical tail records and depth keys are in reverse extraction order.
// Depths were validated finite during extraction; ties preserve extraction
// order even for signed zero. Key scratch holds count uint64_t and permutation
// scratch 2*count uint32_t values; none alias records or depths. No allocation.
// Keys are sorted indirectly, then the whole records move in a single permutation.
template<typename Record>
void sort_depth_tail(Record *records,const double *depths,uint32_t count,uint64_t *keys,uint32_t *scratch){
    if(count<2)return;
    bool ordered=true;
    for(uint32_t i=1;i<count;++i)if(depths[i]<depths[i-1]){ordered=false;break;}
    if(ordered){
        for(uint32_t i=0,j=count-1;i<j;++i,--j){
            const Record value=records[i];records[i]=records[j];records[j]=value;
        }
        return;
    }
    auto *order=scratch;
    auto *destination=order+count;
    for(uint32_t i=0;i<count;++i)order[i]=count-1-i;
    if(native_binary64()){
        uint64_t difference=0;
        for(uint32_t i=0;i<count;++i){keys[i]=descending_depth_bits(depths[i]);difference|=keys[i]^keys[0];}
        // Stable least-significant-byte distribution; skip uniform bytes.
        for(unsigned shift=0;shift<64;shift+=8){
            if(!((difference>>shift)&255u))continue;
            uint32_t offsets[256]{};
            for(uint32_t i=0;i<count;++i)++offsets[(keys[order[i]]>>shift)&255u];
            uint32_t total=0;
            for(auto &offset:offsets){const uint32_t n=offset;offset=total;total+=n;}
            for(uint32_t i=0;i<count;++i){const uint32_t id=order[i];destination[offsets[(keys[id]>>shift)&255u]++]=id;}
            auto *next=order;order=destination;destination=next;
        }
    }else{
        algorithm::group_sort(order,count,[depths](uint32_t a,uint32_t b){
            if(depths[a]>depths[b])return -1;
            if(depths[a]<depths[b])return 1;
            return a>b?-1:a<b?1:0;
        });
    }
    for(uint32_t i=0;i<count;++i)destination[order[i]]=i;
    // Each swap fixes one destination; at most count-1 whole-record swaps.
    for(uint32_t i=0;i<count;++i)while(destination[i]!=i){
        const uint32_t j=destination[i];const Record value=records[i];records[i]=records[j];records[j]=value;
        const uint32_t next=destination[i];destination[i]=destination[j];destination[j]=next;
    }
}
} // namespace veingine::renderer3d::detail
