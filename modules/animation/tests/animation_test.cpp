#include "veingine/animation/asset.hpp"
#include "veingine/animation/player.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace an = veingine::animation;
namespace a = veingine::assets;
namespace e = veingine::ecs;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
constexpr unsigned joints = 2, clips = 2, frames = 3;
constexpr size_t matrix_bytes = 12 * sizeof(float), joint_bytes = sizeof(uint32_t) + matrix_bytes;
constexpr size_t header = 2 * sizeof(uint32_t), clip_header = 2 * sizeof(uint32_t);
constexpr size_t clip_offset = header + joints * joint_bytes;
constexpr size_t payload_size = clip_offset + clips * clip_header + (frames+1)*joints*matrix_bytes;
static void matrix(uint8_t *&p, float translation) {
    const float values[]{1,0,0,translation,0,1,0,0,0,0,1,0};
    for (float v : values) {
        a::write_f32_le(p,v);
        p += sizeof(float);
    }
}
static void make_bytes(uint8_t *p) {
    a::write_u32_le(p,joints);
    a::write_u32_le(p+sizeof(uint32_t),clips);
    p += header;
    a::write_u32_le(p,an::root_joint);
    p += sizeof(uint32_t);
    matrix(p,0);
    a::write_u32_le(p,0);
    p += sizeof(uint32_t);
    matrix(p,-1);
    a::write_u32_le(p,frames);
    a::write_f32_le(p+sizeof(uint32_t),2);
    p += clip_header;
    for (unsigned f=0;f<frames;++f)
        for (unsigned j=0;j<joints;++j) matrix(p,float(f*joints+j));
    a::write_u32_le(p,1);
    a::write_f32_le(p+sizeof(uint32_t),1);
    p += clip_header;
    for (unsigned j=0;j<joints;++j) matrix(p,0);
}
static bool wait(a::AssetServer *s) {
    for (unsigned i=0;i<2000 && a::asset_stats(s).pending;++i) {
        a::asset_pump(s,8);
        if (a::asset_stats(s).pending) usleep(1000);
    }
    return !a::asset_stats(s).pending;
}
static bool rejected(a::AssetServer *s,a::AssetTypeId t,const uint8_t *p,size_t n) {
    a::AssetHandle h{};
    if (a::asset_request_memory(s,t,"bad",0,p,n,&h)!=a::ASSET_OK || !wait(s)) return false;
    a::AssetInfo info{};
    const bool bad=a::asset_info(s,h,&info)==a::ASSET_OK && info.state==a::ASSET_FAILED &&
                   info.error.status==a::ASSET_DECODE && !a::asset_get(s,h,t);
    return a::asset_release(s,h)==a::ASSET_OK && bad;
}
int main() {
    uint8_t bytes[payload_size]{}, bad[payload_size+1]{};
    make_bytes(bytes);
    auto *server=a::asset_server_create({nullptr,8,2,8,1,128,4096,32768,256});
    CHECK(server);
    a::AssetTypeId type{};
    CHECK(a::asset_register(server,an::rig_asset_loader(),&type)==a::ASSET_OK &&
          a::asset_type_matches(server,type,an::rig_asset_type_tag()));
    a::AssetHandle handle{};
    CHECK(a::asset_request_memory(server,type,"rig",0,bytes,sizeof(bytes),&handle)==a::ASSET_OK && wait(server));
    const auto *rig=static_cast<const an::RigData *>(a::asset_get(server,handle,type));
    CHECK(rig && rig->joint_count==joints && rig->clip_count==clips && rig->joints[1].parent==0 &&
          rig->joints[1].inverse_bind.values[3]==-1);
    an::Sample sample{};
    CHECK(an::clip_sample(rig->clips[0],1.25,true,&sample) && sample.frame0==2 && sample.frame1==0 &&
          sample.fraction==.5f);
    CHECK(an::clip_sample(rig->clips[0],-.25,true,&sample) && sample.frame0==2 && sample.frame1==0);
    CHECK(an::clip_sample(rig->clips[0],20,false,&sample) && sample.frame0==2 && sample.frame1==2 &&
          sample.fraction==0);
    CHECK(an::clip_sample(rig->clips[0],-2,false,&sample) && sample.frame0==0 && sample.fraction==0);
    CHECK(an::clip_sample(rig->clips[1],.8,true,&sample) && sample.frame0==0 && sample.frame1==0 &&
          sample.fraction==0);
    CHECK(!an::clip_sample(rig->clips[0],NAN,true,&sample));
    CHECK(an::clip_sample(rig->clips[0],.25,true,&sample) && sample.frame0==0 && sample.frame1==1 &&
          sample.fraction==.5f);
    an::PaletteView view{};
    CHECK(an::rig_palette(*rig,0,sample,&view) && view.joint_count==2 && view.first[1].values[3]==1 &&
          view.second[1].values[3]==3 && view.fraction==.5f);
    CHECK(!an::rig_palette(*rig,0,{3,0,0},&view));
    CHECK(!an::rig_palette(*rig,2,sample,&view));
    CHECK(!an::rig_palette(*rig,0,{0,1,NAN},&view));
    CHECK(an::rig_palette_absolute(*rig,2,3,.25f,&view)&&view.first==rig->clips[0].frames+4&&
          view.second==rig->clips[1].frames&&view.fraction==.25f&&view.joint_count==2);
    const auto previous_view=view;
    CHECK(!an::rig_palette_absolute(*rig,4,0,.5f,&view)&&view.first==previous_view.first);
    CHECK(!an::rig_palette_absolute(*rig,0,1,NAN,&view));

    CHECK(rejected(server,type,bytes,sizeof(bytes)-1));
    memcpy(bad,bytes,sizeof(bytes));
    CHECK(rejected(server,type,bad,sizeof(bad)));
    a::write_u32_le(bad,UINT32_MAX);
    CHECK(rejected(server,type,bad,sizeof(bytes)));
    memcpy(bad,bytes,sizeof(bytes));
    a::write_u32_le(bad+header,1); // forward parent/cycle
    CHECK(rejected(server,type,bad,sizeof(bytes)));
    memcpy(bad,bytes,sizeof(bytes));
    a::write_f32_le(bad+header+sizeof(uint32_t),0); // singular inverse bind
    CHECK(rejected(server,type,bad,sizeof(bytes)));
    memcpy(bad,bytes,sizeof(bytes));
    a::write_f32_le(bad+clip_offset+sizeof(uint32_t),0);
    CHECK(rejected(server,type,bad,sizeof(bytes)));
    memcpy(bad,bytes,sizeof(bytes));
    a::write_u32_le(bad+clip_offset,UINT32_MAX);
    CHECK(rejected(server,type,bad,sizeof(bytes)));
    memcpy(bad,bytes,sizeof(bytes));
    a::write_f32_le(bad+clip_offset+clip_header,NAN);
    CHECK(rejected(server,type,bad,sizeof(bytes)));
    memcpy(bad,bytes,sizeof(bytes));
    a::write_f32_le(bad+header+sizeof(uint32_t),INFINITY);
    CHECK(rejected(server,type,bad,sizeof(bytes)));

    auto *world=e::ecs_create({32,2,4});
    e::EcsComponent component{};
    CHECK(world && an::animation_register(world,&component)==e::ECS_OK);
    e::EcsEntity first{}, second{};
    CHECK(e::ecs_spawn(world,{},&first)==e::ECS_OK && e::ecs_spawn(world,{},&second)==e::ECS_OK);
    an::AnimationPlayer player{};
    player.rig=handle;
    CHECK(e::ecs_add(world,first,component,&player)==e::ECS_OK);
    player.rate=-1;
    player.time=.5;
    CHECK(e::ecs_add(world,second,component,&player)==e::ECS_OK);
    CHECK(an::animation_update(world,component,server,type,.25));
    auto *p1=static_cast<an::AnimationPlayer *>(e::ecs_get(world,first,component));
    auto *p2=static_cast<an::AnimationPlayer *>(e::ecs_get(world,second,component));
    CHECK(p1 && p2 && p1->ready && p2->ready && p1->time==.25 && p2->time==.25);
    an::PaletteView v1{},v2{};
    CHECK(an::animation_player_palette(*p1,server,type,&v1) &&
          an::animation_player_palette(*p2,server,type,&v2) && v1.first==v2.first && v1.second==v2.second);
    p2->playing=false;
    CHECK(an::animation_update(world,component,server,type,.25) && p1->time==.5 && p2->time==.25);
    CHECK(!an::animation_update(world,component,server,type,NAN));
    // Actual resident handles, shared pass and exact revision checking.
    an::RigReadPass pass{};
    CHECK(an::animation_read_begin(&pass,server,type)&&an::animation_read_update(&pass,p1,0)&&
          an::animation_read_rig(&pass,*p1)==a::asset_get(server,handle,type)&&an::animation_read_update(&pass,p2,0)&&
          an::animation_read_rig(&pass,*p2)==a::asset_get(server,handle,type)&&pass.lookups==1);
    a::AssetHandle other{},wrong{};
    a::AssetTypeId raw{};
    CHECK(a::asset_register(server,a::raw_bytes_asset_loader(),&raw)==a::ASSET_OK&&
          a::asset_request_memory(server,type,"other",0,bytes,sizeof(bytes),&other)==a::ASSET_OK&&
          a::asset_request_memory(server,raw,"wrong",0,bytes,sizeof(bytes),&wrong)==a::ASSET_OK);
    an::AnimationPlayer pending{};pending.rig=other;
    a::ReadyReadWorkingSet<an::RigData> work{};
    a::ReadyReadEntry<an::RigData> working[8];
    CHECK(!a::asset_read_begin(&work,server,type,an::rig_asset_type_tag(),working,3)&&
          !a::asset_read_ready(work,handle)&&a::asset_read_begin(&work,server,type,an::rig_asset_type_tag(),working,8));
    // A cached pending miss remains a miss across other reads, but a
    // publication must invalidate the non-last entry before it is reused.
    CHECK(!a::asset_read_ready(work,other)&&a::asset_read_ready(work,handle)&&
          !a::asset_read_ready(work,other)&&work.lookups==2);
    CHECK(!an::animation_read_update(&pass,&pending,0)&&!pending.ready&&!an::animation_read_rig(&pass,pending));
    const auto missed=pass.lookups;
    CHECK(wait(server)&&an::animation_read_update(&pass,&pending,0)&&
          an::animation_read_rig(&pass,pending)&&pass.lookups==missed+1);
    CHECK(a::asset_read_ready(work,other)==a::asset_get(server,other,type)&&
          a::asset_read_ready(work,handle)==a::asset_get(server,handle,type)&&work.lookups==4);
    for(uint32_t n=0;n<64;++n){
        CHECK(a::asset_read_ready(work,other)==a::asset_get(server,other,type)&&
              a::asset_read_ready(work,handle)==a::asset_get(server,handle,type));
    }
    CHECK(work.lookups==4);

    auto *foreign_server=a::asset_server_create({nullptr,8,2,8,1,128,4096,32768,256});
    a::AssetTypeId foreign_type{};a::AssetHandle foreign{};
    CHECK(foreign_server&&a::asset_register(foreign_server,an::rig_asset_loader(),&foreign_type)==a::ASSET_OK&&
          a::asset_request_memory(foreign_server,foreign_type,"rig",0,bytes,sizeof(bytes),&foreign)==a::ASSET_OK&&wait(foreign_server));
    // A one-entry cache forces collisions. The foreign handle can have the
    // same numeric slot/generation; it must never return the resident rig.
    CHECK(a::asset_read_begin(&work,server,type,an::rig_asset_type_tag(),working,1)&&a::asset_read_ready(work,handle)&&
          !a::asset_read_ready(work,foreign)&&a::asset_read_ready(work,handle)&&
          !a::asset_read_ready(work,wrong));
    CHECK(a::asset_read_begin(&work,server,type,an::rig_asset_type_tag(),working,8)&&a::asset_read_ready(work,handle)&&
          a::asset_read_ready(work,other));
    uint64_t native_revision=UINT64_MAX; a::AssetInfo current{};
    CHECK(a::asset_info(server,handle,&current)==a::ASSET_OK&&
          a::asset_get_ready(server,handle,type,an::rig_asset_type_tag(),&native_revision)==a::asset_get(server,handle,type)&&native_revision==current.revision);
    CHECK(a::asset_get_ready(server,handle,{},an::rig_asset_type_tag())==a::asset_get(server,handle,type));
    native_revision=UINT64_MAX;
    CHECK(!a::asset_get_ready(server,wrong,type,an::rig_asset_type_tag(),&native_revision)&&
          !a::asset_get_ready(server,handle,raw,an::rig_asset_type_tag(),&native_revision)&&
          !a::asset_get_ready(server,foreign,{},an::rig_asset_type_tag(),&native_revision)&&native_revision==UINT64_MAX);
    CHECK(!an::animation_read_begin(&pass,server,raw)&&!an::animation_read_rig(&pass,*p1)&&
          !an::animation_read_begin(&pass,server,foreign_type)&&an::animation_read_begin(&pass,server,type));
    // A deterministic mixed group compares actual cached/uncached samples.
    // Owners/generations/types differ; failed lookups may never alias a hit.
    const a::AssetHandle mix[]{handle,other,wrong,foreign};
    uint32_t rng=0x9e3779b9u;
    for(uint32_t n=0;n<512;++n){
        rng=rng*1664525u+1013904223u;
        an::AnimationPlayer cached{},plain{};cached.rig=mix[(rng>>16)%4];
        cached.clip=(rng>>8)&1;cached.time=double(rng&255)/128;cached.rate=n&1?1.f:-1.f;
        plain=cached;
        const bool ok=an::animation_player_update(&plain,server,type,.125);
        CHECK(an::animation_read_update(&pass,&cached,.125)==ok&&cached.ready==plain.ready&&
              cached.revision==plain.revision&&cached.time==plain.time&&
              cached.sample.frame0==plain.sample.frame0&&cached.sample.frame1==plain.sample.frame1&&
              cached.sample.fraction==plain.sample.fraction);
        const uint32_t lookups=pass.lookups;
        if(ok)CHECK(an::animation_read_rig(&pass,cached)==an::animation_player_rig(plain,server,type)&&pass.lookups==lookups);
    }
    CHECK(an::animation_read_update(&pass,p1,0)&&an::animation_read_rig(&pass,*p1)==a::asset_get(server,handle,type));
    uint32_t lookups=pass.lookups;
    const auto work_before=work.lookups;
    const auto work_revision=work.revision;
    CHECK(a::asset_reload_memory(server,handle,bytes,3)==a::ASSET_OK&&wait(server)&&
          an::animation_read_rig(&pass,*p1)==a::asset_get(server,handle,type)&&pass.lookups==lookups);
    CHECK(a::asset_read_ready(work,handle)==a::asset_get(server,handle,type)&&
          a::asset_read_ready(work,other)&&work.revision==work_revision&&work.lookups==work_before);

    CHECK(a::asset_reload_memory(server,handle,bytes,sizeof(bytes))==a::ASSET_OK&&wait(server));
    CHECK(a::asset_read_ready(work,handle)&&work.revision!=p1->revision&&work.lookups==work_before+1&&
          a::asset_read_ready(work,other)&&work.lookups==work_before+2);

    CHECK(!an::animation_read_rig(&pass,*p1)&&pass.lookups==lookups+1&&
          !an::animation_player_palette(*p1,server,type,&v1)); // stale exact CPU revision
    CHECK(an::animation_read_update(&pass,p1,0)&&an::animation_read_rig(&pass,*p1)&&pass.lookups==lookups+1&&
          an::animation_update(world,component,server,type,0)&&an::animation_player_palette(*p1,server,type,&v1));
    lookups=pass.lookups;
    CHECK(a::asset_release(server,handle)==a::ASSET_OK&&!an::animation_read_rig(&pass,*p1)&&pass.lookups==lookups+1);
    CHECK(!a::asset_read_ready(work,handle)&&!work.revision&&a::asset_read_ready(work,other));

    // Reuse the slot under a new generation (the same numeric key remains distinct).
    a::AssetHandle renewed{};
    CHECK(a::asset_request_memory(server,type,"rig",0,bytes,sizeof(bytes),&renewed)==a::ASSET_OK&&wait(server)&&
          renewed.slot==handle.slot&&renewed.generation!=handle.generation);
    auto renewed_player=*p1;renewed_player.rig=renewed;
    CHECK(a::asset_read_ready(work,renewed)==a::asset_get(server,renewed,type)&&
          !a::asset_read_ready(work,handle)&&!work.revision&&
          a::asset_read_ready(work,renewed)==a::asset_get(server,renewed,type));
    CHECK(!a::asset_read_begin(&work,server,raw,an::rig_asset_type_tag(),working,8)&&
          !a::asset_read_ready(work,renewed)&&
          a::asset_read_begin(&work,server,type,an::rig_asset_type_tag(),working,8)&&
          !a::asset_read_ready(work,handle)&&a::asset_read_ready(work,renewed));

    CHECK(an::animation_read_update(&pass,&renewed_player,0)&&an::animation_read_rig(&pass,renewed_player)&&
          !an::animation_read_rig(&pass,*p1)&&a::asset_release(server,renewed)==a::ASSET_OK);
    CHECK(an::animation_update(world,component,server,type,.1) && !p1->ready && !p2->ready);
    CHECK(!an::animation_player_palette(*p1,server,type,&v1));
    CHECK(a::asset_release(server,other)==a::ASSET_OK&&a::asset_release(server,wrong)==a::ASSET_OK&&
          a::asset_release(foreign_server,foreign)==a::ASSET_OK&&!a::asset_stats(foreign_server).payload_bytes);
    a::asset_server_destroy(foreign_server);
    CHECK(!a::asset_stats(server).payload_bytes);
    e::ecs_destroy(world);
    a::asset_server_destroy(server);
    puts("animation rig codec, finite/overflow, sampling, shared ECS playback and revision invalidation passed");
    return 0;
}
