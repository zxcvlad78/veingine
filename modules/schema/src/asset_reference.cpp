#include "veingine/schema/asset_reference.hpp"
#include "veingine/ecs/entity.hpp"
#include <string.h>

namespace veingine::schema {
namespace {
using Status=AssetReferenceStatus;
using namespace assets;
bool same_type(AssetTypeId a,AssetTypeId b){return a.owner==b.owner&&a.index==b.index;}
bool empty_type(AssetTypeId t){return !t.owner&&!t.index;}
bool empty_lease(const AssetReferenceLease &l){
    return !l.handle.owner&&!l.handle.slot&&!l.handle.generation&&empty_type(l.type);
}
AssetReferenceResult error(Status status,AssetStatus native=ASSET_INVALID){return {status,{native,0}};}
AssetReferenceResult request_admission(const AssetKindCatalog *catalog,AssetReferenceLease *out){
    if(!out||!empty_lease(*out))return error(Status::invalid_lease);
    const auto *server=asset_kind_catalog_server(catalog);
    if(!server)return error(Status::invalid_descriptor);
    return asset_server_can_mutate(server)?AssetReferenceResult{}:error(Status::request_failed,ASSET_BUSY);
}
AssetReferenceResult resolve(const AssetKindCatalog *catalog,const Property &p,const char *path,
                              AssetTypeId required,AssetTypeId *type){
    const auto *server=asset_kind_catalog_server(catalog);
    if(!server||p.type!=PropertyType::text||!p.text_capacity||!p.asset_kind||
       !asset_kind_key_valid(p.asset_kind,strlen(p.asset_kind)))return error(Status::invalid_descriptor);
    if(!property_asset_path_valid(p,path))return error(Status::invalid_path);
    // An optional unset path needs no loader, handle or server request.
    if(!*path)return error(Status::unassigned,ASSET_OK);
    const auto id=asset_kind_catalog_find(catalog,p.asset_kind);
    if(!id.index)return error(Status::unknown_kind);
    if(!empty_type(required)&&!same_type(required,id))return error(Status::type_mismatch);
    *type=id;return {};
}
AssetReferenceResult request_path(const AssetKindCatalog *catalog,const Property &p,
    const char *path,uint64_t variant,AssetReferenceLease *out,AssetTypeId required){
    AssetTypeId type{};
    const auto resolved=resolve(catalog,p,path,required,&type);
    if(resolved.status!=Status::ok)return resolved;
    assets::AssetHandle handle{};
    const auto status=assets::asset_request(assets::asset_kind_catalog_server(catalog),type,path,variant,&handle);
    if(status!=assets::ASSET_OK)return error(Status::request_failed,status);
    *out={handle,type};return {};
}
}
AssetReferenceResult asset_reference_native_admit(const assets::AssetKindCatalog *catalog,
    assets::AssetTypeId expected,const void *tag){
    const auto *server=assets::asset_kind_catalog_server(catalog);
    if(server&&!assets::asset_server_can_mutate(server))return error(Status::request_failed,assets::ASSET_BUSY);
    if(!assets::asset_type_matches(server,expected,tag))return error(Status::type_mismatch);
    return {};
}
AssetReferenceResult asset_reference_request(const assets::AssetKindCatalog *catalog,const Property &p,
    const char *path,uint64_t variant,AssetReferenceLease *out,assets::AssetTypeId required){
    const auto admission=request_admission(catalog,out);
    return admission.status==Status::ok?request_path(catalog,p,path,variant,out,required):admission;
}
AssetReferenceResult asset_reference_ready(const assets::AssetKindCatalog *catalog,const Property &p,
    const char *path,uint64_t variant,const AssetReferenceLease &lease,assets::AssetInfo *out,
    assets::AssetTypeId required){
    assets::AssetTypeId type{};
    const auto resolved=resolve(catalog,p,path,required,&type);
    if(resolved.status!=Status::ok)return resolved;
    if(!lease.handle.owner||!lease.handle.generation||!lease.type.owner||!lease.type.index)
        return error(Status::invalid_lease);
    if(!same_type(type,lease.type))return error(Status::type_mismatch);
    const auto *server=assets::asset_kind_catalog_server(catalog);
    assets::AssetInfo info{};
    const auto status=assets::asset_info(server,lease.handle,&info);
    if(status!=assets::ASSET_OK)return error(Status::stale,status);
    if(!same_type(info.type,type))return error(Status::type_mismatch);
    if(!assets::asset_matches_file_key(server,lease.handle,type,path,strlen(path),variant))return error(Status::key_mismatch);
    if(info.state==assets::ASSET_LOADING)return error(Status::waiting,assets::ASSET_BUSY);
    if(info.state==assets::ASSET_FAILED)return {Status::load_failed,info.error};
    if(info.state!=assets::ASSET_READY||!info.revision||!assets::asset_get(server,lease.handle,type))
        return error(Status::stale,assets::ASSET_STALE);
    if(out)*out=info;
    return {};
}
namespace {
const Property *reference_field(const Schema &s,uint32_t index) {
    if(!s.properties||index>=s.property_count)return nullptr;
    const auto &p=s.properties[index];
    if(p.type!=PropertyType::text||!p.asset_kind||!p.text_capacity||
       p.offset>s.storage.size||p.text_capacity>s.storage.size-p.offset)return nullptr;
    return &p;
}
const char *reference_path(const Property &p,const void *value) {
    // Null represents missing optional storage, not a dereference.
    return value?static_cast<const char *>(value)+p.offset:"";
}
AssetReferenceResult request_value(const AssetKindCatalog *catalog,const Schema &s,uint32_t property,
    const void *value,uint64_t variant,AssetReferenceLease *out,AssetTypeId required){
    const auto *p=reference_field(s,property);
    return p?request_path(catalog,*p,reference_path(*p,value),variant,out,required):
             error(Status::invalid_descriptor);
}
}
AssetReferenceResult asset_reference_request(const assets::AssetKindCatalog *catalog,const Schema &s,
    uint32_t property,const void *value,uint64_t variant,AssetReferenceLease *out,assets::AssetTypeId required) {
    const auto admission=request_admission(catalog,out);
    return admission.status==Status::ok?request_value(catalog,s,property,value,variant,out,required):admission;
}
AssetReferenceResult asset_reference_ready(const assets::AssetKindCatalog *catalog,const Schema &s,
    uint32_t property,const void *value,uint64_t variant,const AssetReferenceLease &lease,
    assets::AssetInfo *info,assets::AssetTypeId required) {
    const auto *p=reference_field(s,property);
    return p?asset_reference_ready(catalog,*p,reference_path(*p,value),variant,lease,info,required):
             error(Status::invalid_descriptor);
}
namespace {
AssetReferenceResult bound_value(const ecs::EcsWorld *world,ecs::EcsEntity entity,
                                 ComponentBinding binding,const void **out){
    if(!world||!binding.schema||
       !ecs::ecs_component_matches(world,binding.component,binding.schema->storage))
        return error(Status::invalid_descriptor);
    if(!ecs::ecs_alive(world,entity))return error(Status::stale,ASSET_STALE);
    *out=ecs::ecs_get_const(world,entity,binding.component);
    return {};
}
}
AssetReferenceResult asset_reference_request(const assets::AssetKindCatalog *catalog,const ecs::EcsWorld *world,
    ecs::EcsEntity entity,ComponentBinding binding,uint32_t property,uint64_t variant,
    AssetReferenceLease *out,assets::AssetTypeId required){
    const auto admission=request_admission(catalog,out);
    if(admission.status!=Status::ok)return admission;
    const void *value{};
    const auto result=bound_value(world,entity,binding,&value);
    if(result.status!=Status::ok)return result;
    return request_value(catalog,*binding.schema,property,value,variant,out,required);
}
AssetReferenceResult asset_reference_ready(const assets::AssetKindCatalog *catalog,const ecs::EcsWorld *world,
    ecs::EcsEntity entity,ComponentBinding binding,uint32_t property,uint64_t variant,
    const AssetReferenceLease &lease,assets::AssetInfo *info,assets::AssetTypeId required){
    const void *value{};
    const auto result=bound_value(world,entity,binding,&value);
    if(result.status!=Status::ok)return result;
    return asset_reference_ready(catalog,*binding.schema,property,value,variant,lease,info,required);
}
assets::AssetStatus asset_reference_release(const assets::AssetKindCatalog *catalog,AssetReferenceLease *lease){
    auto *server=assets::asset_kind_catalog_server(catalog);
    if(!server||!lease)return assets::ASSET_INVALID;
    if(empty_lease(*lease))return assets::ASSET_OK;
    const auto released=assets::asset_release_typed(server,lease->handle,lease->type);
    if(released==assets::ASSET_OK)*lease={};
    return released;
}
} // namespace veingine::schema
