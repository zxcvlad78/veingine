#include "preview.hpp"
#include "veingine/assets/pack.hpp"
#include <string.h>
#include <stdio.h>

namespace veingine::tools::viewer {
namespace {
PreviewResult texture_image(void *,assets::AssetHandle,const void *payload,PreviewImage *result,assets::AssetError *){
    const auto *image=static_cast<const graphics::Texture *>(payload);
    if(!image||!image->id||image->width<=0||image->height<=0)return PreviewResult::failed;
    *result={image->id,image->width,image->height};snprintf(result->detail,sizeof(result->detail),"%d × %d",image->width,image->height);return PreviewResult::ready;
}
}
bool preview_register_texture(assets::AssetServer *server,graphics::TextureAssetSettings *settings,PreviewType *out){
    assets::AssetTypeId type{};
    if(assets::asset_register(server,graphics::texture_asset_loader(settings),&type)!=assets::ASSET_OK)return false;
    *out={".tex","RGBA8 native texture",type,texture_image};return true;
}
void preview_clear(Preview &p){
    if(p.type&&p.type->reset)p.type->reset(p.type->context);
    if(p.handle.generation)assets::asset_release(p.server,p.handle);
    p.handle={};p.image={};p.error={};p.type=nullptr;p.state=PREVIEW_EMPTY;p.redraw=false;
}
void preview_select(Preview &p,const assets::PackEntry *entry){
    preview_clear(p);if(!entry)return;
    const char *suffix=strrchr(entry->key,'.');
    for(uint32_t i=0;suffix&&i<p.type_count;++i)if(!strcmp(suffix,p.types[i].suffix)){p.type=p.types+i;break;}
    if(!p.type){p.state=PREVIEW_METADATA;return;}
    const auto status=assets::asset_request(p.server,p.type->asset_type,entry->key,0,&p.handle);
    p.state=status==assets::ASSET_OK?PREVIEW_LOADING:PREVIEW_FAILED;
    p.error={status,0};
}
bool preview_poll(Preview &p){
    if(!p.handle.generation||(p.state!=PREVIEW_LOADING&&!(p.state==PREVIEW_READY&&p.redraw)))return false;
    p.redraw=false;
    assets::AssetInfo info{};
    const auto status=assets::asset_info(p.server,p.handle,&info);
    if(status!=assets::ASSET_OK){p.state=PREVIEW_FAILED;p.error={status,0};return true;}
    // A ready reload retains the old exact resident resource. Keep the
    // current image valid if a dependent lease changes during that reload.
    if(info.pending&&info.state!=assets::ASSET_READY)return false;
    if(info.state!=assets::ASSET_READY){p.state=PREVIEW_FAILED;p.error=info.error;return true;}
    assets::AssetError error{assets::ASSET_FINALIZE,0};PreviewImage candidate{};
    const auto result=p.type->image(p.type->context,p.handle,assets::asset_get(p.server,p.handle,p.type->asset_type),&candidate,&error);
    if(result==PreviewResult::waiting){
        const bool changed=p.state!=PREVIEW_LOADING;p.state=PREVIEW_LOADING;return changed;
    }
    if(result==PreviewResult::failed){
        if(p.type->reset)p.type->reset(p.type->context);
        p.image={};memcpy(p.image.detail,candidate.detail,sizeof(p.image.detail));p.state=PREVIEW_FAILED;p.error=error;return true;
    }
    p.image=candidate;p.state=PREVIEW_READY;p.error={assets::ASSET_OK,0};return true;
}
bool preview_orbit(Preview &p,float dx,float dy,float wheel){
    if(p.state!=PREVIEW_READY||!p.type->orbit||!p.type->orbit(p.type->context,dx,dy,wheel))return false;
    p.redraw=true;return true;
}
}
