#include "assets.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "content/economy_content.hpp"
#include "content/match_config.hpp"
#include "content/session_catalog.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <errno.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::server {
namespace {
constexpr auto &authority_roles=session_authority_roles;
constexpr uint32_t authority_count=session_authority_count;
constexpr size_t path_capacity=1024;
constexpr uint64_t timeout_ns=UINT64_C(5000000000),poll_ns=UINT64_C(1000000);
// One bounded cold batch. No per-tick asset operations. The catalog paths
// are copied before further AssetServer mutations invalidate borrowed views.
bool wait_batch(assets::AssetServer *server,const assets::AssetHandle *handles,uint32_t count,
                const volatile sig_atomic_t *stop){
    uint64_t start{};
    if(!loop::loop_monotonic_now(nullptr,&start)||start>UINT64_MAX-timeout_ns)return false;
    const uint64_t deadline=start+timeout_ns;
    for(;;){
        if(*stop)return false;
        const auto published=assets::asset_pump(server,count);
        bool pending=false;
        for(uint32_t i=0;i<count;++i){
            assets::AssetInfo info{};
            if(assets::asset_info(server,handles[i],&info)!=assets::ASSET_OK)return false;
            if(info.pending)pending=true;
            else if(info.state!=assets::ASSET_READY){
                fprintf(stderr,"Headless asset decode failed (%u, detail=%d)\n",unsigned(info.error.status),info.error.detail);
                return false;
            }
        }
        if(!pending)return true;
        uint64_t now{};
        if(!loop::loop_monotonic_now(nullptr,&now)||now>=deadline)return false;
        if(!published&&!loop::loop_sleep_until(nullptr,deadline-now<poll_ns?deadline:now+poll_ns))return false;
    }
}
}
bool session_save_output_available(const Options &o){
    if(!o.save_on_stop)return true;
    struct stat status{};
    if(lstat(o.save_on_stop,&status)==0)return o.replace_save&&S_ISREG(status.st_mode);
    return errno==ENOENT;
}
MatchSaveStatus session_save(const MatchSession &s,const Options &o){
    if(!s.match||!s.authority_fingerprint||!o.save_on_stop)return MATCH_SAVE_INVALID;
    return match_save_file(*s.match,o.save_on_stop,s.authority_fingerprint,o.save_limits,!o.replace_save);
}
void session_close(MatchSession *s){
    if(!s||(s->assets&&!assets::asset_server_can_mutate(s->assets)))return;
    match_destroy(s->match);s->match=nullptr;
    if(s->assets&&assets::asset_server_quiesce(s->assets)!=assets::ASSET_OK)return;
    if(s->schemas.bundle){
        if(s->content_handle.generation)assets::asset_release(s->assets,s->content_handle);
        session_schemas_release(s->schemas);
    }
    if(s->assets&&assets::asset_server_destroy(s->assets)==assets::ASSET_BUSY){
        fprintf(stderr,"Dedicated AssetServer shutdown: immutable leases still live\n");
        return;
    }
    s->assets=nullptr;
    s->schemas={};s->limits.schema_bundle=nullptr;s->content_handle={};
    s->selection_fingerprint=0;s->authority_fingerprint=0;s->resolved_mods=0;
    s->limits.has_seed_override=false;s->limits.seed_override=0;s->limits.generation_version_override=map_generation_version;
}
bool session_open(MatchSession *s,const Options &o,const volatile sig_atomic_t *stop){
    if(!s||s->assets||s->match||!stop)return false;
    OwnedSessionSchemaKeys schema_keys{};
    auto fail=[&](){session_schema_keys_destroy(&schema_keys);session_close(s);return false;};
    s->assets=assets::asset_server_create({o.root,authority_count*2+1+session_schema_file_limit+1,authority_count+3,authority_count,1,
        path_capacity,16u<<20,128u<<20,4096});
    if(!s->assets)return false;
    assets::AssetTypeId catalog_type{};
    assets::AssetHandle catalog_handle{};
    if(assets::asset_register(s->assets,session_catalog_loader(),&catalog_type)!=assets::ASSET_OK||
        assets::asset_request(s->assets,catalog_type,o.catalog,0,&catalog_handle)!=assets::ASSET_OK||
        !wait_batch(s->assets,&catalog_handle,1,stop))return fail();
    const auto *catalog=static_cast<const SessionCatalog *>(assets::asset_get(s->assets,catalog_handle,catalog_type));
    if(!catalog)return fail();
    const uint32_t count=catalog->mod_count;
    auto *states=static_cast<uint8_t *>(calloc(count,1));
    auto *remaining=static_cast<uint32_t *>(calloc(count,sizeof(uint32_t)));
    auto *ordered=static_cast<const SessionMod **>(calloc(count,sizeof(SessionMod *)));
    if(count&&(!states||!remaining||!ordered)){
        free(states);free(remaining);free(ordered);return fail();
    }
    SessionResolved resolved{};
    const auto status=session_resolve(*catalog,o.map,o.mods,o.mod_count,states,remaining,ordered,count,&resolved);
    char paths[authority_count][path_capacity]{};
    bool valid=status==SESSION_RESOLVE_OK;uint32_t expected_generation{};
    if(valid&&resolved.inventory_profile!=SessionInventoryProfile::legacy){
        fprintf(stderr,"Physical inventory profiles require local play until authoritative private replication is supported\n");
        free(states);free(remaining);free(ordered);return fail();
    }
    if(valid&&o.has_map_seed&&!session_set_seed(resolved,o.map_seed)){
        fprintf(stderr,"Map seed override requires a generated map\n");valid=false;
    }
    if(valid){
        expected_generation=resolved.map->generation_version;
        s->limits.has_seed_override=expected_generation!=0;
        s->limits.generation_version_override=expected_generation?expected_generation:map_generation_version;
        s->limits.seed_override=resolved.seed;
        s->selection_fingerprint=session_selection_fingerprint(resolved);
        s->resolved_mods=resolved.mod_count;
        valid=session_schema_keys_copy(resolved,&schema_keys);
        for(uint32_t i=0;i<authority_count;++i){
            const auto *path=resolved.sources.paths[authority_roles[i]];
            const size_t size=path?strnlen(path,path_capacity):0;
            if(!size||size==path_capacity){valid=false;break;}
            memcpy(paths[i],path,size+1);
        }
    }
    free(states);free(remaining);free(ordered);
    if(!valid){fprintf(stderr,"Headless session selection rejected (%u)\n",unsigned(status));return fail();}
    // Preserve the lease and definition lifetime for all authoritative data.
    // No visual, client, audio or impact-FX roles are registered or read.
    assets::AssetTypeId raw_type{};assets::AssetHandle raw[authority_count]{};
    if(assets::asset_register(s->assets,assets::raw_bytes_asset_loader(),&raw_type)!=assets::ASSET_OK)return fail();
    for(uint32_t i=0;i<authority_count;++i)
        if(assets::asset_request(s->assets,raw_type,paths[i],0,&raw[i])!=assets::ASSET_OK)return fail();
    if(!wait_batch(s->assets,raw,authority_count,stop))return fail();
    SessionSourceBytes bytes[SESSION_ROLE_COUNT]{};
    for(uint32_t i=0;i<authority_count;++i){
        const auto *r=static_cast<const assets::RawBytes *>(assets::asset_get(s->assets,raw[i],raw_type));
        if(!r)return fail();
        bytes[authority_roles[i]]={paths[i],r->bytes,r->size};
    }
    uint64_t base{};
    if(!session_role_fingerprint(s->selection_fingerprint,session_authority_mask,bytes,&base)||
       !session_schemas_load(s->schemas,s->assets,raw_type,schema_keys.keys,schema_keys.count,s->limits,base,&s->authority_fingerprint,
          [](assets::AssetServer *server,assets::AssetHandle h,void *context){return wait_batch(server,&h,1,*static_cast<const volatile sig_atomic_t **>(context));},&stop))return fail();
    session_schema_keys_destroy(&schema_keys);
    const assets::AssetLoader loaders[]{content_asset_loader(&s->limits),match_config_loader(),
        economy_content_asset_loader(&s->limits),environment_config_loader()};
    static_assert(sizeof(loaders)/sizeof(*loaders)==authority_count);
    assets::AssetTypeId types[authority_count]{};
    assets::AssetHandle handles[authority_count]{};
    for(uint32_t i=0;i<authority_count;++i)
        if(assets::asset_register(s->assets,loaders[i],&types[i])!=assets::ASSET_OK)return fail();

    // Decode the very bytes fingerprinted, not a second filesystem read.
    for(uint32_t i=0;i<authority_count;++i){
        const auto *r=static_cast<const assets::RawBytes *>(assets::asset_get(s->assets,raw[i],raw_type));
        if(!r||assets::asset_request_memory(s->assets,types[i],paths[i],0,r->bytes,r->size,&handles[i])!=assets::ASSET_OK)return fail();
        if(!i)s->content_handle=handles[i];
    }
    if(!wait_batch(s->assets,handles,authority_count,stop))return fail();
    for(auto h:raw)if(assets::asset_release(s->assets,h)!=assets::ASSET_OK)return fail();
    const auto *content=static_cast<const Content *>(assets::asset_get(s->assets,handles[0],types[0]));
    const auto *config=static_cast<const MatchConfig *>(assets::asset_get(s->assets,handles[1],types[1]));
    const auto *economy=static_cast<const EconomyContent *>(assets::asset_get(s->assets,handles[2],types[2]));
    const auto *weather=static_cast<const EnvironmentConfig *>(assets::asset_get(s->assets,handles[3],types[3]));
    if(!content||!config||!economy||!weather||*stop)return fail();
    if(content->generation_version!=expected_generation||content->generation_seed!=s->limits.seed_override){
        fprintf(stderr,"Decoded map generation identity does not match session selection\n");return fail();
    }
    char error[512]{};
    if(o.load_save){
        const auto result=match_load_file(&s->match,o.load_save,s->authority_fingerprint,o.save_limits,content,economy,weather,*config);
        if(result!=MATCH_SAVE_OK){fprintf(stderr,"HEADLESS_LOAD_REJECTED: %s (%u)\n",match_save_status_name(result),unsigned(result));return fail();}
    }else s->match=match_create(content,economy,weather,*config,{},error,sizeof(error));
    if(!s->match){fprintf(stderr,"Headless MatchRuntime: %s\n",error);return fail();}
    return true;
}
} // namespace veingine::examples::veinbash::server
