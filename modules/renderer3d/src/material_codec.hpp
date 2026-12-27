#pragma once
#include "veingine/renderer3d/material_definition.hpp"
namespace veingine::renderer3d::detail {
inline constexpr size_t material_prefix_bytes=(3+9)*sizeof(uint32_t);
inline constexpr size_t material_handle_bytes=pbr_material_map_count*4*sizeof(uint32_t);
inline constexpr size_t material_tail_bytes=(3+11+4*8+8+7+4)*sizeof(uint32_t);
inline constexpr size_t material_factor_bytes=material_prefix_bytes+material_tail_bytes;
inline constexpr size_t material_runtime_bytes=material_factor_bytes+material_handle_bytes;
inline constexpr assets::AssetHandle PbrMaterialAsset::* material_handles[]{
    &PbrMaterialAsset::albedo,&PbrMaterialAsset::orm,&PbrMaterialAsset::normal,&PbrMaterialAsset::emissive_map,
    &PbrMaterialAsset::team_mask,&PbrMaterialAsset::layer_albedo,&PbrMaterialAsset::layer_orm,
    &PbrMaterialAsset::layer_normal,&PbrMaterialAsset::layer_control};
static_assert(sizeof(material_handles)/sizeof(*material_handles)==pbr_material_map_count);
inline constexpr uint32_t map_bit(PbrMaterialMap role){return uint32_t(1)<<uint32_t(role);}
PbrFactors material_draw_factors(const PbrMaterialAsset &);
bool material_parameters_valid(const PbrMaterialAsset &,uint32_t presence);
// Shared scalar codec. Runtime wire leaves its existing handle section in
// between; portable wire has the two parameter segments contiguous.
bool material_read_factors(const uint8_t *prefix,const uint8_t *tail,PbrMaterialAsset &);
void material_write_factors(uint8_t *prefix,uint8_t *tail,const PbrMaterialAsset &);
}
