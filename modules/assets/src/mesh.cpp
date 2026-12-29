#include "veingine/assets/mesh.hpp"
#include "internal.hpp"
#include "veingine/memory/byte_range.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/mesh_import.hpp"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <string.h>

namespace veingine::assets {
static_assert(sizeof(MeshVertex) == 9 * sizeof(float));
static_assert(sizeof(TexturedMeshVertex) == 11 * sizeof(float));
size_t mesh_asset_size(size_t count, unsigned frames, size_t indices, bool textured) {
    const size_t stride = textured ? sizeof(TexturedMeshVertex) : sizeof(MeshVertex);
    if (!count || !frames || count > INT_MAX || indices > INT_MAX || count > SIZE_MAX / frames ||
        count * frames > (size_t(PTRDIFF_MAX) - 16) / stride)
        return 0;
    const size_t n = 16 + count * frames * stride;
    if (indices > (size_t(PTRDIFF_MAX) - n) / 4)
        return 0;
    return n + indices * 4;
}
bool mesh_asset_encode(void *output, size_t capacity, const void *vertices, size_t count, unsigned frames,
                       const uint32_t *indices, size_t index_count, bool textured) {
    const size_t n = mesh_asset_size(count, frames, index_count, textured);
    if (!n || !output || !vertices || capacity < n || (index_count && !indices))
        return false;
    const size_t scalars = count * frames * (textured ? 11 : 9);
    const auto *data = static_cast<const uint8_t *>(vertices);
    if (!memory::disjoint(output, n, vertices, scalars * sizeof(float)) ||
        !memory::disjoint(output, n, indices, index_count * sizeof(uint32_t)))
        return false;
    // Explicit encoder/export is a cold path. Validate completely before
    // publishing bytes so malformed assets cannot leave a partial output.
    for (size_t i = 0; i < scalars; ++i) {
        float v{};
        memcpy(&v, data + i * sizeof(float), sizeof(v));
        if (!isfinite(v))
            return false;
    }
    for (size_t i = 0; i < index_count; ++i)
        if (indices[i] >= count)
            return false;
    auto *p = static_cast<uint8_t *>(output);
    write_u32_le(p, uint32_t(count));
    write_u32_le(p + 4, frames);
    write_u32_le(p + 8, uint32_t(index_count));
    write_u32_le(p + 12, textured ? 1 : 0);
    p += 16;
    for (size_t i = 0; i < scalars; ++i) {
        float v{};
        memcpy(&v, data + i * sizeof(float), sizeof(v));
        write_f32_le(p, v);
        p += 4;
    }
    for (size_t i = 0; i < index_count; ++i) {
        write_u32_le(p, indices[i]);
        p += 4;
    }
    return true;
}
namespace {
template <typename Vertex>
AssetError decode_vertices(MeshData *d, const uint8_t **bytes, size_t count, AssetArena *arena) {
    auto *vertices = static_cast<Vertex *>(asset_allocate(arena, count * sizeof(Vertex), alignof(Vertex)));
    if (!vertices)
        return {asset_allocation_status(arena), 0};
    const uint8_t *p = *bytes;
    constexpr size_t stride = sizeof(Vertex) / sizeof(float);
    for (size_t i = 0; i < count; ++i) {
        float values[stride];
        for (size_t j = 0; j < stride; ++j) {
            values[j] = read_f32_le(p);
            p += 4;
            if (!isfinite(values[j]))
                return {ASSET_DECODE, 0};
        }
        // Populate actual typed vertex storage; shared binary format asserts
        // exact scalar layouts, with no reinterpret cast of an array of floats.
        Vertex v{};
        memcpy(&v, values, sizeof(v));
        vertices[i] = v;
        for (unsigned axis = 0; axis < 3; ++axis) {
            const float value = values[axis];
            if (value < d->bounds_min[axis])
                d->bounds_min[axis] = value;
            if (value > d->bounds_max[axis])
                d->bounds_max[axis] = value;
        }
    }
    d->vertices = vertices;
    *bytes = p;
    return {ASSET_OK, 0};
}
AssetError decode_raw(const AssetInput &in, AssetArena *arena, void *, void **out) {
    MeshData *mesh{};
    const auto result = mesh_decode_native(in, arena, &mesh);
    if (result.status == ASSET_OK)
        *out = mesh;
    return result;
}
AssetError decode_file(const AssetInput &in, AssetArena *arena, void *, void **out) {
    MeshData *mesh{};
    const auto result = mesh_decode_file(in, arena, &mesh);
    if (result.status == ASSET_OK)
        *out = mesh;
    return result;
}
} // namespace
AssetError mesh_decode_native(const AssetInput &in, AssetArena *arena, MeshData **out) {
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    if (in.size < 16 || !in.bytes)
        return {ASSET_DECODE, 0};
    const uint32_t count = read_u32_le(in.bytes), frames = read_u32_le(in.bytes + 4),
                   indices = read_u32_le(in.bytes + 8), layout = read_u32_le(in.bytes + 12);
    if (layout > 1 || mesh_asset_size(count, frames, indices, layout != 0) != in.size)
        return {ASSET_DECODE, 0};
    auto *d = static_cast<MeshData *>(asset_allocate(arena, sizeof(MeshData), alignof(MeshData)));
    if (!d)
        return {asset_allocation_status(arena), 0};
    *d = {count,
          frames,
          indices,
          layout != 0,
          nullptr,
          nullptr,
          {FLT_MAX, FLT_MAX, FLT_MAX},
          {-FLT_MAX, -FLT_MAX, -FLT_MAX}};
    const uint8_t *p = in.bytes + 16;
    const size_t total = size_t(count) * frames;
    const auto result = layout ? decode_vertices<TexturedMeshVertex>(d, &p, total, arena)
                               : decode_vertices<MeshVertex>(d, &p, total, arena);
    if (result.status != ASSET_OK)
        return result;
    if (indices) {
        auto *idx = static_cast<uint32_t *>(
            asset_allocate(arena, size_t(indices) * sizeof(uint32_t), alignof(uint32_t)));
        if (!idx)
            return {asset_allocation_status(arena), 0};
        for (uint32_t i = 0; i < indices; ++i) {
            idx[i] = read_u32_le(p);
            p += 4;
            if (idx[i] >= count)
                return {ASSET_DECODE, 0};
        }
        d->indices = idx;
    }
    *out = d;
    return {ASSET_OK, 0};
}
AssetError mesh_decode_file(const AssetInput &in, AssetArena *arena, MeshData **out) {
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    switch (detail::mesh_input_format(in.path)) {
    case detail::MeshInputFormat::native:
        return mesh_decode_native(in, arena, out);
    case detail::MeshInputFormat::obj:
        return decode_obj_mesh(in, arena, out);
    case detail::MeshInputFormat::unknown:
        return {ASSET_DECODE, 0};
    }
    return {ASSET_DECODE, 0};
}
const void *mesh_source_type_tag() {
    static uint8_t tag{};
    return &tag;
}
AssetLoader mesh_source_loader(bool file_formats) {
    return {file_formats ? decode_file : decode_raw, nullptr, nullptr, nullptr, mesh_source_type_tag()};
}
} // namespace veingine::assets
