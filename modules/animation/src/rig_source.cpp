#include "veingine/animation/rig_source.hpp"
#include "veingine/animation/asset.hpp"
#include "playback_fields.hpp"

namespace veingine::animation {
namespace {
using namespace schema;
using Status=AssetReferenceStatus;
constexpr RigSource empty_source{};
constexpr AnimationPlayer default_player{};
constexpr Property source_fields[]{
    {"path","Skeletal animation",PropertyType::text,offsetof(RigSource,path),sizeof(RigSource::path),rig_asset_kind},
    {"variant","Asset variant",PropertyType::u64,offsetof(RigSource,variant),0}};
constexpr Schema source_desc{"rig_source","Rig source",source_fields,&empty_source,
    {sizeof(RigSource),alignof(RigSource),ecs::ECS_SPARSE},uint32_t(sizeof(source_fields)/sizeof(*source_fields)),false};
constexpr Schema player_desc{"animation_player","Animation player",detail::playback_fields<AnimationPlayer>,
    &default_player,animation_player_storage,detail::playback_field_count<AnimationPlayer>,false};

}
const schema::Schema &rig_source_schema(){return source_desc;}
const schema::Schema &animation_player_schema(){return player_desc;}
schema::AssetReferenceResult rig_source_request(const assets::AssetKindCatalog *catalog,
    const RigSource &source,assets::AssetTypeId expected,schema::AssetReferenceLease *out){
    const auto result=schema::asset_reference_native_admit(catalog,expected,rig_asset_type_tag());
    if(result.status!=Status::ok)return result;
    return schema::asset_reference_request(catalog,source_desc,rig_source_path_field,&source,source.variant,out,expected);
}
schema::AssetReferenceResult rig_source_bind(const assets::AssetKindCatalog *catalog,
    const RigSource &source,assets::AssetTypeId expected,const schema::AssetReferenceLease &lease,
    AnimationPlayer *player){
    const auto admission=schema::asset_reference_native_admit(catalog,expected,rig_asset_type_tag());
    if(admission.status!=Status::ok)return admission;
    if(!player)return {Status::invalid_descriptor,{assets::ASSET_INVALID,0}};
    const auto result=schema::asset_reference_ready(catalog,source_desc,rig_source_path_field,&source,source.variant,lease,nullptr,expected);
    if(result.status!=Status::ok)return result;
    AnimationPlayer next=*player;next.rig=lease.handle;
    if(!animation_player_update(&next,assets::asset_kind_catalog_server(catalog),expected,0))
        return {Status::incompatible_payload,{assets::ASSET_INVALID,0}};
    *player=next;return {};
}
} // namespace veingine::animation
