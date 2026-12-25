#include "client/ui/session_selection.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::client {
namespace {
SessionResolveStatus resolve(SessionSelection &s){
    uint32_t count=0;for(uint32_t i=0;i<s.catalog->mod_count;++i)if(s.selected[i])s.keys[count++]=s.catalog->mods[i].key;
    const auto *previous=s.resolved.map;const auto seed=s.resolved.seed;
    const auto status=session_resolve(*s.catalog,s.catalog->maps[s.map_index].key,s.keys,count,s.states,s.remaining,s.ordered,s.catalog->mod_count,&s.resolved);
    if(status==SESSION_RESOLVE_OK&&previous==s.resolved.map&&previous->generation_version)
        session_set_seed(s.resolved,seed);
    return status;
}
}
bool session_selection_open(SessionSelection &s,const SessionCatalog &c){
    if(s.catalog||!c.map_count)return false;
    s.catalog=&c;
    if(c.mod_count){
        const auto n=c.mod_count;
        s.keys=static_cast<const char **>(calloc(n,sizeof(*s.keys)));
        s.ordered=static_cast<const SessionMod **>(calloc(n,sizeof(*s.ordered)));
        s.remaining=static_cast<uint32_t *>(calloc(n,sizeof(*s.remaining)));
        s.selected=static_cast<uint8_t *>(calloc(n,sizeof(*s.selected)));
        s.states=static_cast<uint8_t *>(calloc(n,sizeof(*s.states)));
        if(!s.keys||!s.ordered||!s.remaining||!s.selected||!s.states){session_selection_close(s);return false;}
    }
    if(resolve(s)==SESSION_RESOLVE_OK)return true;
    session_selection_close(s);return false;
}
void session_selection_close(SessionSelection &s){
    free(s.keys);free(s.ordered);free(s.remaining);free(s.selected);free(s.states);s={};
}
SessionResolveStatus session_selection_map(SessionSelection &s,uint32_t index){
    if(!s.catalog||index>=s.catalog->map_count)return SESSION_RESOLVE_INVALID;
    const auto previous=s.map_index;s.map_index=index;const auto result=resolve(s);
    if(result!=SESSION_RESOLVE_OK){s.map_index=previous;if(resolve(s)!=SESSION_RESOLVE_OK)return SESSION_RESOLVE_INVALID;}
    return result;
}
SessionResolveStatus session_selection_toggle(SessionSelection &s,uint32_t index){
    if(!s.catalog||index>=s.catalog->mod_count)return SESSION_RESOLVE_INVALID;
    s.selected[index]^=1;const auto result=resolve(s);
    if(result!=SESSION_RESOLVE_OK){s.selected[index]^=1;if(resolve(s)!=SESSION_RESOLVE_OK)return SESSION_RESOLVE_INVALID;}
    return result;
}
SessionModChoice session_selection_choice(const SessionSelection &s,uint32_t index){
    if(!s.catalog||index>=s.catalog->mod_count)return SessionModChoice::disabled;
    if(s.selected[index])return SessionModChoice::explicit_enabled;
    return s.states[index]==2?SessionModChoice::dependency:SessionModChoice::disabled;
}
void session_launch_close(SessionLaunchPaths &s){free(s.mod_keys);s.mod_keys=nullptr;s.mod_count=0;free(s.schema_keys);s.schema_keys=nullptr;s.schema_count=0;}
bool session_selection_restore(SessionSelection &s,const SessionLaunchPaths &storage,const RunOptions &o){
    if(!s.catalog)return false;
    bool found=false;for(uint32_t i=0;i<s.catalog->map_count;++i)if(!strcmp(s.catalog->maps[i].key,storage.map)){
        found=session_selection_map(s,i)==SESSION_RESOLVE_OK;break;
    }
    if(!found)return false;
    const char *key=storage.mod_keys;
    for(uint32_t n=0;n<storage.mod_count;++n){
        bool enabled=false;for(uint32_t i=0;i<s.catalog->mod_count;++i)if(!strcmp(s.catalog->mods[i].key,key)){
            enabled=session_selection_toggle(s,i)==SESSION_RESOLVE_OK;break;
        }
        if(!enabled)return false;
        key+=strlen(key)+1;
    }
    return (!o.generation_version||session_set_seed(s.resolved,o.map_seed))&&session_selection_fingerprint(s.resolved)==o.selection_fingerprint;
}
bool session_selection_launch(const SessionSelection &s,SessionLaunchPaths &storage,RunOptions &o){
    if(!s.catalog||!s.resolved.map||strlen(s.resolved.map->key)>=sizeof(storage.map))return false;
    for(uint32_t i=0;i<SESSION_ROLE_COUNT;++i){const char *path=s.resolved.sources.paths[i];if(!path||strlen(path)>=sizeof(storage.paths[i]))return false;}
    size_t bytes=0;uint32_t count=0;
    for(uint32_t i=0;i<s.catalog->mod_count;++i)if(s.selected[i]){
        const size_t n=strlen(s.catalog->mods[i].key)+1;if(n>SIZE_MAX-bytes)return false;bytes+=n;++count;
    }
    auto *keys=bytes?static_cast<char *>(malloc(bytes)):nullptr;if(bytes&&!keys)return false;
    OwnedSessionSchemaKeys schemas{};
    if(!session_schema_keys_copy(s.resolved,&schemas)){free(keys);return false;}
    size_t at=0;for(uint32_t i=0;i<s.catalog->mod_count;++i)if(s.selected[i]){const auto *key=s.catalog->mods[i].key;const size_t n=strlen(key)+1;memcpy(keys+at,key,n);at+=n;}
    session_launch_close(storage);storage.mod_keys=keys;storage.mod_count=count;
    storage.schema_keys=schemas.keys;storage.schema_count=schemas.count;
    strcpy(storage.map,s.resolved.map->key);
    for(uint32_t i=0;i<SESSION_ROLE_COUNT;++i)strcpy(storage.paths[i],s.resolved.sources.paths[i]);
    o.scenario=storage.paths[SESSION_SCENARIO];o.match=storage.paths[SESSION_MATCH];o.economy=storage.paths[SESSION_ECONOMY];
    o.visuals=storage.paths[SESSION_VISUALS];o.environment=storage.paths[SESSION_ENVIRONMENT];o.view=storage.paths[SESSION_CLIENT];
    o.audio=storage.paths[SESSION_AUDIO];o.impact_fx=storage.paths[SESSION_IMPACT_FX];
    o.selection_fingerprint=session_selection_fingerprint(s.resolved);
    o.schema_keys=storage.schema_keys;o.schema_count=storage.schema_count;
    o.generation_version=s.resolved.map->generation_version;o.map_seed=s.resolved.seed;o.inventory_profile=s.resolved.inventory_profile;
    return true;
}
}
