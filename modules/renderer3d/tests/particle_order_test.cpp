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
// Independent exact four-corner observer. Rejected spheres/rectangles
// must share a lateral clip plane, not merely have an outside center.
static bool outside_corners(const r::ParticleSprite &p,const r::Matrix4 &vp,const r::Matrix4 &orientation){
    bool outside[4]{true,true,true,true};
    for(unsigned corner=0;corner<4;++corner){
        const double x=(corner&1?.5:-.5)*p.width,y=(corner&2?.5:-.5)*p.height;
        const double c=cos(double(p.rotation)),s=sin(double(p.rotation));
        const double a=c*x-s*y,b=s*x+c*y;
        double world[]{p.center.x,p.center.y,p.center.z,1};
        for(unsigned j=0;j<3;++j)world[j]+=orientation.values[j*4]*a+orientation.values[j*4+1]*b;
        double clip[4]{};
        for(unsigned j=0;j<4;++j)for(unsigned k=0;k<4;++k)clip[j]+=vp.values[k*4+j]*world[k];
        outside[0]&=clip[3]+clip[0]<0;outside[1]&=clip[3]-clip[0]<0;
        outside[2]&=clip[3]+clip[1]<0;outside[3]&=clip[3]-clip[1]<0;
    }
    return outside[0]||outside[1]||outside[2]||outside[3];
}
static void visibility_fixture(){
    const r::Matrix4 identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    r::detail::ParticleVisibility visibility{};
    check(r::detail::particle_visibility_create(&visibility,identity,identity),"identity visibility");
    auto p=sprite(0,0);p.center={20,0,0};p.width=p.height=1;
    check(!r::detail::particle_visible(visibility,p),"obvious outside");
    p.center={1.2f,0,0};p.width=1;
    check(r::detail::particle_visible(visibility,p),"outside center, visible extent");
    p.center={1,0,0};p.width=p.height=1e-8f;
    check(r::detail::particle_visible(visibility,p),"clip boundary retained");
    p.center={0,0,100};
    check(r::detail::particle_visible(visibility,p),"Z-only cull not applied");
    p.center={FLT_MAX,0,0};
    check(r::detail::particle_visible(visibility,p),"extreme arithmetic uncertainty retained");

    constexpr uint32_t n=100003;
    auto *input=static_cast<r::ParticleSprite *>(malloc(size_t(n)*sizeof(r::ParticleSprite)));
    auto *copy=static_cast<r::ParticleSprite *>(malloc(size_t(n)*sizeof(r::ParticleSprite)));
    auto *scratch=static_cast<r::ParticleSprite *>(malloc(size_t(n+2)*sizeof(r::ParticleSprite)));
    auto *expected=static_cast<Reference *>(malloc(size_t(n)*sizeof(Reference)));
    auto *keys=static_cast<uint64_t *>(malloc(size_t(n+2)*sizeof(uint64_t)));
    auto *indices=static_cast<uint32_t *>(malloc(size_t(2*n+2)*sizeof(uint32_t)));
    check(input&&copy&&scratch&&expected&&keys&&indices,"visibility fixture allocation");
    uint64_t rejected=0;
    for(unsigned mode=0;mode<3;++mode){
        r::View3D view{{3,4,10},{0,0,0},{.1f,1,0},.8f,1.4f,.1f,50};
        if(mode==1)view.orthographic_height=8;
        r::Matrix4 vp{},orientation{};
        if(mode==2){vp=orientation=identity;view.eye={};}
        else check(r::camera3d_matrix(&vp,view)&&r::view_look_at(&orientation,view.eye,view.target,view.up),"actual camera matrices");
        check(r::detail::particle_visibility_create(&visibility,vp,orientation),"visibility prepare");
        uint32_t seed=0x9b344ca1,retained=0;
        for(uint32_t i=0;i<n;++i){
            auto &s=input[i];s=sprite(i,float(int(random_value(seed)%21)-10));
            s.center.x=float(int(random_value(seed)%4001)-2000)*.01f;
            s.center.y=float(int(random_value(seed)%4001)-2000)*.01f;
            s.rotation=float(random_value(seed)%628)*.01f;
            s.width=.05f+float(random_value(seed)%100)*.01f;s.height=.05f+float(random_value(seed)%100)*.01f;
            if(i%13==0)s.color[3]=0;
            // Unique payload via a harmless finite color channel.
            s.color[0]=float(i);
            const bool keep=r::detail::particle_visible(visibility,s);
            if(!keep){check(outside_corners(s,vp,orientation),"no false lateral rejection");++rejected;}
            if(keep&&s.color[3]!=0){
                const auto c=s.center;
                const double depth=-(double(orientation.values[2])*(double(c.x)-view.eye.x)+
                    double(orientation.values[6])*(double(c.y)-view.eye.y)+double(orientation.values[10])*(double(c.z)-view.eye.z));
                expected[retained++]={depth,i};
            }
        }
        check(retained>0&&retained<n,"mixed visibility counts");
        qsort(expected,retained,sizeof(*expected),reference_compare);
        memcpy(copy,input,size_t(n)*sizeof(*input));
        const auto first=sprite(0,177),last=sprite(1,-177);
        scratch[0]=first;scratch[n+1]=last;keys[0]=keys[n+1]=UINT64_C(0x1234567887654321);
        indices[0]=0x12345678;indices[2*n+1]=0x87654321;
        for(unsigned encoding=0;encoding<2;++encoding){
            const bool binary64=encoding!=0;
            if(binary64&&!r::detail::native_binary64())continue;
            const r::ParticleSprite *out=nullptr;uint32_t count=0;
            check(r::detail::particle_prepare<true>(input,n,view.eye,orientation,&visibility,binary64,keys+1,
                 indices+1,scratch+1,&out,&count)&&count==retained&&out==scratch+1,"compact retained rows");
            for(uint32_t i=0;i<count;++i)check(!memcmp(out+i,copy+expected[i].slot,sizeof(*out)),"stable sparse original-index order");
            check(!memcmp(input,copy,size_t(n)*sizeof(*input)),"input unchanged");
            check(!memcmp(scratch,&first,sizeof(first))&&!memcmp(scratch+n+1,&last,sizeof(last))&&
                  keys[0]==UINT64_C(0x1234567887654321)&&keys[n+1]==keys[0]&&
                  indices[0]==0x12345678&&indices[2*n+1]==0x87654321,"scratch bounds");
        }
        input[n-1].color[3]=0;input[n-1].rotation=NAN;
        const r::ParticleSprite *out=copy;uint32_t count=123;
        check(!r::detail::particle_prepare<true>(input,n,view.eye,orientation,&visibility,false,keys+1,
              indices+1,scratch+1,&out,&count)&&out==copy&&count==123,"invalid invisible input not skipped");
    }
    check(r::detail::particle_visibility_create(&visibility,identity,identity),"direct ordered fixture");
    for(uint32_t i=0;i<3;++i){input[i]=sprite(0,float(i)*.1f);input[i].width=input[i].height=.1f;}
    const r::ParticleSprite *out=nullptr;uint32_t count=0;
    check(r::detail::particle_prepare<true>(input,3,{},identity,&visibility,false,keys+1,indices+1,scratch+1,&out,&count)&&
          count==3&&out==input,"visible ordered batch aliases original");
    input[1].color[3]=0;
    check(r::detail::particle_prepare<true>(input,3,{},identity,&visibility,false,keys+1,indices+1,scratch+1,&out,&count)&&
          count==2&&out==scratch+1&&!memcmp(out,input,sizeof(*out))&&!memcmp(out+1,input+2,sizeof(*out)),"ordered sparse gather");
    input[0].color[3]=input[2].color[3]=0;
    check(r::detail::particle_prepare<true>(input,3,{},identity,&visibility,false,keys+1,indices+1,scratch+1,&out,&count)&&
          !count,"zero retained rows");
    printf("Particle visibility: %llu independently verified lateral rejects, no false rejection, sparse stable sort PASS\n",
           (unsigned long long)rejected);
    free(indices);free(keys);free(expected);free(scratch);free(copy);free(input);
}
int main(){
    visibility_fixture();
    r::Matrix4 orientation{};const r::ParticleSprite *out{};
    check(r::detail::particle_order(nullptr,0,{},orientation,false,nullptr,nullptr,nullptr,&out)&&!out,"empty input");
    const uint32_t counts[]{1,2,7,31,255,256,257,1024,100003};uint64_t total{};
    for(uint32_t n:counts)for(unsigned mode=0;mode<6;++mode){
        run(n,mode,false);total+=n;
        if(r::detail::native_binary64()){run(n,mode,true);total+=n;}
    }
    printf("Particle order: %llu complete sprites, exact radix/comparison reference, direct upload and scratch guards PASS\n",(unsigned long long)total);
}
