#include "veingine/algorithm/group_sort.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace a=veingine::algorithm;
namespace {
void require(bool ok,const char *label){
    if(!ok){fprintf(stderr,"Group sort: %s\n",label);exit(1);}
}
struct Row {uint64_t key;uint32_t id,payload;};
int compare(const Row &a,const Row &b){return a.key<b.key?-1:a.key>b.key?1:0;}
uint32_t next(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
void exercise(uint32_t count,uint32_t mode){
    auto *rows=static_cast<Row *>(malloc(size_t(count)*sizeof(Row)));
    auto *original=static_cast<Row *>(malloc(size_t(count)*sizeof(Row)));
    auto *seen=static_cast<bool *>(calloc(count,sizeof(bool)));
    require(rows&&original&&seen,"test allocation");
    uint32_t seed=0x789ad12fu;bool ordered=true;
    for(uint32_t i=0;i<count;++i){
        const uint32_t random=next(seed);
        const uint64_t k=mode==0?random:mode==1?count-i:mode==2?i:mode==3?123456:
            mode==4?i%8:mode==5?random%257:mode==6?(i<count/2?i:count-i):
            mode==7?((i%2)?UINT64_MAX-i:i):uint64_t(i%2);
        rows[i]=original[i]={k,i,next(seed)};
        if(i&&compare(rows[i-1],rows[i])>0)ordered=false;
    }
    uint64_t comparisons=0;
    const bool changed=a::group_sort(rows,count,[&](const Row &x,const Row &y){++comparisons;return compare(x,y);});
    require(changed!=ordered,"exact already-ordered status");
    if(ordered)require(!memcmp(rows,original,size_t(count)*sizeof(Row)),"ordered input unchanged");
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];
        require((!i||compare(rows[i-1],r)<=0)&&r.id<count&&!seen[r.id]&&
                r.key==original[r.id].key&&r.payload==original[r.id].payload,"sorted exact record permutation");
        seen[r.id]=true;
    }
    uint32_t log=1;for(uint32_t n=count;n>1;n>>=1)++log;
    require(comparisons<=uint64_t(count)*(8*log+4),"bounded worst-case comparator work");
    if(mode==4&&count>=100000)require(comparisons<6*uint64_t(count),"duplicate group comparisons linear in records");
    require(!a::group_sort(rows,count,compare),"sorted fast path");
    free(seen);free(original);free(rows);
}
}
int main(){
    require(!a::group_sort<Row>(nullptr,0,compare),"empty");
    Row wide[]{{3,0,9},{1,1,7},{2,2,8},{1,3,6}};
    require(a::group_sort(wide,4,[](const Row &x,const Row &y)->int64_t{
        return x.key<y.key?INT64_MIN:x.key>y.key?INT64_MAX:0;
    })&&wide[0].key==1&&wide[1].key==1&&wide[2].key==2&&wide[3].key==3,"wide comparator sign");
    const uint32_t sizes[]{1u,2u,3u,37u,255u,256u,257u,100000u};
    for(uint32_t mode=0;mode<9;++mode)for(uint32_t n:sizes)exercise(n,mode);
    puts("Group sort exact permutation and bounded repeated-key work PASS");
}
