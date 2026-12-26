#include "veingine/level/asset_reference.hpp"
#include "document_detail.hpp"

namespace veingine::level {
namespace {
using schema::AssetReferenceStatus;
schema::AssetReferenceResult lookup(const Document *doc,ObjectId id,AssetField field,
                                     schema::ComponentBinding *binding,ecs::EcsEntity *entity) {
    const auto *descriptor=document_schema(doc,field.schema);
    if(!descriptor||field.property>=descriptor->property_count||
       !document_component_id(doc,field.schema,&binding->component))
        return {AssetReferenceStatus::invalid_descriptor,{assets::ASSET_INVALID,0}};
    if(!document_entity(doc,id,entity))
        return {AssetReferenceStatus::stale,{assets::ASSET_STALE,0}};
    binding->schema=descriptor;
    return {};
}
}
AssetField document_mesh_asset_field(){return {detail::mesh_schema,0};}
schema::AssetReferenceResult document_asset_reference_request(
    const Document *doc,ObjectId id,AssetField field,const assets::AssetKindCatalog *catalog,
    uint64_t variant,schema::AssetReferenceLease *lease,assets::AssetTypeId required) {
    const auto *server=assets::asset_kind_catalog_server(catalog);
    if(!server)return {AssetReferenceStatus::invalid_descriptor,{assets::ASSET_INVALID,0}};
    if(!assets::asset_server_can_mutate(server))
        return {AssetReferenceStatus::request_failed,{assets::ASSET_BUSY,0}};
    schema::ComponentBinding binding{};ecs::EcsEntity entity{};
    const auto result=lookup(doc,id,field,&binding,&entity);
    if(result.status!=AssetReferenceStatus::ok)return result;
    return schema::asset_reference_request(catalog,doc->state.world,entity,binding,field.property,
                                           variant,lease,required);
}
schema::AssetReferenceResult document_asset_reference_ready(
    const Document *doc,ObjectId id,AssetField field,const assets::AssetKindCatalog *catalog,
    uint64_t variant,const schema::AssetReferenceLease &lease,assets::AssetInfo *info,
    assets::AssetTypeId required) {
    schema::ComponentBinding binding{};ecs::EcsEntity entity{};
    const auto result=lookup(doc,id,field,&binding,&entity);
    if(result.status!=AssetReferenceStatus::ok)return result;
    return schema::asset_reference_ready(catalog,doc->state.world,entity,binding,field.property,
                                         variant,lease,info,required);
}
} // namespace veingine::level
