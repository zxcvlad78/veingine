#include "veingine/renderer3d/asset.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/skinned_mesh.hpp"
#include "veingine/renderer3d/skin.hpp"
#include <string.h>

namespace veingine::renderer3d {
static_assert(sizeof(Vertex3D) == 9 * sizeof(float));
static_assert(sizeof(TexturedVertex3D) == 11 * sizeof(float));
namespace {
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    assets::MeshData *data{};
    const auto status = assets::mesh_decode_native(in, arena, &data);
    if (status.status == assets::ASSET_OK)
        *out = data;
    return status;
}
assets::AssetError decode_skinned(const assets::AssetInput &in, assets::AssetArena *arena, void *,
                                  void **out) {
    assets::SkinnedMeshData *data{};
    const auto status = assets::skinned_mesh_decode_native(in, arena, &data);
    if (status.status == assets::ASSET_OK)
        *out = data;
    return status;
}
assets::AssetError decode_file(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    assets::MeshGeometryData *data{};
    const auto status = assets::mesh_decode_geometry_file(in, arena, &data);
    if (status.status == assets::ASSET_OK)
        *out = data;
    return status;
}
assets::AssetError finalize(const void *data, assets::AssetArena *arena, void *opaque, void **out) {
    if (!data || !opaque)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const assets::MeshData *>(data);
    const auto usage = static_cast<MeshAssetSettings *>(opaque)->usage;
    if (usage != graphics::BufferUsage::immutable && usage != graphics::BufferUsage::stream)
        return {assets::ASSET_FINALIZE, 0};
    auto *m = static_cast<Mesh3D *>(assets::asset_allocate(arena, sizeof(Mesh3D), alignof(Mesh3D)));
    if (!m)
        return {assets::asset_allocation_status(arena), 0};
    *m = {};
    *out = m;
    graphics::RenderError error{};
    if (!mesh_create(m, &error))
        return {assets::ASSET_FINALIZE, 0};
    bool ok = d.textured
                  ? mesh_upload_textured(m, static_cast<const TexturedVertex3D *>(d.vertices), d.count,
                                         d.frames, d.indices, d.index_count, usage, &error)
                  : mesh_upload(m, d.vertices, d.count, d.frames, d.indices, d.index_count, usage, &error);
    if (ok) {
        memcpy(m->bounds.min, d.bounds_min, sizeof(m->bounds.min));
        memcpy(m->bounds.max, d.bounds_max, sizeof(m->bounds.max));
        m->has_bounds = true;
    }
    return {ok ? assets::ASSET_OK : assets::ASSET_FINALIZE, 0};
}
assets::AssetError finalize_skinned(const void *data, assets::AssetArena *arena, void *opaque, void **out) {
    if (!data || !opaque)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const assets::SkinnedMeshData *>(data);
    const auto usage = static_cast<MeshAssetSettings *>(opaque)->usage;
    if (usage != graphics::BufferUsage::immutable && usage != graphics::BufferUsage::stream)
        return {assets::ASSET_FINALIZE, 0};
    auto *m = static_cast<Mesh3D *>(assets::asset_allocate(arena, sizeof(Mesh3D), alignof(Mesh3D)));
    if (!m)
        return {assets::asset_allocation_status(arena), 0};
    *m = {};
    *out = m;
    graphics::RenderError error{};
    if (!mesh_create(m, &error) ||
        !mesh_upload_skinned(m, d.vertices, d.count, d.indices, d.index_count, d.joint_count, usage, &error))
        return {assets::ASSET_FINALIZE, 0};
    m->skeleton=d.layout;
    memcpy(m->bounds.min,d.bounds_min,sizeof(m->bounds.min));
    memcpy(m->bounds.max,d.bounds_max,sizeof(m->bounds.max));
    m->has_bind_bounds=true;
    if(static_cast<MeshAssetSettings *>(opaque)->skin_influence_bounds){
        if(size_t(d.joint_count)>SIZE_MAX/sizeof(SkinInfluenceBounds))return {assets::ASSET_LIMIT,0};
        auto *influence=static_cast<SkinInfluenceBounds *>(assets::asset_allocate(arena,size_t(d.joint_count)*sizeof(SkinInfluenceBounds),alignof(SkinInfluenceBounds)));
        if(!influence)return {assets::asset_allocation_status(arena),0};
        if(!skin_influence_bounds(d.vertices,d.count,d.joint_count,influence,&m->skin_weight_min,&m->skin_weight_max))
            return {assets::ASSET_FINALIZE,0};
        m->influence_bounds=influence;
    }
    // Bind-pose bounds cannot cull arbitrary animated skin; require an explicit
    // conservative MeshRenderer override until animation bounds are authored.
    return {assets::ASSET_OK, 0};
}
assets::AssetError finalize_file(const void *data, assets::AssetArena *arena, void *opaque, void **out) {
    if (!data)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const assets::MeshGeometryData *>(data);
    if (bool(d.rigid) == bool(d.skinned))
        return {assets::ASSET_FINALIZE, 0};
    return d.skinned ? finalize_skinned(d.skinned, arena, opaque, out)
                     : finalize(d.rigid, arena, opaque, out);
}
void destroy(void *p, void *) { mesh_destroy(static_cast<Mesh3D *>(p)); }
} // namespace
const void *mesh_asset_type_tag() {
    static uint8_t tag{};
    return &tag;
}
assets::AssetLoader mesh_asset_loader(MeshAssetSettings *settings) {
    return {decode, finalize, destroy, settings, mesh_asset_type_tag()};
}
assets::AssetLoader skinned_mesh_asset_loader(MeshAssetSettings *settings) {
    return {decode_skinned, finalize_skinned, destroy, settings, mesh_asset_type_tag()};
}
assets::AssetLoader mesh_file_asset_loader(MeshAssetSettings *settings) {
    return {decode_file, finalize_file, destroy, settings, mesh_asset_type_tag()};
}
} // namespace veingine::renderer3d
