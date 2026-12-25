#include "veingine/animation/asset.hpp"
#include "veingine/animation/player.hpp"
#include "veingine/assets/binary.hpp"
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
    CHECK(a::asset_reload_memory(server,handle,bytes,sizeof(bytes))==a::ASSET_OK && wait(server));
    CHECK(!an::animation_player_palette(*p1,server,type,&v1)); // stale revision
    CHECK(an::animation_update(world,component,server,type,0) && an::animation_player_palette(*p1,server,type,&v1));
    CHECK(a::asset_release(server,handle)==a::ASSET_OK);
    CHECK(an::animation_update(world,component,server,type,.1) && !p1->ready && !p2->ready);
    CHECK(!an::animation_player_palette(*p1,server,type,&v1));
    CHECK(!a::asset_stats(server).payload_bytes);
    e::ecs_destroy(world);
    a::asset_server_destroy(server);
    puts("animation rig codec, finite/overflow, sampling, shared ECS playback and revision invalidation passed");
    return 0;
}
