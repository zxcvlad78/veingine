#include "veingine/assets/kinds.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::assets {
namespace {
struct Entry {const char *kind;AssetTypeId type;};
int compare(const void *a,const void *b){
    return strcmp(static_cast<const Entry *>(a)->kind,static_cast<const Entry *>(b)->kind);
}
}
struct AssetKindCatalog {
    AssetServer *server;
    Entry *entries;
    uint32_t count;
    size_t max_key_length,bytes;
};
bool asset_kind_key_valid(const char *key,size_t size){
    if(!key||!size)return false;
    for(size_t i=0;i<size;++i){
        const char c=key[i];
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))
            return false;
    }
    return true;
}
AssetStatus asset_kind_catalog_create(AssetServer *server,const AssetKindBinding *bindings,uint32_t count,
                                      size_t max_key_bytes,AssetKindCatalog **out){
    if(!server||!out||*out||!bindings||!count||!max_key_bytes)return ASSET_INVALID;
    if(size_t(count)>(SIZE_MAX-sizeof(AssetKindCatalog))/sizeof(Entry))return ASSET_LIMIT;
    const size_t base=sizeof(AssetKindCatalog)+size_t(count)*sizeof(Entry);
    size_t keys=0,max_length=0;
    for(uint32_t i=0;i<count;++i){
        const auto &b=bindings[i];
        if(!b.kind||!asset_type_matches_context(server,b.type,b.type_tag,b.loader_context))return ASSET_INVALID;
        const size_t remaining=max_key_bytes-keys;
        const size_t length=strnlen(b.kind,remaining);
        if(length==remaining||length>=SIZE_MAX-base-keys)return ASSET_LIMIT;
        if(!asset_kind_key_valid(b.kind,length))return ASSET_INVALID;
        keys+=length+1;
        if(length>max_length)max_length=length;
    }
    auto *c=static_cast<AssetKindCatalog *>(malloc(base+keys));
    if(!c)return ASSET_MEMORY;
    auto *entries=reinterpret_cast<Entry *>(c+1);
    auto *dest=reinterpret_cast<char *>(entries+count);
    *c={server,entries,count,max_length,base+keys};
    for(uint32_t i=0;i<count;++i){
        const size_t bytes=strlen(bindings[i].kind)+1;
        memcpy(dest,bindings[i].kind,bytes);
        entries[i]={dest,bindings[i].type};
        dest+=bytes;
    }
    qsort(entries,count,sizeof(Entry),compare);
    for(uint32_t i=1;i<count;++i){
        if(!strcmp(entries[i-1].kind,entries[i].kind)){free(c);return ASSET_INVALID;}
    }
    *out=c;return ASSET_OK;
}
void asset_kind_catalog_destroy(AssetKindCatalog *c){free(c);}
AssetServer *asset_kind_catalog_server(const AssetKindCatalog *c){return c?c->server:nullptr;}
size_t asset_kind_catalog_allocated_bytes(const AssetKindCatalog *c){return c?c->bytes:0;}
AssetTypeId asset_kind_catalog_find(const AssetKindCatalog *c,const char *kind){
    if(!c||!kind)return {};
    const size_t n=strnlen(kind,c->max_key_length+1);
    if(n>c->max_key_length||!asset_kind_key_valid(kind,n))return {};
    uint32_t lo=0,hi=c->count;
    while(lo<hi){
        const uint32_t mid=lo+(hi-lo)/2;
        if(strcmp(c->entries[mid].kind,kind)<0)lo=mid+1;else hi=mid;
    }
    return lo<c->count&&!strcmp(c->entries[lo].kind,kind)?c->entries[lo].type:AssetTypeId{};
}
} // namespace veingine::assets
