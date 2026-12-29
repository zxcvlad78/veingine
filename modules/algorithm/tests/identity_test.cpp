#include "veingine/algorithm/identity.hpp"
#include "veingine/threading/thread.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace a=veingine::algorithm;
namespace t=veingine::threading;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"identity: %s\n",label);exit(1);}
}
struct Work {uint64_t *counter,*results;size_t count;};
static void *allocate(void *ptr){
    auto &w=*static_cast<Work *>(ptr);
    for(size_t i=0;i<w.count;++i)w.results[i]=a::next_identity(*w.counter);
    return nullptr;
}
static void parallel_range(uint64_t initial,size_t expected,size_t count){
    // One worker plus caller; no duplicate, skipped or wrapped identity
    // even when both contend for the last available values.
    uint64_t counter=initial;
    auto *results=static_cast<uint64_t *>(calloc(count*2,sizeof(uint64_t)));
    auto *seen=static_cast<bool *>(calloc(expected,sizeof(bool)));
    check(results&&seen,"fixture allocation");
    Work first{&counter,results,count},second{&counter,results+count,count};
    t::Thread worker{};
    check(!t::thread_start(&worker,allocate,&first),"worker start");
    allocate(&second);
    check(!t::thread_join(&worker),"worker join");
    size_t accepted=0,exhausted=0;
    for(size_t i=0;i<count*2;++i){
        const uint64_t id=results[i];
        if(!id){++exhausted;continue;}
        check(id>initial&&id-initial<=expected,"identity in range");
        const auto index=size_t(id-initial-1);
        check(!seen[index],"identity unique");
        seen[index]=true;++accepted;
    }
    check(accepted==expected&&exhausted==count*2-expected,"exact counts");
    check(counter==initial+expected,"final counter");
    if(counter==UINT64_MAX)check(!a::next_identity(counter)&&counter==UINT64_MAX,"permanent exhaustion");
    free(seen);free(results);
}
int main(){
    uint64_t counter=0;
    check(a::next_identity(counter)==1&&a::next_identity(counter)==2,"initial identity");
    counter=UINT64_MAX-1;
    check(a::next_identity(counter)==UINT64_MAX&&!a::next_identity(counter)&&counter==UINT64_MAX,"last identity");
    uint64_t value=UINT64_C(0x8000000000000001),expected=0;
    check(!t::atomic_compare_exchange_relaxed(value,expected,3)&&expected==value,"CAS failure updates expected");
    check(t::atomic_compare_exchange_relaxed(value,expected,UINT64_MAX)&&expected==UINT64_C(0x8000000000000001)&&
          t::atomic_load_relaxed(value)==UINT64_MAX,"CAS preserves high bits");
    parallel_range(0,100000,50000);
    parallel_range(UINT64_MAX-1000,1000,2000);
    puts("identity: 100000 concurrent IDs, 1000 final IDs, exact uniqueness, exhaustion and high bits PASS");
}
