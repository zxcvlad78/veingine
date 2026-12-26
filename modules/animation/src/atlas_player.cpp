#include "veingine/animation/atlas_player.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::animation {
namespace {
bool reset(AtlasPlayer &p){
    p.revision=0;p.frame=0;return isfinite(p.time)&&isfinite(p.rate);
}
bool sample(AtlasPlayer &p,const AtlasData *data,uint64_t revision,double dt){
    if(!data||p.clip>=data->clip_count||
       !atlas_clip_advance(data->clips[p.clip],p.time,p.playing?dt*p.rate:0,p.loop,&p.time,&p.frame))return false;
    p.revision=revision;return p.revision!=0;
}
bool update(AtlasPlayer &p,assets::ReadyReadWorkingSet<AtlasData> &cache,double dt,uint64_t epoch){
    if(!reset(p))return false;
    const auto *data=assets::detail::asset_read_ready_epoch(cache,p.atlas,epoch);
    return sample(p,data,cache.revision,dt);
}
bool rect(const AtlasData *data,uint64_t revision,const AtlasPlayer &p,AtlasRect *out){
    if(!out||!p.revision||revision!=p.revision||!data||p.clip>=data->clip_count)return false;
    const auto &clip=data->clips[p.clip];
    if(p.frame>=clip.frame_count)return false;
    *out=clip.frames[p.frame].uv;return true;
}
} // namespace
ecs::EcsStatus atlas_register(ecs::EcsWorld *w,ecs::EcsComponent *out){return ecs::ecs_register(w,atlas_player_storage,out);}
bool atlas_component_matches(const ecs::EcsWorld *w,ecs::EcsComponent id){return ecs::ecs_component_matches(w,id,atlas_player_storage);}
bool atlas_player_update(AtlasPlayer *p,const assets::AssetServer *s,assets::AssetTypeId t,double dt){
    if(!p||!isfinite(dt)||dt<0||!assets::asset_type_matches(s,t,atlas_asset_type_tag())||!reset(*p))return false;
    uint64_t revision{};
    const auto *data=static_cast<const AtlasData *>(assets::asset_get_ready(s,p->atlas,t,atlas_asset_type_tag(),&revision));
    return sample(*p,data,revision,dt);
}
bool atlas_update(ecs::EcsWorld *w,ecs::EcsComponent id,const assets::AssetServer *s,assets::AssetTypeId t,double dt){
    using namespace ecs;
    assets::ReadyReadWorkingSet<AtlasData> cache{};
    assets::ReadyReadEntry<AtlasData> entries[assets::dense_read_cache_entries];
    if(!atlas_component_matches(w,id)||!isfinite(dt)||dt<0||!t.index||
       !assets::asset_read_begin(&cache,s,t,atlas_asset_type_tag(),entries,assets::dense_read_cache_entries))return false;
    const uint64_t epoch=assets::asset_ready_revision(s);
    EcsQuery query{};if(ecs_query_begin(w,{&id,1},{},&query)!=ECS_OK)return false;
    EcsBatch batch{};EcsStatus status{};
    while((status=ecs_query_next(&query,&batch))==ECS_OK){
        size_t stride{};auto *players=static_cast<AtlasPlayer *>(ecs_batch_column(&batch,id,&stride));
        if(!players||stride!=sizeof(AtlasPlayer))return false;
        for(uint32_t i=0;i<batch.count;++i)update(players[i],cache,dt,epoch);
    }
    return status==ECS_END;
}
bool atlas_read_begin(AtlasReadPass *pass,const assets::AssetServer *s,assets::AssetTypeId t){
    if(!pass)return false;
    if(!t.index){*pass={};return false;}
    return assets::asset_read_begin(pass,s,t,atlas_asset_type_tag());
}
bool atlas_read_rect(AtlasReadPass *pass,const AtlasPlayer &p,AtlasRect *out){
    if(!out||!p.revision||!pass||!pass->server)return false;
    const auto *data=assets::asset_read_ready(*pass,p.atlas);
    return rect(data,pass->revision,p,out);
}
bool atlas_player_rect(const AtlasPlayer &p,const assets::AssetServer *s,assets::AssetTypeId t,AtlasRect *out){
    if(!out||!p.revision||!t.index)return false;
    uint64_t revision{};
    const auto *data=static_cast<const AtlasData *>(assets::asset_get_ready(s,p.atlas,t,atlas_asset_type_tag(),&revision));
    return rect(data,revision,p,out);
}
} // namespace veingine::animation
