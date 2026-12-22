#include "veingine/renderer3d/asset.hpp"
#include "veingine/assets/binary.hpp"
#include <limits.h>
#include <math.h>
#include <string.h>
namespace veingine::renderer3d {
static_assert(sizeof(Vertex3D) == 9 * sizeof(float));
static_assert(sizeof(TexturedVertex3D) == 11 * sizeof(float));
size_t mesh_asset_size(size_t count, unsigned frames, size_t indices, bool textured) {
    const size_t stride = textured ? sizeof(TexturedVertex3D) : sizeof(Vertex3D);
    if (!count || !frames || count > INT_MAX || indices > INT_MAX || count > SIZE_MAX / frames ||
        count * frames > (size_t(PTRDIFF_MAX) - 16) / stride)
        return 0;
    size_t n = 16 + count * frames * stride;
    if (indices > (size_t(PTRDIFF_MAX) - n) / 4)
        return 0;
    return n + indices * 4;
}
bool mesh_asset_encode(void *output, size_t capacity, const void *vertices, size_t count, unsigned frames,
                       const uint32_t *indices, size_t index_count, bool textured) {
    const size_t n = mesh_asset_size(count, frames, index_count, textured);
    if (!n || !output || !vertices || capacity < n || (index_count && !indices))
        return false;
    auto *p = static_cast<uint8_t *>(output);
    assets::write_u32_le(p, uint32_t(count));
    assets::write_u32_le(p + 4, frames);
    assets::write_u32_le(p + 8, uint32_t(index_count));
    assets::write_u32_le(p + 12, textured ? 1 : 0);
    p += 16;
    size_t scalars = count * frames * (textured ? 11 : 9);
    auto *data = static_cast<const uint8_t *>(vertices);
    for (size_t i = 0; i < scalars; ++i) {
        float v{};
        memcpy(&v, data + i * sizeof(float), sizeof(v));
        if (!isfinite(v))
            return false;
        assets::write_f32_le(p, v);
        p += 4;
    }
    for (size_t i = 0; i < index_count; ++i) {
        if (indices[i] >= count)
            return false;
        assets::write_u32_le(p, indices[i]);
        p += 4;
    }
    return true;
}
namespace {
struct Decoded {
    uint32_t count, frames, index_count;
    bool textured;
    const void *vertices;
    const uint32_t *indices;
};
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    if (in.size < 16 || !in.bytes)
        return {assets::ASSET_DECODE, 0};
    uint32_t count = assets::read_u32_le(in.bytes), frames = assets::read_u32_le(in.bytes + 4),
             indices = assets::read_u32_le(in.bytes + 8), layout = assets::read_u32_le(in.bytes + 12);
    if (layout > 1 || mesh_asset_size(count, frames, indices, layout != 0) != in.size)
        return {assets::ASSET_DECODE, 0};
    size_t scalar_count = size_t(count) * frames * (layout ? 11 : 9);
    auto *d = static_cast<Decoded *>(assets::asset_allocate(arena, sizeof(Decoded), alignof(Decoded)));
    if (!d)
        return {assets::asset_allocation_status(arena), 0};
    auto *verts =
        static_cast<float *>(assets::asset_allocate(arena, scalar_count * sizeof(float), alignof(float)));
    if (!verts)
        return {assets::asset_allocation_status(arena), 0};
    auto *idx =
        indices
            ? static_cast<uint32_t *>(assets::asset_allocate(arena, size_t(indices) * 4, alignof(uint32_t)))
            : nullptr;
    if (indices && !idx)
        return {assets::asset_allocation_status(arena), 0};
    const uint8_t *p = in.bytes + 16;
    for (size_t i = 0; i < scalar_count; ++i) {
        verts[i] = assets::read_f32_le(p);
        p += 4;
        if (!isfinite(verts[i]))
            return {assets::ASSET_DECODE, 0};
    }
    for (uint32_t i = 0; i < indices; ++i) {
        idx[i] = assets::read_u32_le(p);
        p += 4;
        if (idx[i] >= count)
            return {assets::ASSET_DECODE, 0};
    }
    *d = {count, frames, indices, layout != 0, verts, idx};
    *out = d;
    return {assets::ASSET_OK, 0};
}
assets::AssetError finalize(const void *data, assets::AssetArena *arena, void *opaque, void **out) {
    if (!opaque)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const Decoded *>(data);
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
    return {ok ? assets::ASSET_OK : assets::ASSET_FINALIZE, 0};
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
} // namespace veingine::renderer3d
