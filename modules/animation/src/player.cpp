#include "veingine/animation/player.hpp"
#include "veingine/animation/asset.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::animation {
ecs::EcsStatus animation_register(ecs::EcsWorld *world, ecs::EcsComponent *out) {
    return ecs::ecs_register(world,animation_player_storage,out);
}
static bool reset_player(AnimationPlayer &p){
    p.ready=false;p.revision=0;p.sample={};
    return isfinite(p.rate)&&isfinite(p.time);
}
static bool sample_player(AnimationPlayer &p,const RigData *rig,uint64_t revision,double dt){
    if(!rig||p.clip>=rig->clip_count)return false;
    double time{};Sample sample{};
    if(!clip_advance(rig->clips[p.clip],p.time,p.playing?dt*p.rate:0,p.loop,&time,&sample))return false;
    p.time=time;p.sample=sample;p.revision=revision;p.ready=true;return true;
}
template<typename ReadPass> static bool update_player(AnimationPlayer &p,ReadPass &pass,double dt,uint64_t epoch){
    if(!reset_player(p))return false;
    const auto *rig=assets::detail::asset_read_ready_epoch(pass,p.rig,epoch);
    return sample_player(p,rig,pass.revision,dt);
}
bool animation_read_begin(RigReadPass *pass,const assets::AssetServer *server,assets::AssetTypeId type){
    if(!pass)return false;
    if(!type.index){*pass={};return false;}
    return assets::asset_read_begin(pass,server,type,rig_asset_type_tag());
}
bool animation_read_update(RigReadPass *pass,AnimationPlayer *p,double dt){
    return pass&&pass->server&&p&&isfinite(dt)&&dt>=0&&update_player(*p,*pass,dt,assets::asset_ready_revision(pass->server));
}
bool animation_player_update(AnimationPlayer *p,const assets::AssetServer *server,
                             assets::AssetTypeId type,double dt) {
    if(!p||!isfinite(dt)||dt<0||!assets::asset_type_matches(server,type,rig_asset_type_tag())||!reset_player(*p))return false;
    uint64_t revision{};
    const auto *rig=static_cast<const RigData *>(assets::asset_get_ready(server,p->rig,type,rig_asset_type_tag(),&revision));
    return sample_player(*p,rig,revision,dt);
}
bool animation_update(ecs::EcsWorld *world,ecs::EcsComponent id,const assets::AssetServer *server,
                      assets::AssetTypeId type,double dt) {
    using namespace ecs;
    assets::ReadyReadWorkingSet<RigData> pass{};
    assets::ReadyReadEntry<RigData> entries[assets::dense_read_cache_entries];
    if (!ecs_component_matches(world,id,animation_player_storage) ||
        !isfinite(dt) || dt < 0 || !type.index ||
        !assets::asset_read_begin(&pass,server,type,rig_asset_type_tag(),entries,assets::dense_read_cache_entries))
        return false;
    const uint64_t epoch=assets::asset_ready_revision(server);
    EcsQuery query{};
    if (ecs_query_begin(world,{&id,1},{},&query) != ECS_OK) return false;
    EcsStatus status{};
    EcsBatch batch{};
    while ((status=ecs_query_next(&query,&batch)) == ECS_OK) {
        size_t stride{};
        auto *players = static_cast<AnimationPlayer *>(ecs_batch_column(&batch,id,&stride));
        if (!players || stride != sizeof(AnimationPlayer)) return false;
        for (uint32_t i = 0; i < batch.count; ++i) update_player(players[i],pass,dt,epoch);
    }
    return status == ECS_END;
}
const RigData *animation_read_rig(RigReadPass *pass,const AnimationPlayer &p){
    if(!pass||!p.ready||!p.revision)return nullptr;
    const auto *rig=assets::asset_read_ready(*pass,p.rig);
    return rig&&pass->revision==p.revision?rig:nullptr;
}
const RigData *animation_player_rig(const AnimationPlayer &p,const assets::AssetServer *server,
                                    assets::AssetTypeId type) {
    if(!p.ready||!p.revision||!type.index)return nullptr;
    uint64_t revision{};
    const auto *rig=static_cast<const RigData *>(assets::asset_get_ready(server,p.rig,type,rig_asset_type_tag(),&revision));
    return revision==p.revision?rig:nullptr;
}
bool animation_player_palette(const AnimationPlayer &p,const assets::AssetServer *server,
                              assets::AssetTypeId type,PaletteView *out) {
    const auto *rig=animation_player_rig(p,server,type);
    return rig && rig_palette(*rig,p.clip,p.sample,out);
}
} // namespace veingine::animation
