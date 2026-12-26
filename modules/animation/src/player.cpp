#include "veingine/animation/player.hpp"
#include "veingine/animation/asset.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::animation {
ecs::EcsStatus animation_register(ecs::EcsWorld *world, ecs::EcsComponent *out) {
    return ecs::ecs_register(world,animation_player_storage,out);
}
static bool update_player(AnimationPlayer &p, const assets::AssetServer *server, assets::AssetTypeId type,
                          double dt) {
    p.ready = false;
    p.revision = 0;
    p.sample = {};
    if (!isfinite(p.rate) || !isfinite(p.time)) return false;
    assets::AssetInfo info{};
    if (assets::asset_info(server,p.rig,&info) != assets::ASSET_OK || info.state != assets::ASSET_READY)
        return false;
    const auto *rig = static_cast<const RigData *>(assets::asset_get(server,p.rig,type));
    if (!rig || p.clip >= rig->clip_count) return false;
    double time{};
    Sample sample{};
    if (!clip_advance(rig->clips[p.clip],p.time,p.playing ? dt*p.rate : 0,p.loop,&time,&sample))
        return false;
    p.time = time;
    p.sample = sample;
    p.revision = info.revision;
    p.ready = true;
    return true;
}
bool animation_player_update(AnimationPlayer *p,const assets::AssetServer *server,
                             assets::AssetTypeId type,double dt) {
    if (!p || !assets::asset_type_matches(server,type,rig_asset_type_tag()) || !isfinite(dt) || dt < 0)
        return false;
    return update_player(*p,server,type,dt);
}
bool animation_update(ecs::EcsWorld *world,ecs::EcsComponent id,const assets::AssetServer *server,
                      assets::AssetTypeId type,double dt) {
    using namespace ecs;
    if (!ecs_component_matches(world,id,animation_player_storage) ||
        !assets::asset_type_matches(server,type,rig_asset_type_tag()) || !isfinite(dt) || dt < 0)
        return false;
    EcsQuery query{};
    if (ecs_query_begin(world,{&id,1},{},&query) != ECS_OK) return false;
    EcsStatus status{};
    EcsBatch batch{};
    while ((status=ecs_query_next(&query,&batch)) == ECS_OK) {
        size_t stride{};
        auto *players = static_cast<AnimationPlayer *>(ecs_batch_column(&batch,id,&stride));
        if (!players || stride != sizeof(AnimationPlayer)) return false;
        for (uint32_t i = 0; i < batch.count; ++i) update_player(players[i],server,type,dt);
    }
    return status == ECS_END;
}
const RigData *animation_player_rig(const AnimationPlayer &p,const assets::AssetServer *server,
                                    assets::AssetTypeId type) {
    if (!p.ready || !assets::asset_type_matches(server,type,rig_asset_type_tag()))
        return nullptr;
    assets::AssetInfo info{};
    if (assets::asset_info(server,p.rig,&info) != assets::ASSET_OK ||
        info.state != assets::ASSET_READY || info.revision != p.revision)
        return nullptr;
    return static_cast<const RigData *>(assets::asset_get(server,p.rig,type));
}
bool animation_player_palette(const AnimationPlayer &p,const assets::AssetServer *server,
                              assets::AssetTypeId type,PaletteView *out) {
    const auto *rig=animation_player_rig(p,server,type);
    return rig && rig_palette(*rig,p.clip,p.sample,out);
}
} // namespace veingine::animation
