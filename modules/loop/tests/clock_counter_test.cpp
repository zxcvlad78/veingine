#include "clock_counter.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace d=veingine::loop::detail;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"clock counter: %s\n",label);exit(1);}}
struct Vector {uint64_t ticks,frequency,ns;bool valid;};
static void verify(Vector v){
    uint64_t out=UINT64_C(0x0123456789abcdef);
    check(d::counter_ns(v.ticks,v.frequency,&out)==v.valid,"conversion status");
    check(out==(v.valid?v.ns:UINT64_C(0x0123456789abcdef)),"exact conversion or unchanged failure output");
}
int main(){
    const Vector vectors[]{
        {0,0,0,false}, {1,0,0,false}, {0,10000000,0,true},
        {1,10000000,100,true}, {1,3,333333333,true}, {2,3,666666666,true},
        {123456789,10000000,12345678900,true},
        {UINT64_MAX,1,0,false}, {UINT64_MAX,1000000000,UINT64_MAX,true},
        {UINT64_MAX,999999999,0,false},
        {UINT64_MAX,UINT64_MAX,1000000000,true},
        {UINT64_MAX-1,UINT64_MAX,999999999,true},
        {UINT64_C(9223372036854775806),UINT64_C(9223372036854775807),999999999,true},
        {UINT64_C(9223372036854775807),UINT64_C(9223372036854775808),999999999,true},
        {UINT64_C(9223372036854775808),UINT64_MAX,500000000,true},
        {UINT64_C(18446744073),1,UINT64_C(18446744073000000000),true},
        {UINT64_C(18446744074),1,0,false},
    };
    for(const auto &v:vectors)verify(v);
    check(!d::counter_ns(1,1,nullptr),"null output");
    check(d::waitable_ticks(0)==0&&d::waitable_ticks(1)==1&&d::waitable_ticks(99)==1&&
          d::waitable_ticks(100)==1&&d::waitable_ticks(101)==2&&
          d::waitable_ticks(UINT64_MAX)==UINT64_C(184467440737095517),"relative 100ns ceiling");
#if defined(__SIZEOF_INT128__)
    // Independent wide-integer reference on GCC/Clang, including MinGW. The
    // native production implementation and fixed vectors need no extension.
    uint64_t seed=UINT64_C(0x123456789abcdef0);
    const auto next=[&](){seed^=seed<<13;seed^=seed>>7;seed^=seed<<17;return seed;};
    for(uint32_t i=0;i<200000;++i){
        const uint64_t ticks=next();uint64_t hz=next();
        if(i%3==0)hz=hz%UINT64_C(1000000000)+1;
        else if(i%3==1)hz=hz%UINT64_C(100000000000)+1;
        if(!hz)hz=1;
        const __uint128_t ref=__uint128_t(ticks)*d::ns_per_second/hz;
        verify({ticks,hz,uint64_t(ref),ref<=UINT64_MAX});
        const uint64_t timer=d::waitable_ticks(ticks);
        check(__uint128_t(timer)*d::ns_per_waitable_tick>=ticks&&
              (!timer||__uint128_t(timer-1)*d::ns_per_waitable_tick<ticks),"exact randomized waitable ceiling");
    }
#endif
    puts("Clock counter: exact integer conversion and relative deadline rounding PASS");
}
