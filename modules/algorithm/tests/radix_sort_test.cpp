#include "veingine/algorithm/radix_sort.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace a=veingine::algorithm;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Radix sort: %s\n",label);exit(1);}}
template<class UInt>struct Row {UInt key;uint32_t id;uint64_t token;};
template<class UInt>UInt key(const Row<UInt> &r){return r.key;}
uint32_t next(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
template<class UInt>UInt random_key(uint32_t &seed){
    const uint32_t low=next(seed);
    if constexpr(sizeof(UInt)==8)return (uint64_t(next(seed))<<32)|low;
    else return low;
}
template<class UInt>bool sort_rows(Row<UInt> *rows,uint32_t count){
    if constexpr(sizeof(UInt)==8)return a::radix_sort_u64(rows,count,key<UInt>);
    else return a::radix_sort_u32(rows,count,key<UInt>);
}
template<class UInt>uint64_t token(UInt value,uint32_t id){
    return uint64_t(value)^(uint64_t(id)*0x9e3779b97f4a7c15ull);
}
template<class UInt>void exercise(uint32_t n,uint32_t mode){
    auto *rows=static_cast<Row<UInt> *>(calloc(n,sizeof(Row<UInt>)));
    auto *original=static_cast<UInt *>(calloc(n,sizeof(UInt)));
    auto *seen=static_cast<bool *>(calloc(n,sizeof(bool)));
    require(rows&&original&&seen,"test allocation");
    uint32_t seed=0x789ad12fu;
    for(uint32_t i=0;i<n;++i){
        const UInt r=random_key<UInt>(seed);
        UInt value=mode==0?r:mode==1?n-i:mode==2?i:mode==3?123456:UInt(r%257);
        if constexpr(sizeof(UInt)==8){
            // Exercise common high/low words, including true total keys
            // with signed-order conversion and unique entity tie-breaker.
            if(mode==5)value=(uint64_t(uint32_t(r)^0x80000000u)<<32)|i;
            if(mode==6)value=0xabcd123400000000ull|uint32_t(r);
            if(mode==7)value=(uint64_t(uint32_t(r))<<32)|0x31415926u;
            if(mode==8)value=(uint64_t(uint32_t(r%257))<<32)|i;
        }
        rows[i]={value,i,token(value,i)};original[i]=value;
    }
    const bool changed=sort_rows(rows,n);
    if(mode==2||mode==3)require(!changed,"already ordered or equal keys no permutation");
    for(uint32_t i=0;i<n;++i){
        const auto &r=rows[i];
        require((!i||rows[i-1].key<=r.key)&&r.id<n&&!seen[r.id]&&
                r.key==original[r.id]&&r.token==token(r.key,r.id),"sorted exact record permutation");
        seen[r.id]=true;
    }
    require(!sort_rows(rows,n),"already sorted fast path");
    free(seen);free(original);free(rows);
}
template<class UInt>void test_width(){
    require(!sort_rows<UInt>(nullptr,0),"empty");
    constexpr UInt highest=~UInt(0),sign=UInt(1)<<(sizeof(UInt)*8-1);
    Row<UInt> extreme[]{{highest,0,0},{0,1,1},{sign,2,2},{1,3,3}};
    require(sort_rows(extreme,4)&&extreme[0].key==0&&extreme[1].key==1&&
            extreme[2].key==sign&&extreme[3].key==highest,"unsigned endpoints");
    const uint32_t sizes[]{1u,37u,255u,256u,257u,100000u};
    for(uint32_t mode=0;mode<(sizeof(UInt)==8?9u:5u);++mode)
        for(uint32_t n:sizes)exercise<UInt>(n,mode);
}
}
int main(){
    test_width<uint32_t>();test_width<uint64_t>();
    puts("In-place uint32/uint64 radix sort exact permutation PASS");
}
