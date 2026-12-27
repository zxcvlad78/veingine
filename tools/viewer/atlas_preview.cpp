#include "atlas_preview.hpp"
#include "veingine/graphics/texture.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
namespace a=assets;namespace an=animation;namespace g=graphics;
void release(AtlasPreview &m,a::AssetHandle &h){
    if(h.generation)a::asset_release(m.server,h);
    h={};
}
void reset(void *context){
    auto &m=*static_cast<AtlasPreview *>(context);
    release(m,m.pending);release(m,m.texture);
    m.texture_key=nullptr;m.pending_key=nullptr;m.texture_revision=0;
    m.player={};m.player.playing=false;m.message[0]=0;
}
const g::Texture *texture(const AtlasPreview &m){
    const auto *t=static_cast<const g::Texture *>(a::asset_get(m.server,m.texture,m.texture_type));
    return t&&t->id&&t->width>0&&t->height>0?t:nullptr;
}
PreviewResult image(void *context,a::AssetHandle handle,const void *payload,PreviewImage *result,assets::AssetError *){
    auto &m=*static_cast<AtlasPreview *>(context);
    const auto *data=static_cast<const an::AtlasData *>(payload);
    if(!data||!data->clip_count||!result)return PreviewResult::failed;
    if(m.player.atlas.owner!=handle.owner||m.player.atlas.slot!=handle.slot||m.player.atlas.generation!=handle.generation){
        m.player={};m.player.atlas=handle;m.player.playing=false;
    }
    *result={};
    const bool ready=an::atlas_player_update(&m.player,m.server,m.atlas_type,0);
    const auto *t=texture(m);an::AtlasRect uv{};
    if(ready&&t&&an::atlas_player_rect(m.player,m.server,m.atlas_type,&uv)){
        result->texture=t->id;result->width=t->width;result->height=t->height;
        result->uv[0]=uv.u0;result->uv[1]=uv.v0;result->uv[2]=uv.u1-uv.u0;result->uv[3]=uv.v1-uv.v0;
    }
    snprintf(result->detail,sizeof(result->detail),"%u clips%s",data->clip_count,
             !ready?" · select valid clip":!t?" · attach atlas texture":"");
    return PreviewResult::ready;
}
bool active(const AtlasPreview &m,const Preview &p){
    return p.state==PREVIEW_READY&&p.type&&p.type->atlas_controls&&p.type->context==&m;
}
void pending(AtlasPreview &m,Preview &p){
    if(!m.pending.generation)return;
    a::AssetInfo info{};
    const auto status=a::asset_info(m.server,m.pending,&info);
    if(status==a::ASSET_OK&&info.pending)return;
    const auto *t=status==a::ASSET_OK&&info.state==a::ASSET_READY?
        static_cast<const g::Texture *>(a::asset_get(m.server,m.pending,m.texture_type)):nullptr;
    if(t&&t->id&&t->width>0&&t->height>0){
        const int width=t->width,height=t->height;
        release(m,m.texture);
        m.texture=m.pending;m.texture_key=m.pending_key;m.texture_revision=info.revision;
        m.pending={};m.pending_key=nullptr;
        snprintf(m.message,sizeof(m.message),"Texture attached: %d x %d",width,height);
        p.redraw=true;return;
    }
    snprintf(m.message,sizeof(m.message),"Texture load failed · previous selection retained (%u)",
             unsigned(status==a::ASSET_OK?info.error.status:status));
    release(m,m.pending);m.pending_key=nullptr;
}
}
bool atlas_preview_register(AtlasPreview *m,assets::AssetServer *server,const PreviewType &tex,PreviewType *out){
    if(!m||!server||!out||!tex.suffix||!assets::asset_type_matches(server,tex.asset_type,graphics::texture_asset_type_tag()))return false;
    assets::AssetTypeId type{};
    if(assets::asset_register(server,animation::atlas_asset_loader(),&type)!=assets::ASSET_OK)return false;
    *m={};m->server=server;m->atlas_type=type;m->texture_type=tex.asset_type;m->texture_suffix=tex.suffix;m->player.playing=false;
    *out={".vatl","VATL atlas animation",type,image,m,reset,nullptr,false,true};return true;
}
bool atlas_preview_attach(AtlasPreview &m,Preview &p,const char *key){
    if(!active(m,p)||!key)return false;
    // The latest explicit choice supersedes an unfinished candidate.
    release(m,m.pending);m.pending_key=nullptr;
    const auto *entry=assets::asset_pack_find(assets::asset_server_pack(m.server),key);
    const char *suffix=entry?strrchr(entry->key,'.'):nullptr;
    if(!suffix||strcmp(suffix,m.texture_suffix)){
        snprintf(m.message,sizeof(m.message),"Select an exact native texture key from this package.");return false;
    }
    a::AssetHandle candidate{};
    const auto status=a::asset_request(m.server,m.texture_type,entry->key,0,&candidate);
    if(status!=a::ASSET_OK){snprintf(m.message,sizeof(m.message),"Texture request failed (%u)",unsigned(status));return false;}
    m.pending=candidate;m.pending_key=entry->key;
    snprintf(m.message,sizeof(m.message),"Loading selected texture…");return true;
}
const animation::AtlasData *atlas_preview_data(const AtlasPreview &m){
    return static_cast<const animation::AtlasData *>(assets::asset_get(m.server,m.player.atlas,m.atlas_type));
}
double atlas_preview_duration(const AtlasPreview &m){
    const auto *data=atlas_preview_data(m);
    if(!data||m.player.clip>=data->clip_count)return 0;
    const auto &c=data->clips[m.player.clip];return c.frames[c.frame_count-1].end_seconds;
}
void atlas_preview_step(AtlasPreview &m,Preview &p,int direction){
    if(!active(m,p)||!direction)return;
    const auto *data=atlas_preview_data(m);if(!data||!data->clip_count)return;
    uint32_t clip=m.player.clip;
    if(clip>=data->clip_count)clip=0;
    else if(direction<0)clip=clip?clip-1:data->clip_count-1;
    else clip=clip+1==data->clip_count?0:clip+1;
    m.player.clip=clip;m.player.time=0;m.player.playing=false;
    an::atlas_player_update(&m.player,m.server,m.atlas_type,0);p.redraw=true;
}
void atlas_preview_seek(AtlasPreview &m,Preview &p,double fraction){
    const double duration=atlas_preview_duration(m);
    if(!active(m,p)||!isfinite(fraction)||fraction<0||fraction>1||duration<=0)return;
    // Endpoint is meaningful to the inspector even for looping playback.
    // Seeking to 100% chooses the last half-open interval, not frame zero.
    m.player.playing=false;
    m.player.time=fraction==1&&m.player.loop?nextafter(duration,0.0):duration*fraction;
    an::atlas_player_update(&m.player,m.server,m.atlas_type,0);p.redraw=true;
}
void atlas_preview_tick(AtlasPreview &m,Preview &p,double dt,bool visible){
    if(!active(m,p))return;
    pending(m,p);
    const auto old_revision=m.player.revision;const uint32_t old_frame=m.player.frame;
    a::AssetInfo atlas_info{};
    const bool current=m.player.revision&&a::asset_info(m.server,m.player.atlas,&atlas_info)==a::ASSET_OK&&
        atlas_info.state==a::ASSET_READY&&atlas_info.revision==m.player.revision;
    if(!current||p.redraw||(visible&&m.player.playing))
        an::atlas_player_update(&m.player,m.server,m.atlas_type,visible?dt:0);
    if(!m.player.loop&&m.player.playing&&m.player.revision&&
       ((m.player.rate<0&&m.player.time<=0)||(m.player.rate>0&&m.player.time>=atlas_preview_duration(m))))
        m.player.playing=false;
    if(old_revision!=m.player.revision||old_frame!=m.player.frame)p.redraw=true;
    a::AssetInfo info{};
    const uint64_t revision=m.texture.generation&&a::asset_info(m.server,m.texture,&info)==a::ASSET_OK&&
        info.state==a::ASSET_READY?info.revision:0;
    if(revision!=m.texture_revision){m.texture_revision=revision;p.redraw=true;}
}
} // namespace veingine::tools::viewer
