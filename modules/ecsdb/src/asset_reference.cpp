#include "veingine/ecsdb/asset_reference.hpp"

namespace veingine::ecsdb {
namespace {
constexpr schema::AssetReferenceResult invalid{schema::AssetReferenceStatus::invalid_descriptor,{assets::ASSET_INVALID,0}};
}
schema::AssetReferenceResult entity_asset_reference_request(const Database *db,ecs::EcsEntity entity,
    uint32_t index,uint32_t property,const assets::AssetKindCatalog *catalog,uint64_t variant,
    schema::AssetReferenceLease *lease,assets::AssetTypeId required) {
    const auto *binding=database_binding(db,index);
    return binding?schema::asset_reference_request(catalog,schema::registry_world(db),entity,*binding,
                                                    property,variant,lease,required):invalid;
}
schema::AssetReferenceResult entity_asset_reference_ready(const Database *db,ecs::EcsEntity entity,
    uint32_t index,uint32_t property,const assets::AssetKindCatalog *catalog,uint64_t variant,
    const schema::AssetReferenceLease &lease,assets::AssetInfo *info,assets::AssetTypeId required) {
    const auto *binding=database_binding(db,index);
    return binding?schema::asset_reference_ready(catalog,schema::registry_world(db),entity,*binding,
                                                  property,variant,lease,info,required):invalid;
}
} // namespace veingine::ecsdb
