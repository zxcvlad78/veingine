#pragma once
#include "mesh_preview.hpp"
#include "material_preview.hpp"
#include "atlas_preview.hpp"
#include "waveform.hpp"
#include "model.hpp"
#include "package_job.hpp"
namespace veingine::tools::viewer {
// Allocated at a stable address because AssetServer loader contexts borrow settings.
struct Mount {
    char path[package_path_capacity]{};
    assets::AssetServer *server{};
    Browser browser{};
    Preview preview{};
    graphics::TextureAssetSettings texture_settings{graphics::TextureFormat::rgba8,graphics::TextureFilter::linear};
    PreviewType types[8]{};
    MeshPreview mesh{};
    AtlasPreview atlas{};
    MaterialPreview material{};
};
Mount *mount_create(const char *,assets::AssetError *);
bool mount_enable_preview(Mount *,const MaterialPreviewKinds &,graphics::RenderError *);
void mount_destroy(Mount *);
}
