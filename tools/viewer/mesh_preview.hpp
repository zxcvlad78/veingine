#pragma once
#include "preview.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/post.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/animation/rig.hpp"
namespace veingine::tools::viewer {
struct MeshPreview {
    renderer3d::MeshAssetSettings settings{graphics::BufferUsage::immutable};
    ecs::EcsWorld *world{};
    renderer3d::RenderComponents ids{};
    ecs::EcsEntity subject{};
    scene::Hierarchy *hierarchy{};
    renderer3d::RenderScratch *scratch{};
    renderer3d::LitProgram program{};
    renderer3d::PostPass *post{};
    graphics::RenderTarget hdr{},display{};
    float yaw{},pitch{},zoom{1};
    assets::AssetServer *server{};
    assets::AssetTypeId mesh_type{},palette_type{},material_type{};
    assets::AssetHandle current_mesh{},palette{},pending_palette{};
    const char *active_rig_key{},*pending_rig_key{}; // immutable mounted TOC
    uint32_t clip{};
    double time{};
    animation::Sample sample{};
    bool playing{};
    char rig_message[128]{};
};
bool mesh_preview_create(MeshPreview *,assets::AssetServer *,assets::AssetTypeId texture_type,PreviewType *rigid,PreviewType *skinned,graphics::RenderError *);
void mesh_preview_destroy(MeshPreview *);
void mesh_preview_reset(MeshPreview &);
bool mesh_preview_orbit(MeshPreview &,float,float,float);
PreviewResult mesh_preview_draw(MeshPreview &,assets::AssetHandle mesh,const renderer3d::Mesh3D *,
                                assets::AssetHandle material,PreviewImage *);
// Rig path is an explicit canonical key in the current mounted package.
void mesh_preview_attach(MeshPreview &,const char *key);
void mesh_preview_step_clip(MeshPreview &,Preview &,int direction);
void mesh_preview_toggle(MeshPreview &);
void mesh_preview_tick(MeshPreview &,Preview &,double delta_seconds,bool visible);
const renderer3d::SkinPalette *mesh_preview_palette(const MeshPreview &);
}
