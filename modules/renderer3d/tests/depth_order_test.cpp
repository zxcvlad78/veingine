#include "../src/depth_order.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace r=veingine::renderer3d::detail;
struct Record {uint64_t id,payload[9];};
struct Reference {double depth;uint32_t slot;};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Transparent order: %s\n",label);exit(1);}}
static Record record(uint64_t id){Record result{};result.id=id;for(unsigned i=0;i<9;++i)result.payload[i]=(id+1)*(i+1);return result;}
static int reference_compare(const void *a,const void *b){
    const auto &x=*static_cast<const Reference *>(a),&y=*static_cast<const Reference *>(b);
    if(x.depth>y.depth)return -1;
    if(x.depth<y.depth)return 1;
    return x.slot>y.slot?-1:x.slot<y.slot?1:0;
}
static uint32_t random_value(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static void run(uint32_t count,unsigned mode,uint32_t trial){
    auto *records=static_cast<Record *>(malloc(size_t(count+2)*sizeof(Record)));
    auto *depths=static_cast<double *>(malloc(size_t(count+2)*sizeof(double)));
    auto *depth_copy=static_cast<double *>(malloc(size_t(count+2)*sizeof(double)));
    auto *expected=static_cast<Reference *>(malloc(size_t(count)*sizeof(Reference)));
    auto *scratch=static_cast<uint32_t *>(malloc(size_t(2*count+2)*sizeof(uint32_t)));
    auto *keys=static_cast<uint64_t *>(malloc(size_t(count+2)*sizeof(uint64_t)));
    check(records&&depths&&depth_copy&&expected&&scratch&&keys,"allocate bounded fixture");
    const Record first_guard=record(UINT64_C(0x1234)),last_guard=record(UINT64_C(0x5678));
    records[0]=first_guard;records[count+1]=last_guard;
    depths[0]=DBL_MAX;depths[count+1]=-DBL_MAX;
    scratch[0]=0x12345678;scratch[2*count+1]=0x87654321;
    keys[0]=UINT64_C(0x12345678abcdef01);keys[count+1]=UINT64_C(0x87654321abcdef01);
    uint32_t seed=UINT32_C(0x31415926)^trial;if(!seed)seed=1;
    for(uint32_t i=0;i<count;++i){
        const uint32_t value=random_value(seed);double depth{};
        switch(mode){
        case 0: depth=1;break; // all equal, extraction tie
        case 1: depth=double(i);break; // already ordered extraction
        case 2: depth=-double(i);break; // reverse extraction
        case 3: depth=i&1?0.0:-0.0;break; // equal signed zeros
        case 4: depth=double(int(value%17)-8);break; // repeated signed depths
        case 5: depth=double(value)-double(UINT32_MAX)/2;break;
        case 6:{const double special[]{DBL_MAX,-DBL_MAX,DBL_MIN,-DBL_MIN,0.,-0.,1.,-1.};depth=special[value%8];break;}
        case 7: depth=i<count/2?double(i):double(count-i);break;
        case 8: depth=ldexp(.5+double(value%1048576)/2097152.,int(value%2046)-1022);if(value&1)depth=-depth;break;
        default: depth=double(value%1024)*nextafter(0.0,1.0);if(value&1)depth=-depth;break;
        }
        records[i+1]=record(i);depths[i+1]=depth;expected[i]={depth,i};
    }
    memcpy(depth_copy,depths,size_t(count+2)*sizeof(double));
    qsort(expected,count,sizeof(Reference),reference_compare);
    r::sort_depth_tail(records+1,depths+1,count,keys+1,scratch+1);
    for(uint32_t i=0;i<count;++i){const Record original=record(expected[i].slot);check(!memcmp(&records[i+1],&original,sizeof(Record)),"exact key order and complete payload permutation");}
    check(!memcmp(depths,depth_copy,size_t(count+2)*sizeof(double)),"depth storage unchanged");
    check(!memcmp(&records[0],&first_guard,sizeof(Record))&&!memcmp(&records[count+1],&last_guard,sizeof(Record)),"record bounds");
    check(scratch[0]==0x12345678&&scratch[2*count+1]==0x87654321,"scratch bounds");
    check(keys[0]==UINT64_C(0x12345678abcdef01)&&keys[count+1]==UINT64_C(0x87654321abcdef01),"key scratch bounds");
    free(keys);free(scratch);free(expected);free(depth_copy);free(depths);free(records);
}
int main(){
    r::sort_depth_tail<Record>(nullptr,nullptr,0,nullptr,nullptr);
    Record singleton=record(42),copy=singleton;r::sort_depth_tail(&singleton,nullptr,1,nullptr,nullptr);
    check(!memcmp(&singleton,&copy,sizeof(Record)),"empty and singleton do not access scratch");
    const uint32_t counts[]{2,3,7,31,255,256,257,1024,100003};
    uint64_t checked{};
    for(uint32_t count:counts)for(unsigned mode=0;mode<10;++mode){
        const unsigned trials=count>1024?3:12;
        for(unsigned trial=0;trial<trials;++trial){run(count,mode,trial);checked+=count;}
    }
    printf("Transparent depth order: %s, %llu complete records, signed extremes/zeros, ties, exact payload and scratch guards PASS\n",r::native_binary64()?"stable binary64 radix":"comparison fallback",(unsigned long long)checked);
}
