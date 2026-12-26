#include "veingine/renderer3d/skin_source.hpp"
#include "veingine/renderer3d/components.hpp"
#include "veingine/renderer3d/asset.hpp"

namespace veingine::renderer3d {
namespace {
using namespace schema;
using Status=AssetReferenceStatus;

}
schema::AssetReferenceResult skin_palette_source_request(const assets::AssetKindCatalog *catalog,
    const animation::RigSource &source,assets::AssetTypeId type,schema::AssetReferenceLease *out){
    const auto result=schema::asset_reference_native_admit(catalog,type,skin_palette_asset_type_tag());
    if(result.status!=Status::ok)return result;
    return schema::asset_reference_request(catalog,animation::rig_source_schema(),animation::rig_source_path_field,
        &source,source.variant,out,type);
}
schema::AssetReferenceResult skin_source_bind(const assets::AssetKindCatalog *cpu,
    const assets::AssetKindCatalog *gpu,const animation::RigSource &source,
    assets::AssetTypeId rig_type,const schema::AssetReferenceLease &rig,
    assets::AssetTypeId palette_type,const schema::AssetReferenceLease &palette,
    assets::AssetHandle mesh,animation::AnimationPlayer *player,SkinRenderer *skin){
    const auto admission=schema::asset_reference_native_admit(gpu,palette_type,skin_palette_asset_type_tag());
    if(admission.status!=Status::ok)return admission;
    const auto *server=assets::asset_kind_catalog_server(gpu);
    if(server!=assets::asset_kind_catalog_server(cpu))return {Status::type_mismatch,{assets::ASSET_INVALID,0}};
    if(!player||!skin)return {Status::invalid_descriptor,{assets::ASSET_INVALID,0}};
    const auto ready=schema::asset_reference_ready(gpu,animation::rig_source_schema(),animation::rig_source_path_field,
        &source,source.variant,palette,nullptr,palette_type);
    if(ready.status!=Status::ok)return ready;
    animation::AnimationPlayer next=*player;
    const auto bound=animation::rig_source_bind(cpu,source,rig_type,rig,&next);
    if(bound.status!=Status::ok)return bound;
    assets::AssetInfo info{};
    if(assets::asset_info(server,mesh,&info)!=assets::ASSET_OK||
       !assets::asset_type_matches(server,info.type,mesh_asset_type_tag()))return {Status::type_mismatch,{assets::ASSET_INVALID,0}};
    const auto *native=static_cast<const Mesh3D *>(assets::asset_get(server,mesh,info.type));
    const auto *native_palette=skin_palette_asset(server,palette.handle);
    SkinRenderer next_skin{};
    uint32_t a{},b{};
    if(!native||!native->vao||!native->layout_valid||native->frames!=1||!native_palette||!skin_renderer_sample(server,rig_type,next,palette.handle,native->skeleton,&next_skin)||
       !skin_palette_offsets(*native_palette,native->joint_count,next_skin.frame_a,next_skin.frame_b,next_skin.mix,&a,&b))
        return {Status::incompatible_payload,{assets::ASSET_INVALID,0}};
    *player=next;*skin=next_skin;return {};
}
} // namespace veingine::renderer3d
