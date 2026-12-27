#include "veingine/memory/aligned.hpp"
#include <stdio.h>
#include <string.h>
#if defined(VEINGINE_TEST_WRAP_POSIX)
#include <errno.h>
static volatile bool fail_native{};
static volatile unsigned native_calls{};
extern "C" int __real_posix_memalign(void **,size_t,size_t);
extern "C" int __wrap_posix_memalign(void **out,size_t alignment,size_t bytes){
    native_calls=native_calls+1;
    return fail_native?ENOMEM:__real_posix_memalign(out,alignment,bytes);
}
#endif
namespace m=veingine::memory;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Aligned memory: %s\n",label);exit(1);}
}
int main(){
    m::free_aligned(nullptr);
    check(!m::allocate_aligned(0,8)&&!m::allocate_aligned(1,0)&&
          !m::allocate_aligned(1,3)&&!m::allocate_aligned(SIZE_MAX,8)&&
          !m::allocate_aligned(1,SIZE_MAX),"reject invalid and overflowing requests");
#if defined(VEINGINE_TEST_WRAP_POSIX)
    check(!native_calls,"invalid input never reaches native allocator");
    fail_native=true;
    check(!m::allocate_aligned(33,32)&&native_calls==1,"native allocation failure");
    fail_native=false;
#endif
    constexpr size_t sizes[]={1,3,7,9,65,257,4097};
    void *blocks[sizeof(sizes)/sizeof(sizes[0])]{};
    unsigned checked{};
    for(size_t alignment=1;alignment<=4096;alignment*=2){
        for(unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);++i){
            blocks[i]=m::allocate_aligned(sizes[i],alignment);
            check(blocks[i]&&uintptr_t(blocks[i])%alignment==0&&uintptr_t(blocks[i])%sizeof(void *)==0,
                "unaltered size and requested alignment");
            memset(blocks[i],int(i+1),sizes[i]);
            ++checked;
        }
        for(unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);++i){
            const auto *p=static_cast<const unsigned char *>(blocks[i]);
            for(size_t j=0;j<sizes[i];++j)check(p[j]==i+1,"independent allocation integrity");
            m::free_aligned(blocks[i]);
        }
    }
    printf("Aligned memory: %u native blocks, nonmultiple sizes, matching free PASS\n",checked);
}
