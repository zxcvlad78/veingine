#include "veingine/schema/asset_reference.hpp"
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
}
AssetReferenceResult asset_reference_request(const assets::AssetKindCatalog *catalog,const Property &p,
    const char *path,uint64_t variant,AssetReferenceLease *out,assets::AssetTypeId required){
    if(!out||!empty_lease(*out))return error(Status::invalid_lease);
    assets::AssetTypeId type{};
    const auto resolved=resolve(catalog,p,path,required,&type);
    if(resolved.status!=Status::ok)return resolved;
    assets::AssetHandle handle{};
    const auto status=assets::asset_request(assets::asset_kind_catalog_server(catalog),type,path,variant,&handle);
    if(status!=assets::ASSET_OK)return error(Status::request_failed,status);
    *out={handle,type};return {};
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
assets::AssetStatus asset_reference_release(const assets::AssetKindCatalog *catalog,AssetReferenceLease *lease){
    auto *server=assets::asset_kind_catalog_server(catalog);
    if(!server||!lease)return assets::ASSET_INVALID;
    if(empty_lease(*lease))return assets::ASSET_OK;
    const auto released=assets::asset_release_typed(server,lease->handle,lease->type);
    if(released==assets::ASSET_OK)*lease={};
    return released;
}
} // namespace veingine::schema
