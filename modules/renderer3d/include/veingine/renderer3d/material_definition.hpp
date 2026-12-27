#pragma once
#include "veingine/renderer3d/material.hpp"
#include "veingine/schema/asset_reference.hpp"

namespace veingine::renderer3d {
// Intrinsic shader roles, independent of any particular authoring project.
// Each authored reference explicitly names a catalog kind and canonical key
// (never a filename-derived type or a serialized AssetHandle).
enum class PbrMaterialMap : uint32_t {
    albedo,orm,normal,emissive,team_mask,layer_albedo,layer_orm,layer_normal,layer_control,count
};
inline constexpr uint32_t pbr_material_map_count=uint32_t(PbrMaterialMap::count);
struct PbrMaterialReference {
    const char *kind{},*path{};
    uint64_t variant{};
};
// Caller-owned input/view. parameters is the shared native scalar layout:
// every runtime handle must be empty; presence comes only from references.
// A loaded definition keeps the compact factor block and strings, not a
// second resident PbrMaterialAsset. No runtime handle is stored on disk.
struct PbrMaterialDefinitionSource {
    PbrMaterialAsset parameters{};
    PbrMaterialReference references[pbr_material_map_count]{};
};
struct PbrMaterialDefinitionLimits {size_t max_kind_bytes,max_path_bytes;}; // include NUL
struct PbrMaterialDefinition;
const void *pbr_material_definition_type_tag();
assets::AssetLoader pbr_material_definition_loader(PbrMaterialDefinitionLimits *);
size_t pbr_material_definition_size(const PbrMaterialDefinitionSource &,const PbrMaterialDefinitionLimits &);
bool pbr_material_definition_encode(void *,size_t,const PbrMaterialDefinitionSource &,const PbrMaterialDefinitionLimits &);
// Borrowed references live only as long as the immutable definition payload.
// Output untouched on failure; no renderer/GPU work.
bool pbr_material_definition_view(const PbrMaterialDefinition *,PbrMaterialDefinitionSource *);

// Explicit owner-thread candidate. The definition is pinned and every
// assigned texture has an ordinary typed AssetServer lease; no callback
// performs recursive asset requests. Caller owns the record and must keep
// catalog/server alive; don't copy a live binding. Keep binding alive until
// all derived runtime material assets/entities are released.
struct PbrMaterialBinding {
    const assets::AssetKindCatalog *catalog{};
    assets::AssetHandle source{};
    assets::AssetTypeId source_type{};
    const PbrMaterialDefinition *definition{};
    uint64_t revision{};
    schema::AssetReferenceLease leases[pbr_material_map_count]{};
};
struct PbrMaterialBindingResult {
    schema::AssetReferenceResult reference{};
    uint32_t slot=pbr_material_map_count; // count = definition or aggregate validation
};
// Empty out required. Admission validates all mappings before requesting
// dependencies; on failure releases candidate references/pin, out unchanged.
PbrMaterialBindingResult pbr_material_binding_begin(const assets::AssetKindCatalog *,assets::AssetHandle,
                                                    assets::AssetTypeId,PbrMaterialBinding *out);
// Read-only phase (owner or existing immutable read scope). No allocations;
// wait/payload mismatch/stale leaves out untouched. Success yields runtime
// memory descriptor for the existing renderer/AssetServer material encoder.
PbrMaterialBindingResult pbr_material_binding_read(const PbrMaterialBinding &,PbrMaterialAsset *out);
// After owner admission release every valid dependency in reverse order
// then definition pin, consuming the binding even on an individual error.
// BUSY leaves the binding intact for retry.
assets::AssetStatus pbr_material_binding_release(PbrMaterialBinding *);
}
