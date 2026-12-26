#include "veingine/algorithm/radix_sort.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace a=veingine::algorithm;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Radix sort: %s\n",label);exit(1);}}
struct Row {uint32_t key,id;uint64_t token;};
uint32_t key(const Row &r){return r.key;}
uint32_t next(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
void exercise(uint32_t n,uint32_t mode){
    auto *rows=static_cast<Row *>(calloc(n,sizeof(Row)));auto *original=static_cast<uint32_t *>(calloc(n,sizeof(uint32_t)));
    auto *seen=static_cast<bool *>(calloc(n,sizeof(bool)));require(rows&&original&&seen,"test allocation");
    uint32_t seed=0x789ad12fu;
    for(uint32_t i=0;i<n;++i){
        const uint32_t r=next(seed);const uint32_t value=mode==0?r:mode==1?n-i:mode==2?i:mode==3?123456:uint32_t(r%257);
        rows[i]={value,i,uint64_t(value)<<32|i};original[i]=value;
    }
    const bool changed=a::radix_sort_u32(rows,n,key);
    if(mode==2||mode==3)require(!changed,"already ordered or equal keys no permutation");
    for(uint32_t i=0;i<n;++i){
        const auto &r=rows[i];require((!i||rows[i-1].key<=r.key)&&r.id<n&&!seen[r.id]&&r.key==original[r.id]&&r.token==(uint64_t(r.key)<<32|r.id),"sorted exact record permutation");
        seen[r.id]=true;
    }
    require(!a::radix_sort_u32(rows,n,key),"already sorted fast path");
    free(seen);free(original);free(rows);
}
}
int main(){
    require(!a::radix_sort_u32<Row>(nullptr,0,key),"empty");
    Row extreme[]{{UINT32_MAX,0,0},{0,1,1},{0x80000000u,2,2},{1,3,3}};
    require(a::radix_sort_u32(extreme,4,key)&&extreme[0].key==0&&extreme[1].key==1&&extreme[2].key==0x80000000u&&extreme[3].key==UINT32_MAX,"unsigned endpoints");
    const uint32_t sizes[]{1u,37u,255u,256u,257u,100000u};for(uint32_t mode=0;mode<5;++mode)for(uint32_t n:sizes)exercise(n,mode);
    puts("In-place uint32 radix sort exact permutation PASS");
}
