#include "client/assets/console_assets.hpp"
#include "client/assets/assets.hpp"
#include "client/assets/startup.hpp"
#include "client/ui/console_model.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
bool console_assets_preload(ClientAssets &a){
    const auto *cfg=client_config(a);
    auto &b=a.console;
    if(!cfg||b.sources||assets::asset_stats(a.server).pending)return false;
    const auto &s=cfg->console;
    if(!s.custom_count)return true;
    const auto count=s.custom_count;
    const auto source_limit=s.lua_source_bytes;
    b.limits={s.schema_source_bytes,size_t(s.line_bytes)+1,1,s.fields};
    if(!schema::schema_file_limits_valid(b.limits)||
       assets::asset_register(a.server,schema::schema_file_asset_loader(&b.limits),&b.schema_type)!=assets::ASSET_OK)return false;
    b.sources=static_cast<ConsoleSource *>(calloc(count,sizeof(ConsoleSource)));
    if(!b.sources)return false;
    b.count=count;
    for(uint32_t i=0;i<count;++i){
        auto &entry=b.sources[i];
        cfg=client_config(a);if(!cfg)return false;
        const char *path=cfg->console.custom[i].schema_path;
        if(*path){
            assets::AssetHandle lease{};if(!request_ready(a.server,b.schema_type,path,&lease))return false;
            const void *payload=nullptr;
            const auto pinned=assets::asset_pin_ready(a.server,lease,b.schema_type,&payload);
            // Always release the request reference, even if pinning failed. The
            // published handle belongs solely to the immutable descriptor pin.
            const auto released=assets::asset_release(a.server,lease);
            if(pinned!=assets::ASSET_OK)return false;
            if(released!=assets::ASSET_OK){assets::asset_unpin(a.server,lease);return false;}
            entry.arguments=lease;
        }
        cfg=client_config(a);if(!cfg)return false;
        assets::AssetHandle lease{};
        if(!request_ready(a.server,a.raw_type,cfg->console.custom[i].source,&lease))return false;
        const auto *raw=static_cast<const assets::RawBytes *>(assets::asset_get(a.server,lease,a.raw_type));
        if(raw&&raw->size&&raw->size<=source_limit){
            entry.source=static_cast<char *>(malloc(raw->size));
            if(entry.source){entry.size=raw->size;memcpy(entry.source,raw->bytes,entry.size);}
        }
        if(assets::asset_release(a.server,lease)!=assets::ASSET_OK||!entry.source)return false;
    }
    return true;
}
bool console_assets_register(ClientAssets &a,client::ConsoleModel *model){
    const auto *cfg=client_config(a);
    auto &b=a.console;
    if(!cfg||!model||assets::asset_stats(a.server).pending||cfg->console.custom_count!=b.count)return false;
    for(uint32_t i=0;i<b.count;++i){
        auto &entry=b.sources[i];const schema::Schema *args{};
        if(entry.arguments.generation){
            uint32_t count{};
            const auto *file=static_cast<const schema::SchemaFile *>(assets::asset_get(a.server,entry.arguments,b.schema_type));
            args=schema::schema_file_data(file,&count);
            if(!args||count!=1)return false;
        }
        if(!entry.source||!client::console_model_register(model,cfg->console.custom[i],args,entry.source,entry.size))return false;
        free(entry.source);entry.source=nullptr;entry.size=0;
    }
    return true;
}
void console_assets_destroy(ConsoleAssets &b,assets::AssetServer *server){
    for(uint32_t i=0;i<b.count;++i){
        auto &entry=b.sources[i];free(entry.source);
        if(entry.arguments.generation)assets::asset_unpin(server,entry.arguments);
    }
    free(b.sources);b.sources=nullptr;b.count=0;
    // Loader context may still be read by a canceled worker until server destruction.
    // Do not reset b.limits here.
}
}
