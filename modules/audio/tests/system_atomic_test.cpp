#include "veingine/assets/pcm.hpp"
#include "veingine/audio/asset.hpp"
#include "veingine/audio/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace a=veingine::audio;namespace e=veingine::ecs;namespace s=veingine::scene;namespace assets=veingine::assets;
namespace {
void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Audio atomic: %s\n",label);exit(1);}}
#define CHECK(x) check(bool(x),#x)
bool same(const a::AudioPlayback &x,const a::AudioPlayback &y){
    return x.voice.owner==y.voice.owner&&x.voice.generation==y.voice.generation&&x.voice.slot==y.voice.slot&&
        x.clip.owner==y.clip.owner&&x.clip.generation==y.clip.generation&&x.clip.slot==y.clip.slot&&
        x.binding==y.binding&&x.revision==y.revision&&x.started==y.started&&x.loop==y.loop&&x.status==y.status;
}
}
int main(){
    auto *w=e::ecs_create({8,16,16});s::SceneComponents scene{};a::AudioComponents ids{};
    auto *m=a::audio_create({48000,4,2,64,1024,2});auto *h=s::hierarchy_create(8);
    CHECK(w&&m&&h&&s::scene_register(w,&scene)==e::ECS_OK&&a::audio_register_components(w,scene,&ids)==e::ECS_OK);
    auto *server=assets::asset_server_create({nullptr,8,3,4,1,128,4096,65536,256});assets::AssetTypeId type{};assets::AssetHandle handle{};
    const float samples[]{.25f,.25f,.25f,.25f};uint8_t bytes[12+sizeof(samples)]{};
    CHECK(server&&assets::asset_register(server,a::pcm_asset_loader(m),&type)==assets::ASSET_OK&&
        assets::pcm_asset_encode(bytes,sizeof(bytes),samples,4,1,48000)&&
        assets::asset_request_memory(server,type,"atomic/pcm",0,bytes,sizeof(bytes),&handle)==assets::ASSET_OK);
    for(uint32_t n=0;n<2000&&!assets::asset_get(server,handle,type);++n){assets::asset_pump(server,4);SDL_Delay(1);}
    CHECK(assets::asset_get(server,handle,type));
    e::EcsEntity listener{},first{},second{},third{};
    CHECK(e::ecs_spawn(w,{&ids.listener,1},&listener)==e::ECS_OK&&
        e::ecs_spawn(w,{&ids.source,1},&first)==e::ECS_OK&&e::ecs_spawn(w,{&ids.source,1},&second)==e::ECS_OK&&
        e::ecs_spawn(w,{&ids.source,1},&third)==e::ECS_OK);
    a::AudioSource x{};x.clip=handle;x.requested=x.loop=x.spatial=true;x.volume=.25f;x.reference_distance=1;x.max_distance=5;
    auto y=x;auto *fx=static_cast<s::Transform*>(e::ecs_get(w,first,scene.local));
    auto *fy=static_cast<s::Transform*>(e::ecs_get(w,second,scene.local));CHECK(fx&&fy);
    fx->translation={-1,0,0};fy->translation={1,0,0};
    auto set=[&](){CHECK(e::ecs_set(w,first,ids.source,&x)==e::ECS_OK&&e::ecs_set(w,second,ids.source,&y)==e::ECS_OK);};
    set();CHECK(s::hierarchy_update(h,w,scene)==s::HIERARCHY_OK);
    auto *system=a::audio_system_create(w,m,ids,2,server,type);CHECK(system&&a::audio_system_update(system,listener));
    auto get=[&](e::EcsEntity ent){const auto *p=static_cast<const a::AudioPlayback*>(e::ecs_get_const(w,ent,ids.playback));CHECK(p);return *p;};
    const auto old_first=get(first),old_second=get(second),old_third=get(third);const auto old_stats=a::audio_system_stats(system);
    float before[8]{},after[8]{};CHECK(a::audio_mix(m,before,4)&&before[0]==.0625f&&before[1]==.0625f);
    const auto original_x=x,original_y=y;
    auto reject=[&](){
        set();CHECK(!a::audio_system_update(system,listener));
        CHECK(same(get(first),old_first)&&same(get(second),old_second)&&same(get(third),old_third));
        const auto stats=a::audio_system_stats(system);
        CHECK(stats.playing==old_stats.playing&&stats.rejected==old_stats.rejected&&stats.allocated_bytes==old_stats.allocated_bytes);
        CHECK(a::audio_mix(m,after,4)&&!memcmp(before,after,sizeof(before)));
        x=original_x;y=original_y;
    };
    x.volume=1;y.volume=NAN;reject();
    x.requested=false;y.pan=2;reject(); // invalid later source cannot retire an earlier voice
    x.revision++;y.bus=2;reject();
    x.volume=1;y.reference_distance=y.max_distance;reject();
    x.volume=1;y.clip={};y.volume=NAN;reject(); // malformed even when clip unavailable
    auto *g=static_cast<s::GlobalTransform*>(e::ecs_get(w,second,scene.global));CHECK(g);
    const auto saved=*g;g->matrix.values[15]=0;x.volume=1;reject();*g=saved;
    auto *lt=static_cast<s::Transform*>(e::ecs_get(w,listener,scene.local));CHECK(lt);lt->translation={3,0,0};
    CHECK(s::hierarchy_update(h,w,scene)==s::HIERARCHY_OK);
    x.volume=1;y.pan=NAN;reject(); // changed listener must also remain uncommitted
    auto *lg=static_cast<s::GlobalTransform*>(e::ecs_get(w,listener,scene.global));CHECK(lg);
    const auto saved_listener=*lg;lg->matrix.values[0]=lg->matrix.values[1]=lg->matrix.values[2]=0;
    x.volume=1;reject();*lg=saved_listener;
    // New requested source with invalid controls must also reject the entire
    // update; a valid unavailable clip remains a normal per-source rejection.
    auto z=x;z.bus=2;CHECK(e::ecs_set(w,third,ids.source,&z)==e::ECS_OK);x.volume=1;reject();
    z.bus=0;z.clip={};CHECK(e::ecs_set(w,third,ids.source,&z)==e::ECS_OK);
    set();CHECK(a::audio_system_update(system,listener)&&a::audio_mix(m,after,4)&&memcmp(before,after,sizeof(before)));
    CHECK(a::audio_system_stats(system).playing==2&&a::audio_system_stats(system).rejected==1&&get(third).status==a::Playback::Rejected);
    // Capacity rejection preserves the live pair; retirement then admits
    // the waiting source in the very same update.
    z.clip=handle;CHECK(e::ecs_set(w,third,ids.source,&z)==e::ECS_OK&&a::audio_system_update(system,listener));
    CHECK(a::audio_system_stats(system).playing==2&&get(third).status==a::Playback::Rejected);
    x.requested=false;set();CHECK(a::audio_system_update(system,listener)&&get(first).status==a::Playback::Idle&&get(third).status==a::Playback::Playing);
    CHECK(a::audio_system_stats(system).playing==2&&a::audio_system_stats(system).rejected==0);
    puts("Audio authored preflight: PCM, playback, listener and stats unchanged for 9 malformed controls; recovery, capacity/asset rejection and retirement order PASS");
    a::audio_system_destroy(system);assets::asset_server_destroy(server);s::hierarchy_destroy(h);e::ecs_destroy(w);a::audio_destroy(m);
}
