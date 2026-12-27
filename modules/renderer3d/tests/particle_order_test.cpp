#include "../src/particle_order.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace r=veingine::renderer3d;
struct Reference {double depth;uint32_t slot;};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Particle order: %s\n",label);exit(1);}}
static int reference_compare(const void *a,const void *b){
    const auto &x=*static_cast<const Reference *>(a),&y=*static_cast<const Reference *>(b);
    if(x.depth>y.depth)return -1;
    if(x.depth<y.depth)return 1;
    return x.slot<y.slot?-1:x.slot>y.slot?1:0;
}
static uint32_t random_value(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static r::ParticleSprite sprite(uint32_t i,float z){
    return {{float(i),float(i%7),z},.1f+float(i%3),.2f+float(i%5),float(i%17),{0,0,1,1},{1,.5f,.25f,.75f}};
}
static void run(uint32_t n,unsigned mode,bool binary64){
    auto *input=static_cast<r::ParticleSprite *>(malloc(size_t(n)*sizeof(r::ParticleSprite)));
    auto *copy=static_cast<r::ParticleSprite *>(malloc(size_t(n)*sizeof(r::ParticleSprite)));
    auto *scratch=static_cast<r::ParticleSprite *>(malloc(size_t(n+2)*sizeof(r::ParticleSprite)));
    auto *expected=static_cast<Reference *>(malloc(size_t(n)*sizeof(Reference)));
    const size_t key_size=binary64?sizeof(uint64_t):sizeof(double);
    auto *key_base=static_cast<unsigned char *>(malloc(size_t(n+2)*key_size));
    auto *indices=static_cast<uint32_t *>(malloc(size_t(2*n+2)*sizeof(uint32_t)));
    check(input&&copy&&scratch&&expected&&key_base&&indices,"allocate fixture");
    memset(key_base,0x5a,size_t(n+2)*key_size);
    scratch[0]=sprite(0,177);scratch[n+1]=sprite(1,-177);
    indices[0]=0x12345678;indices[2*n+1]=0x87654321;
    uint32_t seed=0x9b344ca1;
    bool ordered=true;double previous=INFINITY;
    for(uint32_t i=0;i<n;++i){
        float z{};const uint32_t raw=random_value(seed);
        switch(mode){
        case 0:z=float(i);break;
        case 1:z=-float(i);break;
        case 2:z=i&1?0.f:-0.f;break;
        case 3:z=float(int(raw%19)-9);break;
        case 4:z=ldexpf(.5f+float(raw%128)/256.f,int(raw%254)-126);if(raw&1)z=-z;break;
        default:z=float(int(raw%100000)-50000)*.01f;break;
        }
        input[i]=sprite(i,z);expected[i]={-double(z),i};ordered&=previous>=expected[i].depth;previous=expected[i].depth;
    }
    memcpy(copy,input,size_t(n)*sizeof(*input));
    qsort(expected,n,sizeof(Reference),reference_compare);
    r::Matrix4 orientation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    const r::ParticleSprite *out{};
    check(r::detail::particle_order(input,n,{},orientation,binary64,key_base+key_size,indices+1,scratch+1,&out),"actual order helper");
    check(out==(ordered?input:scratch+1),"already ordered input bypasses gathering");
    for(uint32_t i=0;i<n;++i)check(!memcmp(out+i,copy+expected[i].slot,sizeof(*out)),"exact complete payload and stable tie");
    check(!memcmp(input,copy,size_t(n)*sizeof(*input)),"immutable source");
    const auto first=sprite(0,177),last=sprite(1,-177);
    check(!memcmp(scratch,&first,sizeof(first))&&!memcmp(scratch+n+1,&last,sizeof(last)),"sprite scratch bounds");
    for(size_t i=0;i<key_size;++i)check(key_base[i]==0x5a&&key_base[size_t(n+1)*key_size+i]==0x5a,"key guard");
    check(indices[0]==0x12345678&&indices[2*n+1]==0x87654321,"index guard");
    input[n/2].color[3]=NAN;out=copy;
    check(!r::detail::particle_order(input,n,{},orientation,binary64,key_base+key_size,indices+1,scratch+1,&out)&&out==copy,"invalid sprite does not publish output");
    free(indices);free(key_base);free(expected);free(scratch);free(copy);free(input);
}
int main(){
    r::Matrix4 orientation{};const r::ParticleSprite *out{};
    check(r::detail::particle_order(nullptr,0,{},orientation,false,nullptr,nullptr,nullptr,&out)&&!out,"empty input");
    const uint32_t counts[]{1,2,7,31,255,256,257,1024,100003};uint64_t total{};
    for(uint32_t n:counts)for(unsigned mode=0;mode<6;++mode){
        run(n,mode,false);total+=n;
        if(r::detail::native_binary64()){run(n,mode,true);total+=n;}
    }
    printf("Particle order: %llu complete sprites, exact radix/comparison reference, direct upload and scratch guards PASS\n",(unsigned long long)total);
}
