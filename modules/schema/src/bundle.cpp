#include "veingine/schema/asset.hpp"
#include "veingine/assets/server.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::schema {
namespace a=assets;
struct PinnedSchemaFile {
    a::AssetHandle handle;
    const SchemaFile *file; // immutable while this exact pin is held
};
struct SchemaBundle {
    a::AssetServer *server;
    PinnedSchemaFile *files;
    uint32_t file_count,component_count,requirement_count;
    const Schema **components;
};
namespace {
SchemaBundle *fail(SchemaBundle *b,a::AssetError *error,a::AssetStatus status,int detail=0){
    schema_bundle_destroy(b);if(error)*error={status,detail};return nullptr;
}
}
SchemaBundle *schema_bundle_pin(a::AssetServer *server,const a::AssetHandle *files,uint32_t count,
    uint32_t max_components,size_t max_native_bytes,a::AssetError *error){
    if(!server||!files||!count||!max_components||count>max_components||
       size_t(count)>SIZE_MAX/sizeof(PinnedSchemaFile)||size_t(max_components)>SIZE_MAX/sizeof(const Schema *))
        return fail(nullptr,error,a::ASSET_INVALID);
    if(!a::asset_server_can_mutate(server))return fail(nullptr,error,a::ASSET_BUSY);
    auto *b=static_cast<SchemaBundle *>(calloc(1,sizeof(SchemaBundle)));
    if(!b)return fail(nullptr,error,a::ASSET_MEMORY);
    b->server=server;b->files=static_cast<PinnedSchemaFile *>(malloc(size_t(count)*sizeof(*b->files)));
    if(!b->files)return fail(b,error,a::ASSET_MEMORY);
    for(uint32_t i=0;i<count;++i){
        a::AssetInfo info{};
        const auto status=a::asset_info(server,files[i],&info);
        if(status!=a::ASSET_OK)return fail(b,error,status);
        if(!a::asset_type_matches(server,info.type,schema_file_asset_tag()))return fail(b,error,a::ASSET_INVALID);
        const void *payload=nullptr;
        const auto pinned=a::asset_pin_ready(server,files[i],info.type,&payload);
        if(pinned!=a::ASSET_OK)return fail(b,error,pinned);
        auto *file=static_cast<const SchemaFile *>(payload);
        b->files[b->file_count++]={files[i],file};
        uint32_t n{};if(!schema_file_data(file,&n)||!n)return fail(b,error,a::ASSET_DECODE);
        if(n>max_components-b->component_count)return fail(b,error,a::ASSET_LIMIT);
        b->component_count+=n;
        uint32_t edges{};schema_file_requirements(file,&edges);
        if(edges>UINT32_MAX-b->requirement_count)return fail(b,error,a::ASSET_LIMIT);
        b->requirement_count+=edges;
    }
    b->components=static_cast<const Schema **>(malloc(size_t(b->component_count)*sizeof(*b->components)));
    if(!b->components)return fail(b,error,a::ASSET_MEMORY);
    uint32_t at=0;
    for(uint32_t i=0;i<b->file_count;++i){
        uint32_t n{};const auto *schemas=schema_file_data(b->files[i].file,&n);
        if(!schemas||n>b->component_count-at)return fail(b,error,a::ASSET_DECODE);
        for(uint32_t j=0;j<n;++j)b->components[at++]=schemas+j;
    }
    if(at!=b->component_count)return fail(b,error,a::ASSET_DECODE);
    // Shared Registry canonicalizes and validates, no second schema index.
    auto *validation=registry_catalog(b->components,b->component_count,max_native_bytes);
    if(!validation)return fail(b,error,a::ASSET_DECODE);
    // Return stable-key order so callers can combine or inspect deterministically.
    for(uint32_t i=0;i<b->component_count;++i)b->components[i]=registry_entry(validation,i)->binding.schema;
    registry_destroy(validation);
    if(error)*error={a::ASSET_OK,0};
    return b;
}
namespace {
void free_bundle_metadata(SchemaBundle *b){if(b){free(b->components);free(b->files);free(b);}}
}
a::AssetStatus schema_bundle_destroy(SchemaBundle *b){
    if(!b)return a::ASSET_OK;
    // Once admitted on the owner thread, consume the whole bundle. A
    // foreign or reentrant caller must not lose the only pin references.
    if(!a::asset_server_can_mutate(b->server))return a::ASSET_BUSY;
    a::AssetStatus result=a::ASSET_OK;
    for(uint32_t i=b->file_count;i;--i){
        const auto status=a::asset_unpin(b->server,b->files[i-1].handle);
        if(result==a::ASSET_OK&&status!=a::ASSET_OK)result=status;
    }
    free_bundle_metadata(b);
    return result;
}
void schema_bundle_discard_after_server_destroy(SchemaBundle *b){free_bundle_metadata(b);}
const Schema *const *schema_bundle_data(const SchemaBundle *b,uint32_t *count){
    if(count)*count=b?b->component_count:0;
    return b?b->components:nullptr;
}
uint32_t schema_bundle_requirement_count(const SchemaBundle *b){return b?b->requirement_count:0;}
namespace {
template<typename F> bool visit_requirements(const SchemaBundle &b,const BundleRequirement *external,uint32_t count,F visit){
    for(uint32_t i=0;i<b.file_count;++i){
        uint32_t n{};const auto *edges=schema_file_requirements(b.files[i].file,&n);
        for(uint32_t j=0;j<n;++j)if(!visit(edges[j]))return false;
    }
    for(uint32_t j=0;j<count;++j)if(!visit(external[j]))return false;
    return true;
}
}
Registry *schema_bundle_register_combined(const SchemaBundle *b,ecs::EcsWorld *w,
    const ComponentSpec *native,uint32_t native_count,const BundleRequirement *requirements,
    uint32_t requirement_count,size_t max_native_bytes,bool permit_native_targets){
    if(!b||!w||(native_count&&!native)||(requirement_count&&!requirements)||
       b->component_count>UINT32_MAX-native_count||b->requirement_count>UINT32_MAX-requirement_count)return nullptr;
    const uint32_t count=b->component_count+native_count,edges=b->requirement_count+requirement_count;
    if(size_t(count)>SIZE_MAX/sizeof(ComponentSpec)||size_t(edges)>SIZE_MAX/sizeof(const char *))return nullptr;
    auto *specs=static_cast<ComponentSpec *>(calloc(count,sizeof(ComponentSpec)));
    auto **names=edges?static_cast<const char **>(malloc(size_t(edges)*sizeof(const char *))):nullptr;
    if(!specs||(edges&&!names)){free(specs);free(names);return nullptr;}
    // Group custom edges by source in canonical sorted component list. Native
    // specs carry their own immutable requirement names. The combined
    // Registry resolves all target keys and validates atomic world closure.
    auto source=[&](const char *key){
        if(!key)return UINT32_MAX;
        uint32_t lo=0,hi=b->component_count;
        while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(b->components[mid]->key,key)<0)lo=mid+1;else hi=mid;}
        return lo<b->component_count&&!strcmp(b->components[lo]->key,key)?lo:UINT32_MAX;
    };
    bool valid=visit_requirements(*b,requirements,requirement_count,[&](const BundleRequirement &edge){
        const auto i=source(edge.component);
        if(i==UINT32_MAX||!edge.required||(!permit_native_targets&&source(edge.required)==UINT32_MAX))return false;
        ++specs[i].required_count;return true;
    });
    uint32_t at=0;
    for(uint32_t i=0;valid&&i<b->component_count;++i){
        auto &spec=specs[i];spec.schema=b->components[i];spec.required=names?names+at:nullptr;
        at+=spec.required_count;spec.required_count=0;
    }
    if(valid&&at==edges)valid=visit_requirements(*b,requirements,requirement_count,[&](const BundleRequirement &edge){
        auto &spec=specs[source(edge.component)];names[(spec.required-names)+spec.required_count++]=edge.required;return true;
    });
    else valid=false;
    if(native_count)memcpy(specs+b->component_count,native,size_t(native_count)*sizeof(ComponentSpec));
    Registry *result=valid?registry_register(w,specs,count,max_native_bytes):nullptr;
    free(specs);free(names);return result;
}
Registry *schema_bundle_register(const SchemaBundle *b,ecs::EcsWorld *w,const BundleRequirement *requirements,
    uint32_t requirement_count,size_t max_native_bytes){
    return schema_bundle_register_combined(b,w,nullptr,0,requirements,requirement_count,max_native_bytes);
}
}
