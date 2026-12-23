#include "asset_wait.hpp"
#include "client/render/impact_fx_binding.hpp"
#include "veingine/assets/server.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace v=veingine::examples::veinbash;
namespace d=v::impact_fx_detail;
namespace a=veingine::assets;

struct Effect {char resource[12];};
struct Definition {char atlas[12];uint32_t capacity,columns,rows;Effect effects[2];};
struct Atlas {int width,height;};
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Impact FX revisions: %s\n",label);exit(1);}
}
template <typename T>
static a::AssetError decode(const a::AssetInput &in,a::AssetArena *arena,void *,void **out){
    if(in.size!=sizeof(T))return {a::ASSET_DECODE,0};
    auto *p=a::asset_allocate(arena,sizeof(T),alignof(T));
    if(!p)return {a::asset_allocation_status(arena),0};
    memcpy(p,in.bytes,sizeof(T));*out=p;return {a::ASSET_OK,0};
}
template <typename T> static a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,
                                                    const char *key,const T &value){
    a::AssetHandle asset{};a::AssetInfo info{};
    check(a::asset_request_memory(server,type,key,0,&value,sizeof(value),&asset)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,asset,&info,2000)&&info.state==a::ASSET_READY,"publish initial asset");
    return asset;
}
template <typename T> static void reload(a::AssetServer *server,a::AssetHandle asset,const T &value){
    a::AssetInfo info{};
    check(a::asset_reload_memory(server,asset,&value,sizeof(value))==a::ASSET_OK&&
          veinbash_test::wait_asset(server,asset,&info,2000)&&info.state==a::ASSET_READY,"replace borrowed payload");
}
int main(){
    auto *server=a::asset_server_create({nullptr,4,2,2,1,128,4096,65536,1024});
    a::AssetTypeId def_type{},atlas_type{};
    check(server&&a::asset_register(server,{decode<Definition>,nullptr,nullptr,nullptr},&def_type)==a::ASSET_OK&&
          a::asset_register(server,{decode<Atlas>,nullptr,nullptr,nullptr},&atlas_type)==a::ASSET_OK,"register fixture resources");
    const v::PrefabDefinition ore{"ore",nullptr,0},wood{"wood",nullptr,0};
    const v::PrefabDefinition *resources[]{&ore,&wood};
    v::Content content{};content.resources=resources;content.resource_count=2;
    Definition def{"atlas",16,4,2,{{"ore"},{"wood"}}};
    Atlas tex{64,32};
    const auto hd=request(server,def_type,"definition",def);
    const auto ht=request(server,atlas_type,"atlas",tex);
    const d::Layout installed{"atlas",16,4,2,64,32};
    d::Revisions revision{};
    uint32_t active[]{UINT32_MAX,UINT32_MAX},scratch[2]{};
    auto sync=[&]{
        a::AssetInfo di{},ti{};
        check(a::asset_info(server,hd,&di)==a::ASSET_OK&&a::asset_info(server,ht,&ti)==a::ASSET_OK,"exact lease revisions");
        const auto *current=static_cast<const Definition *>(a::asset_get(server,hd,def_type));
        const auto *texture=static_cast<const Atlas *>(a::asset_get(server,ht,atlas_type));
        check(current&&texture,"resolve current read-only borrows");
        const d::Revisions next{di.revision,ti.revision};
        const auto action=d::classify(installed,revision,{current->atlas,current->capacity,current->columns,current->rows,
                                                        texture->width,texture->height},next);
        if(action==d::Refresh::rebuild){
            if(!d::map_resources(content,current->effects,2,scratch))return d::Refresh::incompatible;
            memcpy(active,scratch,sizeof(active));revision=next;
        }
        return action;
    };
    check(sync()==d::Refresh::rebuild&&active[0]==0&&active[1]==1,"initial resolved indices");
    check(sync()==d::Refresh::unchanged,"stable revision cheap path");
    def.effects[0]={"wood"};def.effects[1]={"ore"};
    reload(server,hd,def);
    check(sync()==d::Refresh::rebuild&&active[0]==1&&active[1]==0,"compatible definition rebind uses new indices");
    def.effects[0]={"ore"};
    reload(server,hd,def);
    check(sync()==d::Refresh::incompatible&&active[0]==1&&active[1]==0,"duplicate mapping never published");
    def.effects[0]={"wood"};
    def.columns=2;reload(server,hd,def);
    check(sync()==d::Refresh::incompatible,"grid change rejected");
    def.columns=4;def.capacity=32;reload(server,hd,def);
    check(sync()==d::Refresh::incompatible,"capacity change rejected");
    def.capacity=16;memcpy(def.atlas,"other",6);reload(server,hd,def);
    check(sync()==d::Refresh::incompatible,"path change rejected");
    memcpy(def.atlas,"atlas",6);reload(server,hd,def);
    check(sync()==d::Refresh::rebuild,"recover compatible definition");
    reload(server,ht,tex);
    check(sync()==d::Refresh::rebuild,"independent atlas publication invalidates effects");
    tex.width=128;reload(server,ht,tex);
    check(sync()==d::Refresh::incompatible,"different atlas dimensions rejected");
    check(a::asset_release(server,hd)==a::ASSET_OK&&a::asset_release(server,ht)==a::ASSET_OK&&
          !a::asset_get(server,hd,def_type)&&!a::asset_get(server,ht,atlas_type),"own leases release");
    a::asset_server_destroy(server);
    puts("Impact FX revisions: typed AssetServer replacement, mapping and incompatible reload policy passed.");
}
