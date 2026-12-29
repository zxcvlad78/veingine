#include "veingine/net/wire.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace n=veingine::net;
static void check(bool result,const char *label){
    if(!result){fprintf(stderr,"wire: %s\n",label);abort();}
}
int main(){
    // Explicit independent byte order vectors, with guard bytes and
    // deliberately unaligned destinations; no native socket headers.
    uint8_t bytes[]{0x5a,0,0,0,0,0x5a};
    n::wire_write_u32_be(bytes+1,0x89abcdefu);
    check(bytes[0]==0x5a&&bytes[1]==0x89&&bytes[2]==0xab&&bytes[3]==0xcd&&bytes[4]==0xef&&bytes[5]==0x5a,
        "u32 big-endian bytes and guard");
    check(n::wire_read_u32_be(bytes+1)==0x89abcdefu,"u32 explicit decode");
    n::wire_write_u16_be(bytes+1,0x1234);
    check(bytes[0]==0x5a&&bytes[1]==0x12&&bytes[2]==0x34&&bytes[3]==0xcd&&bytes[4]==0xef&&bytes[5]==0x5a,
        "u16 big-endian bytes and guard");
    check(n::wire_read_u16_be(bytes+1)==0x1234,"u16 explicit decode");
    for(uint32_t x=0;x<=UINT16_MAX;++x){
        n::wire_write_u16_be(bytes+1,uint16_t(x));
        check(n::wire_read_u16_be(bytes+1)==x&&bytes[1]==x/256&&bytes[2]==x%256&&
            bytes[0]==0x5a&&bytes[3]==0xcd&&bytes[4]==0xef&&bytes[5]==0x5a,"all u16 values");
    }
    uint32_t value=0;
    for(uint32_t i=0;i<100000u;++i){
        n::wire_write_u32_be(bytes+1,value);
        check(n::wire_read_u32_be(bytes+1)==value&&bytes[0]==0x5a&&bytes[5]==0x5a&&
            bytes[1]==value/16777216u&&bytes[2]==(value/65536u)%256u&&
            bytes[3]==(value/256u)%256u&&bytes[4]==value%256u,"u32 deterministic values and byte oracle");
        value+=0x9e3779b9u;
    }
    n::wire_write_u32_be(bytes+1,UINT32_MAX);
    check(n::wire_read_u32_be(bytes+1)==UINT32_MAX,"u32 maximum");
    puts("Portable network wire: 65536 u16 and 100000 u32 values + exact vectors PASS");
}
