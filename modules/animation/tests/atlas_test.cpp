#include "veingine/animation/atlas_player.hpp"
#include "veingine/animation/asset.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/query.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace an=veingine::animation;
namespace a=veingine::assets;
namespace e=veingine::ecs;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x);return 1;} }while(0)
constexpr size_t header=12,frame_bytes=20,clip_header=4,length=header+2*clip_header+4*frame_bytes;
static void fixture(uint8_t *p){
    memcpy(p,"VATL",4);a::write_u32_le(p+4,1);a::write_u32_le(p+8,2);
    p+=header;a::write_u32_le(p,3);p+=clip_header;
    const float durations[]{.125f,.375f,.5f,.25f};
    const an::AtlasRect rects[]{{0,0,.25f,1},{.25f,0,.5f,1},{.5f,0,.75f,1},{.75f,0,1,1}};
    for(uint32_t i=0;i<4;++i){
        if(i==3){a::write_u32_le(p,1);p+=clip_header;}
        const float fields[]{durations[i],rects[i].u0,rects[i].v0,rects[i].u1,rects[i].v1};
        for(float f:fields){a::write_f32_le(p,f);p+=4;}
    }
}
static bool wait(a::AssetServer *s){
    for(unsigned i=0;i<2000&&a::asset_stats(s).pending;++i){a::asset_pump(s,8);if(a::asset_stats(s).pending)usleep(1000);}
    return !a::asset_stats(s).pending;
}
static bool rejected(a::AssetServer *s,a::AssetTypeId t,const uint8_t *p,size_t n){
    a::AssetHandle h{};a::AssetInfo info{};
    return a::asset_request_memory(s,t,"invalid",0,p,n,&h)==a::ASSET_OK&&wait(s)&&
        a::asset_info(s,h,&info)==a::ASSET_OK&&info.state==a::ASSET_FAILED&&info.error.status==a::ASSET_DECODE&&
        !a::asset_get(s,h,t)&&a::asset_release(s,h)==a::ASSET_OK;
}
static double now(){
    timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);return double(t.tv_sec)+double(t.tv_nsec)*1e-9;
}
// Independent pre-refactor rig time normalization. Compare bit exact time and
// discrete/interpolated frame results at boundaries, huge finite and signed deltas.
static double old_normalize(double duration,double time,bool loop){
    if(loop){time=fmod(time,duration);if(time<0)time+=duration;if(time>=duration)time=0;}
    else{if(time<0)time=0;if(time>duration)time=duration;}
    return time;
}
static bool rig_differential(){
    uint64_t rng=0x5ca19d7a37ebc413ull;
    for(uint32_t i=0;i<100000;++i){
        rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;
        const uint32_t count=i%4096+1;
        const float rate=ldexpf(float((rng&1023)+1),int((rng>>20)%230)-120);
        const bool loop=(i&1)!=0;
        const double duration=double(loop?count:count-1)/rate;
        const double time=ldexp(double(int32_t(rng)),int((rng>>32)%1800)-900);
        rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;
        const double delta=ldexp(double(int32_t(rng)),int((rng>>32)%1800)-900);
        const double expected=old_normalize(duration,old_normalize(duration,time,loop)+(loop?fmod(delta,duration):delta),loop);
        const an::Clip clip{count,rate,nullptr};double actual{};an::Sample result{},reference{};
        if(!an::clip_advance(clip,time,delta,loop,&actual,&result)||memcmp(&actual,&expected,sizeof(actual))||
           !an::clip_sample(clip,expected,loop,&reference)||result.frame0!=reference.frame0||
           result.frame1!=reference.frame1||result.fraction!=reference.fraction)return false;
    }
    return true;
}
static bool read_atlas(a::AssetServer *server){
    if(!server)return false;
    a::AssetTypeId type{};a::AssetHandle handle{};
    bool good=a::asset_register(server,an::atlas_asset_loader(),&type)==a::ASSET_OK&&
              a::asset_request(server,type,"walk.vatl",0,&handle)==a::ASSET_OK&&wait(server);
    an::AtlasPlayer player{};player.atlas=handle;player.time=.125;
    an::AtlasRect rect{};
    good=good&&an::atlas_player_update(&player,server,type,0)&&
         an::atlas_player_rect(player,server,type,&rect)&&rect.u0==.25f&&rect.u1==.5f;
    if(handle.generation)good=a::asset_release(server,handle)==a::ASSET_OK&&good;
    good=!a::asset_stats(server).payload_bytes&&good;
    a::asset_server_destroy(server);return good;
}
static bool disk_and_pack(const uint8_t *bytes){
    char root[]="/tmp/vatl-test-XXXXXX";
    if(!mkdtemp(root))return false;
    char path[128]{},pack[128]{};
    snprintf(path,sizeof(path),"%s/walk.vatl",root);snprintf(pack,sizeof(pack),"%s/clip.vngpck",root);
    FILE *f=fopen(path,"wb");bool good=false;
    if(f){
        const bool written=fwrite(bytes,1,length,f)==length;
        if(!fclose(f)&&written){
            const a::AssetConfig config{root,4,1,2,1,128,4096,32768,256};
            const a::PackLimits limits{4,4096,128,4096,65536};const char *keys[]{"walk.vatl"};
            good=read_atlas(a::asset_server_create(config))&&
                 a::asset_pack_write(root,pack,keys,1,limits).status==a::ASSET_OK;
            if(good&&unlink(path)==0){
                auto packed_config=config;packed_config.root=nullptr;
                good=read_atlas(a::asset_server_create_packed(packed_config,pack,limits));
            }else good=false;
        }
    }
    unlink(path);unlink(pack);rmdir(root);return good;
}
int main(int argc,char **argv){
    CHECK(rig_differential());
    uint8_t bytes[length]{},bad[length+1]{};
    fixture(bytes);
    CHECK(disk_and_pack(bytes));
    auto *server=a::asset_server_create({nullptr,8,2,8,1,128,4096,32768,256});
    auto *foreign=a::asset_server_create({nullptr,8,2,8,1,128,4096,32768,256});
    a::AssetTypeId type{},wrong{},foreign_type{};
    CHECK(server&&foreign&&a::asset_register(server,an::atlas_asset_loader(),&type)==a::ASSET_OK&&
          a::asset_register(server,an::rig_asset_loader(),&wrong)==a::ASSET_OK&&
          a::asset_register(foreign,an::atlas_asset_loader(),&foreign_type)==a::ASSET_OK);
    a::AssetHandle handle{},foreign_handle{};
    CHECK(a::asset_request_memory(server,type,"atlas",0,bytes,length,&handle)==a::ASSET_OK&&wait(server)&&
          a::asset_request_memory(foreign,foreign_type,"atlas",0,bytes,length,&foreign_handle)==a::ASSET_OK&&wait(foreign));
    const auto *data=static_cast<const an::AtlasData *>(a::asset_get(server,handle,type));
    CHECK(data&&data->clip_count==2&&data->clips[0].frame_count==3&&
          data->clips[0].frames[0].end_seconds==.125&&data->clips[0].frames[1].end_seconds==.5&&
          data->clips[0].frames[2].end_seconds==1&&data->clips[1].frames[0].end_seconds==.25);
    uint32_t f=UINT32_MAX;double t{};
    const auto &clip=data->clips[0];
    CHECK(an::atlas_clip_sample(clip,0,true,&f)&&f==0);
    CHECK(an::atlas_clip_sample(clip,nextafter(.125,0),true,&f)&&f==0);
    CHECK(an::atlas_clip_sample(clip,.125,true,&f)&&f==1);
    CHECK(an::atlas_clip_sample(clip,.5,true,&f)&&f==2);
    CHECK(an::atlas_clip_sample(clip,1,true,&f)&&f==0);
    CHECK(an::atlas_clip_sample(clip,1,false,&f)&&f==2);
    CHECK(an::atlas_clip_sample(clip,-.125,true,&f)&&f==2);
    CHECK(an::atlas_clip_sample(clip,-.125,false,&f)&&f==0);
    CHECK(an::atlas_clip_sample(data->clips[1],1e30,true,&f)&&f==0);
    CHECK(an::atlas_clip_advance(clip,.125,DBL_MAX,true,&t,&f)&&t==.125&&f==1);
    CHECK(an::atlas_clip_advance(clip,.125,-DBL_MAX,true,&t,&f)&&t==.125&&f==1);
    CHECK(an::atlas_clip_advance(clip,.5,DBL_MAX,false,&t,&f)&&t==1&&f==2);
    CHECK(!an::atlas_clip_advance(clip,.5,NAN,true,&t,&f)&&t==1&&f==2);
    // Independent linear reference at exactly representable intervals.
    for(int i=-65536;i<=65536;++i){
        const double time=double(i)/1024;
        const double phase=time-floor(time);
        const uint32_t expected=phase<.125?0:phase<.5?1:2;
        CHECK(an::atlas_clip_sample(clip,time,true,&f)&&f==expected);
    }
    // Actual many-frame asset with variable intervals, independent linear
    // reference, including every exact cumulative boundary and just-before.
    constexpr uint32_t many_count=127;
    uint8_t many[header+clip_header+many_count*frame_bytes]{};
    memcpy(many,"VATL",4);a::write_u32_le(many+4,1);a::write_u32_le(many+8,1);
    a::write_u32_le(many+12,many_count);
    double ends[many_count]{},sum=0;
    for(uint32_t i=0;i<many_count;++i){
        const float duration=float((i%7)+1)/128;
        const float fields[]{duration,0,0,1,1};
        for(uint32_t j=0;j<5;++j)a::write_f32_le(many+16+i*20+j*4,fields[j]);
        sum+=duration;ends[i]=sum;
    }
    a::AssetHandle many_handle{};
    CHECK(a::asset_request_memory(server,type,"many",0,many,sizeof(many),&many_handle)==a::ASSET_OK&&wait(server));
    const auto *many_data=static_cast<const an::AtlasData *>(a::asset_get(server,many_handle,type));
    CHECK(many_data&&many_data->clip_count==1&&many_data->clips[0].frame_count==many_count);
    for(uint32_t i=0;i<many_count;++i){
        const auto &c=many_data->clips[0];
        CHECK(an::atlas_clip_sample(c,nextafter(ends[i],0),true,&f)&&f==i&&
              an::atlas_clip_sample(c,ends[i],true,&f)&&f==(i+1)%many_count);
    }
    for(uint32_t i=0;i<20000;++i){
        const double time=double(i)*sum/20000;
        uint32_t expected=0;while(expected+1<many_count&&time>=ends[expected])++expected;
        CHECK(an::atlas_clip_sample(many_data->clips[0],time,true,&f)&&f==expected);
    }
    CHECK(a::asset_release(server,many_handle)==a::ASSET_OK);
    for(size_t n=1;n<length;++n)CHECK(rejected(server,type,bytes,n));
    memcpy(bad,bytes,length);CHECK(rejected(server,type,bad,length+1));
    struct Mutation{size_t offset;uint32_t bits;};
    const Mutation invalid[]{{0,0},{4,2},{8,UINT32_MAX},{12,0},{12,UINT32_MAX}};
    for(auto m:invalid){memcpy(bad,bytes,length);a::write_u32_le(bad+m.offset,m.bits);CHECK(rejected(server,type,bad,length));}
    const float invalid_duration[]{0,-1,NAN,INFINITY};
    for(float d:invalid_duration){memcpy(bad,bytes,length);a::write_f32_le(bad+16,d);CHECK(rejected(server,type,bad,length));}
    memcpy(bad,bytes,length);a::write_f32_le(bad+16,FLT_MAX); // next duration no longer advances double
    CHECK(rejected(server,type,bad,length));
    const float invalid_uv[]{NAN,INFINITY,-.1f,1};
    for(float u:invalid_uv){memcpy(bad,bytes,length);a::write_f32_le(bad+20,u);CHECK(rejected(server,type,bad,length));}
    const uint32_t count=argc>1&&strcmp(argv[1],"--scale")==0?100000:8;
    auto *world=e::ecs_create({count,4,8});e::EcsComponent id{},tag{};
    CHECK(world&&an::atlas_register(world,&id)==e::ECS_OK&&e::ecs_register(world,{0,1,e::ECS_ARCHETYPE},&tag)==e::ECS_OK);
    an::AtlasPlayer base{};base.atlas=handle;
    const void *values[]{&base};
    auto *entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    CHECK(entities&&e::ecs_spawn_many_values(world,{&id,1},values,count,entities)==e::ECS_OK);
    for(uint32_t i=0;i<count;++i){
        auto *p=static_cast<an::AtlasPlayer *>(e::ecs_get(world,entities[i],id));
        CHECK(p);p->time=double(i%1024)/1024;p->rate=(i%2)?-1:1;
    }
    CHECK(e::ecs_add(world,entities[0],tag,nullptr)==e::ECS_OK);
    CHECK(an::atlas_update(world,id,server,type,.125));
    auto *first=static_cast<an::AtlasPlayer *>(e::ecs_get(world,entities[0],id));
    auto *second=static_cast<an::AtlasPlayer *>(e::ecs_get(world,entities[1],id));
    CHECK(first&&second&&first->time==.125&&first->frame==1&&second->time==.8759765625&&second->frame==2);
    an::AtlasRect rect{};
    CHECK(an::atlas_player_rect(*first,server,type,&rect)&&rect.u0==.25f);
    CHECK(!an::atlas_update(world,id,server,wrong,.125)&&first->time==.125);
    CHECK(!an::atlas_update(world,id,server,type,-1)&&first->time==.125);
    first->playing=false;second->loop=false;second->time=0;
    CHECK(an::atlas_update(world,id,server,type,.125)&&first->time==.125&&second->time==0&&second->frame==0);
    first->atlas=foreign_handle;
    CHECK(an::atlas_update(world,id,server,type,0)&&!first->revision&&!an::atlas_player_rect(*first,server,type,&rect));
    first->atlas=handle;first->clip=1;first->time=.1875;
    CHECK(an::atlas_update(world,id,server,type,0)&&first->frame==0&&an::atlas_player_rect(*first,server,type,&rect)&&rect.u0==.75f);
    const auto revision=first->revision;
    // Alternating real resident, foreign and stale handles within one read
    // phase, including cache recovery to the first handle.
    a::AssetHandle other{};
    memcpy(bad,bytes,length);a::write_f32_le(bad+16+4,.125f);
    CHECK(a::asset_request_memory(server,type,"other",0,bad,length,&other)==a::ASSET_OK&&wait(server));
    an::AtlasPlayer independent{};independent.atlas=other;
    CHECK(an::atlas_player_update(&independent,server,type,0));
    // Real mixed atlas players in dense ECS columns (including a different
    // archetype and a foreign owner). Compare every updated row against the
    // independent direct native player sampler.
    for(uint32_t i=2;i<count;++i){
        auto *p=static_cast<an::AtlasPlayer *>(e::ecs_get(world,entities[i],id));
        CHECK(p);*p=base;p->atlas=i%3==0?other:i%3==1?handle:foreign_handle;
        p->time=double(i%1024)/1024;p->rate=i%2?-1:1;
    }
    CHECK(an::atlas_update(world,id,server,type,.0625));
    for(uint32_t i=2;i<count;++i){
        auto *p=static_cast<an::AtlasPlayer *>(e::ecs_get(world,entities[i],id));
        auto expected=base;expected.atlas=i%3==0?other:i%3==1?handle:foreign_handle;
        expected.time=double(i%1024)/1024;expected.rate=i%2?-1:1;
        CHECK(an::atlas_player_update(&expected,server,type,.0625)==(p->revision!=0)&&
              p->revision==expected.revision&&p->frame==expected.frame&&p->time==expected.time);
        *p=base;
    }

    an::AtlasReadPass read{};
    auto foreign_player=*first;foreign_player.atlas=foreign_handle;
    CHECK(an::atlas_read_begin(&read,server,type)&&an::atlas_read_rect(&read,*first,&rect)&&rect.u0==.75f&&
          an::atlas_read_rect(&read,independent,&rect)&&rect.u0==.125f&&
          !an::atlas_read_rect(&read,foreign_player,&rect)&&rect.u0==.125f&&
          an::atlas_read_rect(&read,*first,&rect)&&rect.u0==.75f&&read.lookups==4);
    CHECK(a::asset_release(server,other)==a::ASSET_OK&&
          !an::atlas_read_rect(&read,independent,&rect)&&an::atlas_read_rect(&read,*first,&rect)&&read.lookups==6);
    CHECK(!an::atlas_read_begin(&read,server,wrong)&&!an::atlas_read_rect(&read,*first,&rect));
    an::AtlasPlayer malformed=*first;malformed.time=NAN;
    CHECK(!an::atlas_player_update(&malformed,server,type,0)&&!malformed.revision);
    malformed=*first;malformed.clip=UINT32_MAX;
    CHECK(!an::atlas_player_update(&malformed,server,type,0)&&!malformed.revision);
    malformed=*first;malformed.playing=true;malformed.rate=FLT_MAX;
    CHECK(!an::atlas_player_update(&malformed,server,type,DBL_MAX)&&!malformed.revision);

    CHECK(an::atlas_read_begin(&read,server,type)&&an::atlas_read_rect(&read,*first,&rect)&&read.lookups==1);
    CHECK(a::asset_reload_memory(server,handle,bad,3)==a::ASSET_OK&&wait(server)&&
          an::atlas_read_rect(&read,*first,&rect)&&first->revision==revision&&read.lookups==1);
    memcpy(bad,bytes,length);a::write_f32_le(bad+header+clip_header+4,.125f);
    CHECK(a::asset_reload_memory(server,handle,bad,length)==a::ASSET_OK&&wait(server)&&
          !an::atlas_read_rect(&read,*first,&rect)&&read.lookups==2&&an::atlas_update(world,id,server,type,0)&&
          first->revision!=revision&&an::atlas_read_rect(&read,*first,&rect)&&read.lookups==2);
    const size_t memory=e::ecs_stats(world).allocated_bytes,payload=a::asset_stats(server).payload_bytes;
    constexpr uint32_t runs=40;double samples[runs]{};
    for(uint32_t run=0;run<runs;++run){
        const double start=now();CHECK(an::atlas_update(world,id,server,type,.0625));samples[run]=(now()-start)*1000;
    }
    for(uint32_t i=1;i<runs;++i){double value=samples[i];uint32_t j=i;while(j&&samples[j-1]>value){samples[j]=samples[j-1];--j;}samples[j]=value;}
    CHECK(e::ecs_stats(world).allocated_bytes==memory&&a::asset_stats(server).payload_bytes==payload);
    printf("Atlas ECS %u players, sizeof=%zu, allocated=%zu payload=%zu p50=%.3fms p95=%.3fms\n",
           count,sizeof(an::AtlasPlayer),memory,payload,samples[runs/2],samples[runs*95/100-1]);
    memcpy(bad,bytes,length);a::write_u32_le(bad+8,1);
    CHECK(a::asset_reload_memory(server,handle,bad,header+clip_header+3*frame_bytes)==a::ASSET_OK&&wait(server)&&
          !an::atlas_player_rect(*first,server,type,&rect)&&an::atlas_update(world,id,server,type,0)&&
          !first->revision&&second->revision);
    CHECK(a::asset_release(server,handle)==a::ASSET_OK&&an::atlas_update(world,id,server,type,0)&&!first->revision&&!second->revision);
    a::AssetHandle renewed{};
    CHECK(a::asset_request_memory(server,type,"atlas",0,bytes,length,&renewed)==a::ASSET_OK&&wait(server)&&
          an::atlas_update(world,id,server,type,0)&&!first->revision);
    CHECK(a::asset_release(server,renewed)==a::ASSET_OK&&a::asset_release(foreign,foreign_handle)==a::ASSET_OK);
    CHECK(!a::asset_stats(server).payload_bytes);
    auto *limited=a::asset_server_create({nullptr,2,1,1,1,128,4096,128,128});
    a::AssetTypeId limited_type{};a::AssetHandle limited_handle{};a::AssetInfo limited_info{};
    CHECK(limited);
    CHECK(a::asset_register(limited,an::atlas_asset_loader(),&limited_type)==a::ASSET_OK);
    CHECK(a::asset_request_memory(limited,limited_type,"too-large",0,bytes,length,&limited_handle)==a::ASSET_OK);
    CHECK(wait(limited));
    CHECK(a::asset_info(limited,limited_handle,&limited_info)==a::ASSET_OK);
    CHECK(limited_info.state==a::ASSET_FAILED&&!a::asset_get(limited,limited_handle,limited_type));
    CHECK(limited_info.error.status==a::ASSET_LIMIT&&a::asset_stats(limited).payload_bytes==sizeof("too-large"));
    CHECK(a::asset_release(limited,limited_handle)==a::ASSET_OK&&!a::asset_stats(limited).payload_bytes);
    a::asset_server_destroy(limited);

    free(entities);e::ecs_destroy(world);a::asset_server_destroy(server);a::asset_server_destroy(foreign);
    puts("VATL exact decoder, sampling, ECS, pause/reverse/seek and revision/generation tests PASS");
}
