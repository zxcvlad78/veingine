#include "content/session_catalog.hpp"
#include "content/content.hpp"
#include "content/lua_read.hpp"
#include "content/text.hpp"
#include "veingine/script/native.hpp"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using namespace lua_read;
constexpr size_t mib=1024u*1024u,source_limit=2*mib;
constexpr const char *role_keys[]{"scenario","match","economy","visuals","environment","client","audio","impact_fx"};
static_assert(sizeof(role_keys)/sizeof(*role_keys)==SESSION_ROLE_COUNT);
struct Parse {assets::AssetArena *arena;SessionCatalog *catalog;bool assigned;};
template<typename T>T *allocate(lua_State *l,Parse &p,uint32_t count){
    if(!count)return nullptr;
    require(l,size_t(count)<=SIZE_MAX/sizeof(T),"catalog allocation overflow");
    auto *v=static_cast<T *>(assets::asset_allocate(p.arena,size_t(count)*sizeof(T),alignof(T)));
    require(l,v!=nullptr,"catalog allocation failed");return v;
}
const char *string_value(lua_State *l,Parse &p,int index,bool path,bool key){
    require(l,lua_type(l,index)==LUA_TSTRING,"expected catalog text");
    size_t n{};const char *s=lua_tolstring(l,index,&n);
    require(l,s&&n&&n<=1023&&!memchr(s,0,n)&&
        (path?path_valid(s,n):key?key_valid(s,n):text_valid(s,n)),"invalid catalog text/key/path");
    auto *copy=allocate<char>(l,p,uint32_t(n+1));memcpy(copy,s,n+1);return copy;
}
const char *read_text(lua_State *l,Parse &p,int table,const char *field_name,bool key){
    field(l,table,field_name);const auto *v=string_value(l,p,-1,false,key);lua_pop(l,1);return v;
}
SessionInventoryProfile read_inventory_profile(lua_State *l,int table){
    field(l,table,"inventory_profile");SessionInventoryProfile result{};
    if(!lua_isnil(l,-1)){
        require(l,lua_type(l,-1)==LUA_TSTRING,"inventory profile must be text");
        size_t n{};const char *name=lua_tolstring(l,-1,&n);
        if(n==8&&!memcmp(name,"physical",8))result=SessionInventoryProfile::physical;
        else if(n==4&&!memcmp(name,"grid",4))result=SessionInventoryProfile::grid;
        else require(l,n==6&&!memcmp(name,"legacy",6),"invalid inventory profile");
    }
    lua_pop(l,1);return result;
}
SessionVersion read_version(lua_State *l,int table){
    field(l,table,"version");require(l,lua_istable(l,-1),"version table");const int t=lua_gettop(l);
    keys(l,t,{"major","minor","patch"});
    SessionVersion v{uint32_t(integer(l,t,"major",0,UINT32_MAX)),uint32_t(integer(l,t,"minor",0,UINT32_MAX)),
        uint32_t(integer(l,t,"patch",0,UINT32_MAX))};lua_pop(l,1);return v;
}
SessionPaths read_paths(lua_State *l,Parse &p,int table,const char *name,bool all){
    field(l,table,name);require(l,lua_istable(l,-1),"source role table");const int t=lua_gettop(l);
    keys(l,t,role_keys);SessionPaths paths{};
    for(uint32_t i=0;i<SESSION_ROLE_COUNT;++i){
        field(l,t,role_keys[i]);
        if(!lua_isnil(l,-1)||all)paths.paths[i]=string_value(l,p,-1,true,false);
        lua_pop(l,1);
    }
    lua_pop(l,1);return paths;
}
uint32_t array(lua_State *l,int table,const char *name,int type){
    field(l,table,name);require(l,lua_istable(l,-1),"catalog array");
    const auto length=lua_objlen(l,-1);
    // Cold catalog work bound, in addition to the VM/arena byte caps.
    require(l,length<=4096,"catalog entry count limit");
    return dense_array(l,lua_gettop(l),length,type);
}
SessionSchemaKeys read_schemas(lua_State *l,Parse &p,int table){
    field(l,table,"schemas");
    if(lua_isnil(l,-1)){lua_pop(l,1);return {};}
    require(l,lua_istable(l,-1),"schema file key array");
    const auto length=lua_objlen(l,-1);
    require(l,length<=session_schema_file_limit,"schema file count limit");
    const auto n=dense_array(l,lua_gettop(l),length,LUA_TSTRING);
    auto **keys=allocate<const char *>(l,p,n);
    for(uint32_t i=0;i<n;++i){lua_rawgeti(l,-1,int(i+1));keys[i]=string_value(l,p,-1,true,false);lua_pop(l,1);}
    lua_pop(l,1);
    if(n)qsort(keys,n,sizeof(*keys),[](const void *a,const void *b){return strcmp(*static_cast<const char *const *>(a),*static_cast<const char *const *>(b));});
    for(uint32_t i=1;i<n;++i)require(l,strcmp(keys[i-1],keys[i]),"duplicate schema file key");
    return {keys,n};
}
template<typename T>int key_compare(const void *a,const void *b){
    return strcmp(static_cast<const T *>(a)->key,static_cast<const T *>(b)->key);
}
template<typename T>void sort_unique(lua_State *l,T *values,uint32_t count){
    if(count)qsort(values,count,sizeof(T),key_compare<T>);
    for(uint32_t i=1;i<count;++i)require(l,strcmp(values[i-1].key,values[i].key),"duplicate catalog key");
}
int parse(lua_State *l){
    auto &p=*static_cast<Parse *>(script::script_native_context(l));require(l,!p.assigned&&lua_istable(l,1),"one catalog table");
    keys(l,1,{"version","maps","mods"});require(l,integer(l,1,"version",1,1)==1,"catalog version");
    auto &c=*p.catalog;c.map_count=array(l,1,"maps",LUA_TTABLE);
    require(l,c.map_count,"at least one map");auto *maps=allocate<SessionMap>(l,p,c.map_count);c.maps=maps;
    for(uint32_t i=0;i<c.map_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"key","name","sources","generation","schemas","inventory_profile"});
        maps[i]={read_text(l,p,t,"key",true),read_text(l,p,t,"name",false),read_paths(l,p,t,"sources",true)};
        maps[i].schemas=read_schemas(l,p,t);maps[i].inventory_profile=read_inventory_profile(l,t);
        field(l,t,"generation");
        if(!lua_isnil(l,-1)){
            const int g=lua_gettop(l);keys(l,g,{"version","seed"});
            maps[i].generation_version=uint32_t(integer(l,g,"version",map_generation_version,map_generation_biome_version));
            maps[i].default_seed=uint32_t(integer(l,g,"seed",0,UINT32_MAX));
        }
        lua_pop(l,2);
    }
    lua_pop(l,1);sort_unique(l,maps,c.map_count);
    c.mod_count=array(l,1,"mods",LUA_TTABLE);auto *mods=allocate<SessionMod>(l,p,c.mod_count);c.mods=mods;
    for(uint32_t i=0;i<c.mod_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"key","name","version","dependencies","conflicts","overrides","schemas","inventory_profile"});
        auto &m=mods[i];m={};m.key=read_text(l,p,t,"key",true);m.name=read_text(l,p,t,"name",false);m.version=read_version(l,t);
        m.overrides=read_paths(l,p,t,"overrides",false);m.schemas=read_schemas(l,p,t);m.inventory_profile=read_inventory_profile(l,t);
        require(l,m.inventory_profile==SessionInventoryProfile::legacy||m.overrides.paths[SESSION_SCENARIO],"inventory profile requires explicit scenario override");
        m.dependency_count=array(l,t,"dependencies",LUA_TTABLE);auto *deps=allocate<SessionDependency>(l,p,m.dependency_count);m.dependencies=deps;
        for(uint32_t j=0;j<m.dependency_count;++j){
            lua_rawgeti(l,-1,int(j+1));const int d=lua_gettop(l);keys(l,d,{"key","version"});
            deps[j]={read_text(l,p,d,"key",true),read_version(l,d)};
            require(l,strcmp(deps[j].key,m.key),"self dependency");lua_pop(l,1);
        }
        lua_pop(l,1);sort_unique(l,deps,m.dependency_count);
        m.conflict_count=array(l,t,"conflicts",LUA_TSTRING);auto *conflicts=allocate<const char *>(l,p,m.conflict_count);m.conflicts=conflicts;
        for(uint32_t j=0;j<m.conflict_count;++j){
            lua_rawgeti(l,-1,int(j+1));conflicts[j]=string_value(l,p,-1,false,true);
            require(l,strcmp(conflicts[j],m.key),"self conflict");lua_pop(l,1);
        }
        lua_pop(l,1);
        if(m.conflict_count)qsort(conflicts,m.conflict_count,sizeof(*conflicts),[](const void *a,const void *b){return strcmp(*static_cast<const char *const *>(a),*static_cast<const char *const *>(b));});
        for(uint32_t j=1;j<m.conflict_count;++j)require(l,strcmp(conflicts[j-1],conflicts[j]),"duplicate conflict");
        lua_pop(l,1);
    }
    lua_pop(l,1);sort_unique(l,mods,c.mod_count);p.assigned=true;return 0;
}
assets::AssetError decode(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out){
    if(!in.bytes||!in.size||in.size>source_limit)return {assets::ASSET_DECODE,0};
    auto *c=static_cast<SessionCatalog *>(assets::asset_allocate(arena,sizeof(SessionCatalog),alignof(SessionCatalog)));
    if(!c)return {assets::asset_allocation_status(arena),0};
    *c={};Parse p{arena,c,false};char error[256]{};
    auto *vm=script::script_create({8*mib,source_limit,1000000},error,sizeof(error));
    const bool ok=vm&&script::script_register(vm,nullptr,"session_catalog",parse,&p,error,sizeof(error))==script::SCRIPT_OK&&
        script::script_load(vm,in.path,reinterpret_cast<const char *>(in.bytes),in.size,error,sizeof(error))==script::SCRIPT_OK&&p.assigned;
    script::script_destroy(vm);if(!ok){fprintf(stderr,"Session catalog: %s\n",error);return {assets::ASSET_DECODE,0};}
    *out=c;return {assets::ASSET_OK,0};
}
template<typename T>const T *find(const T *items,uint32_t n,const char *key){
    if(!key)return nullptr;
    uint32_t lo=0,hi=n;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(items[mid].key,key)<0)lo=mid+1;else hi=mid;}
    return lo<n&&!strcmp(items[lo].key,key)?items+lo:nullptr;
}
bool equal(SessionVersion a,SessionVersion b){return a.major==b.major&&a.minor==b.minor&&a.patch==b.patch;}
uint64_t hash_bytes(uint64_t h,const uint8_t *p,size_t n){
    for(size_t i=0;i<n;++i){h^=p[i];h*=UINT64_C(1099511628211);}return h;
}
uint64_t hash_number(uint64_t h,uint64_t n){
    uint8_t b[8];for(uint32_t i=0;i<8;++i)b[i]=uint8_t(n>>(i*8));return hash_bytes(h,b,8);
}
uint64_t hash_text(uint64_t h,const char *s){const size_t n=strlen(s);return hash_bytes(hash_number(h,n),reinterpret_cast<const uint8_t *>(s),n);}
}
bool session_inventory_limits(SessionInventoryProfile profile,ContentLimits &limits){
    if(profile!=SessionInventoryProfile::legacy&&profile!=SessionInventoryProfile::physical&&profile!=SessionInventoryProfile::grid)return false;
    limits.physical_inventory_profile=profile!=SessionInventoryProfile::legacy;
    limits.storage_grid_profile=profile==SessionInventoryProfile::grid;return true;
}
assets::AssetLoader session_catalog_loader(){return {decode,nullptr,nullptr,nullptr};}
const SessionMap *session_find_map(const SessionCatalog &c,const char *key){return find(c.maps,c.map_count,key);}
const SessionMod *session_find_mod(const SessionCatalog &c,const char *key){return find(c.mods,c.mod_count,key);}
SessionResolveStatus session_resolve(const SessionCatalog &c,const char *map,const char *const *selected,uint32_t count,
    uint8_t *states,uint32_t *remaining,const SessionMod **ordered,uint32_t capacity,SessionResolved *out){
    if(!out||(count&&!selected)||count>c.mod_count)return SESSION_RESOLVE_INVALID;
    if(capacity<c.mod_count||(c.mod_count&&(!states||!remaining||!ordered)))return SESSION_RESOLVE_LIMIT;
    const auto *chosen=session_find_map(c,map);if(!chosen)return SESSION_RESOLVE_MISSING;
    if(c.mod_count)memset(states,0,c.mod_count);
    uint32_t total=0;
    for(uint32_t i=0;i<count;++i){
        const auto *m=session_find_mod(c,selected[i]);if(!m)return SESSION_RESOLVE_MISSING;
        auto &state=states[m-c.mods];if(state)return SESSION_RESOLVE_INVALID;
        state=1;ordered[total++]=m;
    }
    // Breadth closure, each dependency visited once per selected manifest.
    for(uint32_t i=0;i<total;++i){
        const auto &m=*ordered[i];for(uint32_t j=0;j<m.dependency_count;++j){
            const auto &d=m.dependencies[j];const auto *dep=session_find_mod(c,d.key);
            if(!dep)return SESSION_RESOLVE_MISSING;
            if(!equal(dep->version,d.version))return SESSION_RESOLVE_VERSION;
            auto &state=states[dep-c.mods];if(!state){state=1;ordered[total++]=dep;}
        }
    }
    for(uint32_t i=0;i<total;++i){
        const auto &m=*ordered[i];remaining[&m-c.mods]=m.dependency_count;
        for(uint32_t j=0;j<m.conflict_count;++j){
            const auto *other=session_find_mod(c,m.conflicts[j]);if(other&&states[other-c.mods])return SESSION_RESOLVE_CONFLICT;
        }
    }
    SessionResolved resolved{chosen,chosen->sources,ordered,0,chosen->default_seed,chosen->inventory_profile};uint32_t replaced=0;
    // Stable ready-node ordering; each scan walks the key-sorted catalog.
    // 4096 cold nodes maximum, no recursion or per-node allocations.
    while(resolved.mod_count<total){
        bool progress=false;
        for(uint32_t i=0;i<c.mod_count;++i){
            if(states[i]!=1||remaining[i])continue;
            const auto &m=c.mods[i];
            if(m.inventory_profile!=SessionInventoryProfile::legacy){
                if(resolved.inventory_profile!=SessionInventoryProfile::legacy&&resolved.inventory_profile!=m.inventory_profile)return SESSION_RESOLVE_ROLE_CONFLICT;
                resolved.inventory_profile=m.inventory_profile;
            }
            for(uint32_t role=0;role<SESSION_ROLE_COUNT;++role)if(m.overrides.paths[role]){
                const uint32_t bit=1u<<role;if(replaced&bit)return SESSION_RESOLVE_ROLE_CONFLICT;
                replaced|=bit;resolved.sources.paths[role]=m.overrides.paths[role];
            }
            states[i]=2;ordered[resolved.mod_count++]=&m;progress=true;
            for(uint32_t j=0;j<c.mod_count;++j)if(states[j]==1&&find(c.mods[j].dependencies,c.mods[j].dependency_count,m.key)){
                if(!remaining[j])return SESSION_RESOLVE_INVALID;
                --remaining[j];
            }
            break;
        }
        if(!progress)return SESSION_RESOLVE_CYCLE;
    }
    const char *schema_keys[session_schema_file_limit];uint32_t schema_count{};
    const auto schemas=session_schema_keys(resolved,schema_keys,session_schema_file_limit,&schema_count);
    if(schemas!=SESSION_RESOLVE_OK)return schemas;
    *out=resolved;return SESSION_RESOLVE_OK;
}
SessionResolveStatus session_schema_keys(const SessionResolved &r,const char **out,uint32_t capacity,uint32_t *count){
    if(!r.map||!count||(capacity&&!out)||(r.mod_count&&!r.mods))return SESSION_RESOLVE_INVALID;
    if(capacity>session_schema_file_limit)capacity=session_schema_file_limit;
    uint32_t n=0;
    auto append=[&](SessionSchemaKeys paths){
        if(paths.count>capacity-n)return SESSION_RESOLVE_LIMIT;
        if(paths.count&&!paths.keys)return SESSION_RESOLVE_INVALID;
        for(uint32_t i=0;i<paths.count;++i){
            const auto *key=paths.keys[i];if(!key||!path_valid(key,strlen(key)))return SESSION_RESOLVE_INVALID;
            out[n++]=key;
        }
        return SESSION_RESOLVE_OK;
    };
    auto status=append(r.map->schemas);if(status!=SESSION_RESOLVE_OK)return status;
    for(uint32_t i=0;i<r.mod_count;++i){if(!r.mods[i])return SESSION_RESOLVE_INVALID;
        status=append(r.mods[i]->schemas);if(status!=SESSION_RESOLVE_OK)return status;}
    if(n)qsort(out,n,sizeof(*out),[](const void *a,const void *b){return strcmp(*static_cast<const char *const *>(a),*static_cast<const char *const *>(b));});
    for(uint32_t i=1;i<n;++i)if(!strcmp(out[i-1],out[i]))return SESSION_RESOLVE_ROLE_CONFLICT;
    *count=n;return SESSION_RESOLVE_OK;
}
bool session_schema_keys_copy(const SessionResolved &r,OwnedSessionSchemaKeys *out){
    if(!out||out->keys||out->count)return false;
    const char *keys[session_schema_file_limit];uint32_t count{};
    if(session_schema_keys(r,keys,session_schema_file_limit,&count)!=SESSION_RESOLVE_OK)return false;
    size_t bytes=size_t(count)*sizeof(const char *);
    for(uint32_t i=0;i<count;++i){const size_t n=strlen(keys[i])+1;if(n>SIZE_MAX-bytes)return false;bytes+=n;}
    auto **owned=bytes?static_cast<const char **>(malloc(bytes)):nullptr;
    if(bytes&&!owned)return false;
    if(count){auto *text=reinterpret_cast<char *>(owned+count);
        for(uint32_t i=0;i<count;++i){const size_t n=strlen(keys[i])+1;memcpy(text,keys[i],n);owned[i]=text;text+=n;}}
    *out={owned,count};return true;
}
void session_schema_keys_destroy(OwnedSessionSchemaKeys *keys){if(keys){free(keys->keys);*keys={};}}
bool session_set_seed(SessionResolved &r,uint32_t seed){
    if(!r.map||!map_generation_supported(r.map->generation_version))return false;
    r.seed=seed;return true;
}
uint64_t session_selection_fingerprint(const SessionResolved &r){
    if(!r.map)return 0;
    uint64_t h=hash_text(UINT64_C(14695981039346656037),r.map->key);h=hash_number(h,r.mod_count);
    for(uint32_t i=0;i<r.mod_count;++i){const auto &m=*r.mods[i];h=hash_text(h,m.key);h=hash_number(h,m.version.major);h=hash_number(h,m.version.minor);h=hash_number(h,m.version.patch);}
    for(uint32_t i=0;i<SESSION_ROLE_COUNT;++i)h=hash_text(h,r.sources.paths[i]);
    if(r.map->generation_version){
        h=hash_number(h,r.map->generation_version);h=hash_number(h,r.seed);
    }
    // Legacy selections retain their exact prior fingerprints and save identity.
    if(r.inventory_profile!=SessionInventoryProfile::legacy){
        if(r.inventory_profile!=SessionInventoryProfile::physical&&r.inventory_profile!=SessionInventoryProfile::grid)return 0;
        h=hash_text(h,"veinbash/inventory-profile/v1");h=hash_number(h,uint8_t(r.inventory_profile));
    }
    const char *schema_keys[session_schema_file_limit];uint32_t schema_count{};
    if(session_schema_keys(r,schema_keys,session_schema_file_limit,&schema_count)!=SESSION_RESOLVE_OK)return 0;
    if(schema_count){h=hash_text(h,"veinbash/schema-keys/v1");h=hash_number(h,schema_count);
        for(uint32_t i=0;i<schema_count;++i)h=hash_text(h,schema_keys[i]);}
    return h;
}
bool session_role_fingerprint(uint64_t h,uint32_t role_mask,const SessionSourceBytes (&sources)[SESSION_ROLE_COUNT],uint64_t *out){
    constexpr uint32_t all=(1u<<SESSION_ROLE_COUNT)-1;
    if(!h||!out||!role_mask||(role_mask&~all))return false;
    if(role_mask!=all)h=hash_number(h,role_mask);
    for(uint32_t i=0;i<SESSION_ROLE_COUNT;++i){
        const auto &s=sources[i];
        if(!(role_mask&(1u<<i))){if(s.path||s.bytes||s.size)return false;continue;}
        if(!s.path||!s.bytes||!s.size)return false;
        h=hash_bytes(hash_number(h,s.size),s.bytes,s.size);
    }
    if(!h)return false;
    *out=h;return true;
}
bool session_source_fingerprint(const SessionResolved &r,const SessionSourceBytes (&sources)[SESSION_ROLE_COUNT],uint64_t *out){
    if(!r.map||!out)return false;
    const char *schema_keys[session_schema_file_limit];uint32_t schema_count{};
    if(session_schema_keys(r,schema_keys,session_schema_file_limit,&schema_count)!=SESSION_RESOLVE_OK||schema_count)return false;
    for(uint32_t i=0;i<SESSION_ROLE_COUNT;++i)
        if(!sources[i].path||!r.sources.paths[i]||strcmp(sources[i].path,r.sources.paths[i]))return false;
    return session_role_fingerprint(session_selection_fingerprint(r),(1u<<SESSION_ROLE_COUNT)-1,sources,out);
}
uint64_t session_schema_hash_begin(uint64_t authority,uint32_t count){
    if(!authority||count>session_schema_file_limit)return 0;
    return count?hash_number(hash_text(authority,"veinbash/schema-sources/v1"),count):authority;
}
uint64_t session_schema_hash_add(uint64_t h,const SessionSourceBytes &s){
    if(!h||!s.path||!s.bytes||!s.size||!path_valid(s.path,strlen(s.path)))return 0;
    h=hash_text(h,s.path);return hash_bytes(hash_number(h,s.size),s.bytes,s.size);
}
bool session_schema_fingerprint(uint64_t authority,const SessionSourceBytes *schemas,uint32_t count,uint64_t *out){
    if(!out||(count&&!schemas))return false;
    uint64_t h=session_schema_hash_begin(authority,count);
    for(uint32_t i=0;h&&i<count;++i){
        if(i&&(!schemas[i].path||strcmp(schemas[i-1].path,schemas[i].path)>=0))return false;
        h=session_schema_hash_add(h,schemas[i]);
    }
    if(!h)return false;
    *out=h;return true;
}
}
