#pragma once
#include "mesh_preview.hpp"
#include "veingine/renderer3d/material_definition.hpp"
namespace veingine::tools::viewer {
// Explicit tool catalog keys; no filename inference. Command-line options
// can replace any mapping for a project using different authored names.
struct MaterialPreviewKinds {
    const char *srgb="srgb",*linear="linear",*array_srgb="array_srgb",*array_linear="array_linear";
};
struct MaterialPreview {
    MeshPreview *mesh{};
    assets::AssetKindCatalog *catalog{};
    renderer3d::PbrMaterialDefinitionLimits limits{};
    graphics::TextureAssetSettings srgb{graphics::TextureFormat::srgb8_alpha8,graphics::TextureFilter::linear};
    assets::AssetTypeId definition_type{};
    renderer3d::PbrMaterialBinding binding{};
    assets::AssetHandle sample{},runtime{};
};
bool material_preview_register(MaterialPreview *,MeshPreview *,graphics::TextureAssetSettings *,
                               assets::AssetTypeId linear,const MaterialPreviewKinds &,size_t path_limit,PreviewType *);
void material_preview_destroy(MaterialPreview *);
}
