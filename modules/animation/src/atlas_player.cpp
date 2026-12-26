#include "veingine/animation/atlas_player.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>

namespace veingine::animation {
namespace {
constexpr ecs::EcsComponentDesc desc{sizeof(AtlasPlayer),alignof(AtlasPlayer),ecs::ECS_ARCHETYPE};
void lookup(AtlasReadPass &cache,assets::AssetHandle handle){
    if(cache.resolved&&cache.last.owner==handle.owner&&cache.last.slot==handle.slot&&
       cache.last.generation==handle.generation)return;
    if(cache.lookups!=UINT32_MAX)++cache.lookups;
    cache.last=handle;cache.data=nullptr;cache.revision=0;cache.resolved=true;
    assets::AssetInfo info{};
    if(assets::asset_info(cache.server,handle,&info)!=assets::ASSET_OK||info.state!=assets::ASSET_READY)return;
    cache.data=static_cast<const AtlasData *>(assets::asset_get(cache.server,handle,cache.type));
    if(cache.data)cache.revision=info.revision;
}
bool update(AtlasPlayer &p,AtlasReadPass &cache,double dt){
    p.revision=0;p.frame=0;
    if(!isfinite(p.time)||!isfinite(p.rate))return false;
    lookup(cache,p.atlas);
    if(!cache.data||p.clip>=cache.data->clip_count||
       !atlas_clip_advance(cache.data->clips[p.clip],p.time,p.playing?dt*p.rate:0,p.loop,&p.time,&p.frame))return false;
    p.revision=cache.revision;return p.revision!=0;
}
} // namespace
ecs::EcsStatus atlas_register(ecs::EcsWorld *w,ecs::EcsComponent *out){return ecs::ecs_register(w,desc,out);}
bool atlas_component_matches(const ecs::EcsWorld *w,ecs::EcsComponent id){return ecs::ecs_component_matches(w,id,desc);}
bool atlas_player_update(AtlasPlayer *p,const assets::AssetServer *s,assets::AssetTypeId t,double dt){
    AtlasReadPass cache{};
    return p&&isfinite(dt)&&dt>=0&&atlas_read_begin(&cache,s,t)&&update(*p,cache,dt);
}
bool atlas_update(ecs::EcsWorld *w,ecs::EcsComponent id,const assets::AssetServer *s,assets::AssetTypeId t,double dt){
    using namespace ecs;
    AtlasReadPass cache{};
    if(!atlas_component_matches(w,id)||!isfinite(dt)||dt<0||!atlas_read_begin(&cache,s,t))return false;
    EcsQuery query{};if(ecs_query_begin(w,{&id,1},{},&query)!=ECS_OK)return false;
    EcsBatch batch{};EcsStatus status{};
    while((status=ecs_query_next(&query,&batch))==ECS_OK){
        size_t stride{};auto *players=static_cast<AtlasPlayer *>(ecs_batch_column(&batch,id,&stride));
        if(!players||stride!=sizeof(AtlasPlayer))return false;
        for(uint32_t i=0;i<batch.count;++i)update(players[i],cache,dt);
    }
    return status==ECS_END;
}
bool atlas_read_begin(AtlasReadPass *pass,const assets::AssetServer *s,assets::AssetTypeId t){
    if(!pass)return false;
    *pass={};
    if(!assets::asset_type_matches(s,t,atlas_asset_type_tag()))return false;
    *pass={s,t};return true;
}
bool atlas_read_rect(AtlasReadPass *pass,const AtlasPlayer &p,AtlasRect *out){
    if(!out||!p.revision||!pass||!pass->server)return false;
    lookup(*pass,p.atlas);
    if(pass->revision!=p.revision||!pass->data||p.clip>=pass->data->clip_count)return false;
    const auto &clip=pass->data->clips[p.clip];
    if(p.frame>=clip.frame_count)return false;
    *out=clip.frames[p.frame].uv;return true;
}
bool atlas_player_rect(const AtlasPlayer &p,const assets::AssetServer *s,assets::AssetTypeId t,AtlasRect *out){
    AtlasReadPass pass{};
    return atlas_read_begin(&pass,s,t)&&atlas_read_rect(&pass,p,out);
}
} // namespace veingine::animation
