#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/algorithm/identity.hpp"
#include <stdlib.h>
#include <stdio.h>

namespace {
struct Record {uint64_t key;uint32_t id;};
bool less(const Record &a,const Record &b){return a.key<b.key;}
bool total_less(const Record &a,const Record &b){return a.key!=b.key?a.key<b.key:a.id<b.id;}
int compare(const void *p,const void *q){
    const auto &a=*static_cast<const Record *>(p),&b=*static_cast<const Record *>(q);
    return total_less(a,b)?-1:total_less(b,a)?1:0;
}
uint32_t next(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
constexpr uint32_t capacity=257; // odd-sized fixture exercises last single child
bool verify(Record *a,Record *reference,uint32_t n){
    veingine::algorithm::heap_sort(a,n,total_less);
    qsort(reference,n,sizeof(Record),compare);
    for(uint32_t i=0;i<n;++i)if(a[i].key!=reference[i].key||a[i].id!=reference[i].id)return false;
    return true;
}
}
int main(){
    using veingine::algorithm::heap_sort;
    if(heap_sort(static_cast<Record *>(nullptr),0,less))return 1;
    Record one{UINT64_MAX,0};if(heap_sort(&one,1,less))return 1;
    if(one.key!=UINT64_MAX||one.id)return 1;
    Record order[]{{2,0},{1,1}};
    if(!heap_sort(order,2,less)||heap_sort(order,2,less)||order[0].key!=1)return 8;
    Record a[capacity],reference[capacity];
    for(uint32_t i=0;i<capacity;++i)a[i]=reference[i]={i,i};
    if(!verify(a,reference,capacity))return 2;
    for(uint32_t i=0;i<capacity;++i)a[i]=reference[i]={UINT64_MAX-i,i};
    if(!verify(a,reference,capacity))return 3;
    uint32_t seed=UINT32_C(0xa452431d);
    for(uint32_t round=0;round<capacity;++round){
        const uint32_t n=round+1;
        for(uint32_t i=0;i<n;++i)a[i]=reference[i]={next(seed)%17,i};
        if(!verify(a,reference,n))return 4;
        // Weak key sort must still preserve every original record, without
        // requiring stable ordering among equal keys.
        for(uint32_t i=0;i<n;++i)a[i]={i%3,i};
        heap_sort(a,n,less);bool seen[capacity]{};
        for(uint32_t i=0;i<n;++i){
            if((i&&less(a[i],a[i-1]))||a[i].id>=n||seen[a[i].id]||a[i].key!=a[i].id%3)return 5;
            seen[a[i].id]=true;
        }
    }
    uint64_t counter=0;
    if(veingine::algorithm::next_identity(counter)!=1||veingine::algorithm::next_identity(counter)!=2)return 6;
    counter=UINT64_MAX-1;
    if(veingine::algorithm::next_identity(counter)!=UINT64_MAX||veingine::algorithm::next_identity(counter)!=0||
       veingine::algorithm::next_identity(counter)!=0||counter!=UINT64_MAX)return 7;
    puts("algorithm heap sort and nonwrapping identity passed");return 0;
}
