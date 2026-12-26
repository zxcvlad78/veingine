#include "veingine/animation/atlas_source.hpp"
#include "playback_fields.hpp"

namespace veingine::animation {
namespace {
using namespace schema;
using Status=AssetReferenceStatus;
constexpr uint32_t path_field=0;
constexpr AtlasSource empty_source{};
constexpr AtlasPlayer default_player{};
constexpr Property source_fields[]{
    {"path","Atlas animation",PropertyType::text,offsetof(AtlasSource,path),sizeof(AtlasSource::path),atlas_asset_kind},
    {"variant","Asset variant",PropertyType::u64,offsetof(AtlasSource,variant),0}};
constexpr Schema source_desc{"atlas_source","Atlas source",source_fields,&empty_source,
    {sizeof(AtlasSource),alignof(AtlasSource),ecs::ECS_SPARSE},uint32_t(sizeof(source_fields)/sizeof(*source_fields)),false};
constexpr Schema player_desc{"atlas_player","Atlas player",detail::playback_fields<AtlasPlayer>,&default_player,
    atlas_player_storage,detail::playback_field_count<AtlasPlayer>,false};

}
const schema::Schema &atlas_source_schema(){return source_desc;}
const schema::Schema &atlas_player_schema(){return player_desc;}
schema::AssetReferenceResult atlas_source_request(const assets::AssetKindCatalog *catalog,
    const AtlasSource &source,assets::AssetTypeId expected,schema::AssetReferenceLease *out){
    const auto result=schema::asset_reference_native_admit(catalog,expected,atlas_asset_type_tag());
    if(result.status!=Status::ok)return result;
    return schema::asset_reference_request(catalog,source_desc,path_field,&source,source.variant,out,expected);
}
schema::AssetReferenceResult atlas_source_bind(const assets::AssetKindCatalog *catalog,
    const AtlasSource &source,assets::AssetTypeId expected,const schema::AssetReferenceLease &lease,
    AtlasPlayer *player){
    const auto admission=schema::asset_reference_native_admit(catalog,expected,atlas_asset_type_tag());
    if(admission.status!=Status::ok)return admission;
    if(!player)return {Status::invalid_descriptor,{assets::ASSET_INVALID,0}};
    const auto result=schema::asset_reference_ready(catalog,source_desc,path_field,&source,source.variant,lease,nullptr,expected);
    if(result.status!=Status::ok)return result;
    AtlasPlayer candidate=*player;
    candidate.atlas=lease.handle;
    if(!atlas_player_update(&candidate,assets::asset_kind_catalog_server(catalog),expected,0))
        return {Status::incompatible_payload,{assets::ASSET_INVALID,0}};
    *player=candidate;
    return {};
}
} // namespace veingine::animation
