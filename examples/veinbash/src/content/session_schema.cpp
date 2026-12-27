#include "content/session_schema.hpp"
#include "content/text.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
bool session_schemas_load(SessionSchemas &s,assets::AssetServer *server,assets::AssetTypeId raw_type,
    const char *const *keys,uint32_t count,ContentLimits &limits,uint64_t authority,uint64_t *fingerprint,
    SessionAssetWait wait,void *context){
    using namespace assets;
    if(!server||!asset_server_can_mutate(server)||!asset_type_matches(server,raw_type,raw_bytes_asset_tag())||!fingerprint||!wait||s.bundle||s.type.index||limits.schema_bundle||
       limits.additional_schemas||limits.additional_schema_count||!authority||count>session_schema_file_limit||(count&&!keys))return false;
    if(!count){*fingerprint=authority;return true;}
    for(uint32_t i=0;i<count;++i)if(!keys[i]||!path_valid(keys[i],strlen(keys[i]))||
        (i&&strcmp(keys[i-1],keys[i])>=0))return false;
    s.file_limits.max_components=limits.max_entries;
    s.file_limits.max_requirements=uint32_t(s.file_limits.source_bytes); // source size bounds directive count
    if(!schema::schema_file_limits_valid(s.file_limits)||
       asset_register(server,schema::schema_file_asset_loader(&s.file_limits),&s.type)!=ASSET_OK)return false;
    auto *files=static_cast<AssetHandle *>(calloc(count,sizeof(AssetHandle)));
    if(!files)return false;
    uint64_t hash=session_schema_hash_begin(authority,count);
    bool ok=hash!=0;
    for(uint32_t i=0;ok&&i<count;++i){
        AssetHandle raw{};
        ok=asset_request(server,raw_type,keys[i],0,&raw)==ASSET_OK&&wait(server,raw,context);
        if(ok){
            const auto *v=static_cast<const RawBytes *>(asset_get(server,raw,raw_type));
            if(v&&v->size<=s.file_limits.source_bytes)
                hash=session_schema_hash_add(hash,{keys[i],v->bytes,v->size});
            else hash=0;
            ok=hash&&asset_request_memory(server,s.type,keys[i],0,v->bytes,v->size,files+i)==ASSET_OK&&wait(server,files[i],context);
        }
        if(raw.generation&&asset_release(server,raw)!=ASSET_OK)ok=false;
        if(!ok)fprintf(stderr,"Schema source rejected: %s\n",keys[i]);
    }
    schema::SchemaBundle *bundle=nullptr;AssetError error{};
    if(ok){bundle=schema::schema_bundle_pin(server,files,count,limits.max_entries,limits.max_host_bytes,&error);ok=bundle!=nullptr;
        if(!ok)fprintf(stderr,"Schema bundle refused (%u, detail=%d)\n",unsigned(error.status),error.detail);}
    for(uint32_t i=0;i<count;++i)if(files[i].generation&&asset_release(server,files[i])!=ASSET_OK)ok=false;
    free(files);
    if(!ok){schema::schema_bundle_destroy(bundle);return false;}
    s.bundle=bundle;limits.schema_bundle=bundle;*fingerprint=hash;
    uint32_t components{};schema::schema_bundle_data(bundle,&components);
    printf("Session schema assets: %u files, %u components, %u requirements, exact bytes pinned.\n",count,components,schema::schema_bundle_requirement_count(bundle));
    return true;
}
assets::AssetStatus session_schemas_release(SessionSchemas &s){
    const auto status=schema::schema_bundle_destroy(s.bundle);
    if(status!=assets::ASSET_BUSY)s.bundle=nullptr;
    return status;
}
void session_schemas_discard_after_server_destroy(SessionSchemas &s){schema::schema_bundle_discard_after_server_destroy(s.bundle);s.bundle=nullptr;}
}
