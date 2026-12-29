#include "veingine/threading/atomic.hpp"
#include "veingine/threading/thread.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace t=veingine::threading;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"atomic: %s\n",label);exit(1);}
}
struct Shared {t::AtomicWord32 flag;uint64_t payload;};
constexpr uint32_t iterations=100000;
static void *producer(void *opaque){
    auto &s=*static_cast<Shared *>(opaque);
    for(uint32_t i=1;i<=iterations;++i){
        while(t::atomic_load_acquire(s.flag))t::yield();
        s.payload=uint64_t(i)*UINT64_C(0x9e3779b97f4a7c15);
        t::atomic_store_release(s.flag,1);
    }
    return nullptr;
}
template<typename Storage,typename T> static void counter(Storage value,T high,T amount){
    T expected=0;
    check(!t::atomic_compare_exchange_relaxed(value,expected,high)&&expected==7,"CAS failure updates expected");
    check(t::atomic_compare_exchange_relaxed(value,expected,high)&&t::atomic_load_relaxed(value)==high,"CAS high bits");
    t::atomic_sub_relaxed(value,amount);
    check(t::atomic_load_relaxed(value)==T(high-amount),"relaxed subtraction");
}
int main(){
    counter(t::AtomicWord32(7),UINT32_C(0x80000001),UINT32_C(0x7fffffff));
    counter(uint64_t(7),UINT64_C(0x8000000000000001),UINT64_C(0x7fffffffffffffff));
    uint64_t references=UINT64_C(0x8000000000000001);
    check(t::atomic_sub_fetch_acq_rel(references,UINT64_C(0x8000000000000000))==1&&
          t::atomic_sub_fetch_acq_rel(references,1)==0,"acq_rel returns new count");
    Shared s{};t::Thread worker{};
    check(!t::thread_start(&worker,producer,&s),"producer thread");
    for(uint32_t i=1;i<=iterations;++i){
        uint32_t expected=1;
        while(!t::atomic_compare_exchange_acquire(s.flag,expected,2)){expected=1;t::yield();}
        check(s.payload==uint64_t(i)*UINT64_C(0x9e3779b97f4a7c15),"published payload");
        t::atomic_store_release(s.flag,0);
    }
    check(!t::thread_join(&worker)&&!t::atomic_load_acquire(s.flag),"publication lifecycle");
    puts("atomics: 32/64-bit CAS/subtraction and 100000 acquired/released publications PASS");
}
