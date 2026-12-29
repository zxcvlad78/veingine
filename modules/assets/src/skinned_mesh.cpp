#include "veingine/assets/skinned_mesh.hpp"
#include "internal.hpp"
#include "veingine/memory/byte_range.hpp"
#include "veingine/assets/binary.hpp"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <string.h>

namespace veingine::assets {
namespace {
constexpr size_t header_size = 20, vertex_size = 76;
constexpr uint32_t legacy_version=1,layout_version=2;
constexpr size_t v2_header=header_size+sizeof(uint32_t);
constexpr double weight_tolerance = 1e-4;
constexpr char magic[] = "VSKM";
static_assert(sizeof(SkinnedMeshVertex) == vertex_size && offsetof(SkinnedMeshVertex, joints) == 44 &&
              offsetof(SkinnedMeshVertex, weights) == 60);
bool vertex_valid(const SkinnedMeshVertex &v, uint32_t joint_count) {
    for (float x : v.vertex.vertex.position)
        if (!isfinite(x))
            return false;
    for (float x : v.vertex.vertex.color)
        if (!isfinite(x))
            return false;
    for (float x : v.vertex.vertex.normal)
        if (!isfinite(x))
            return false;
    for (float x : v.vertex.uv)
        if (!isfinite(x))
            return false;
    double sum = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (v.joints[i] >= joint_count || !isfinite(v.weights[i]) || v.weights[i] < 0 || v.weights[i] > 1)
            return false;
        sum += v.weights[i];
    }
    return fabs(sum - 1) <= weight_tolerance;
}
void encode_vertex(uint8_t *&p, const SkinnedMeshVertex &v) {
    const auto &b = v.vertex.vertex;
    const float scalars[]{b.position[0], b.position[1],  b.position[2], b.color[0],
                          b.color[1],    b.color[2],     b.normal[0],   b.normal[1],
                          b.normal[2],   v.vertex.uv[0], v.vertex.uv[1]};
    for (float x : scalars) {
        write_f32_le(p, x);
        p += 4;
    }
    for (uint32_t x : v.joints) {
        write_u32_le(p, x);
        p += 4;
    }
    for (float x : v.weights) {
        write_f32_le(p, x);
        p += 4;
    }
}
SkinnedMeshVertex decode_vertex(const uint8_t *&p) {
    SkinnedMeshVertex v{};
    auto &b = v.vertex.vertex;
    for (float &x : b.position) {
        x = read_f32_le(p);
        p += 4;
    }
    for (float &x : b.color) {
        x = read_f32_le(p);
        p += 4;
    }
    for (float &x : b.normal) {
        x = read_f32_le(p);
        p += 4;
    }
    for (float &x : v.vertex.uv) {
        x = read_f32_le(p);
        p += 4;
    }
    for (uint32_t &x : v.joints) {
        x = read_u32_le(p);
        p += 4;
    }
    for (float &x : v.weights) {
        x = read_f32_le(p);
        p += 4;
    }
    return v;
}
AssetError decode(const AssetInput &in, AssetArena *arena, void *, void **out) {
    SkinnedMeshData *data{};
    const auto status = skinned_mesh_decode_native(in, arena, &data);
    if (status.status == ASSET_OK)
        *out = data;
    return status;
}
} // namespace
size_t skinned_mesh_asset_size(size_t count,size_t index_count,uint32_t joint_count,size_t layout_bytes) {
    if(layout_bytes>UINT32_MAX||layout_bytes>size_t(PTRDIFF_MAX)-v2_header)return 0;
    const auto header=layout_bytes?v2_header+layout_bytes:header_size;
    if (!count || !joint_count || count > INT_MAX || index_count > INT_MAX ||
        count > (size_t(PTRDIFF_MAX) - header) / vertex_size)
        return 0;
    const size_t n = header + count * vertex_size;
    if (index_count > (size_t(PTRDIFF_MAX) - n) / sizeof(uint32_t))
        return 0;
    return n + index_count * sizeof(uint32_t);
}
bool skinned_mesh_vertices_valid(const SkinnedMeshVertex *vertices, size_t count, uint32_t joint_count) {
    if (!vertices || !count || !joint_count || count > size_t(PTRDIFF_MAX) / sizeof(SkinnedMeshVertex))
        return false;
    for (size_t i = 0; i < count; ++i)
        if (!vertex_valid(vertices[i], joint_count))
            return false;
    return true;
}
bool skinned_mesh_asset_encode(void *output, size_t capacity, const SkinnedMeshVertex *vertices, size_t count,
                               const uint32_t *indices,size_t index_count,uint32_t joint_count,SkeletonLayoutWire layout) {
    const size_t size=skinned_mesh_asset_size(count,index_count,joint_count,layout.size);
    if (!size || !output || capacity < size || !vertices || (index_count && !indices) ||
        !memory::disjoint(output, size, vertices, count * sizeof(SkinnedMeshVertex)) ||
        !memory::disjoint(output, size, indices, index_count * sizeof(uint32_t)) ||
        (layout.size&&(!layout.bytes||!memory::disjoint(output,size,layout.bytes,layout.size)))||
        !skinned_mesh_vertices_valid(vertices, count, joint_count))
        return false;
    for (size_t i = 0; i < index_count; ++i)
        if (indices[i] >= count)
            return false;
    SkeletonLayoutId id{};
    if(layout.size&&!skeleton_layout_decode(layout,joint_count,&id))return false;
    auto *p = static_cast<uint8_t *>(output);
    memcpy(p, magic, 4);
    write_u32_le(p+4,layout.size?layout_version:legacy_version);
    write_u32_le(p + 8, uint32_t(count));
    write_u32_le(p + 12, uint32_t(index_count));
    write_u32_le(p + 16, joint_count);
    p += header_size;
    if(layout.size){
        write_u32_le(p,uint32_t(layout.size));p+=sizeof(uint32_t);
        memcpy(p,layout.bytes,layout.size);p+=layout.size;
    }
    for (size_t i = 0; i < count; ++i)
        encode_vertex(p, vertices[i]);
    for (size_t i = 0; i < index_count; ++i) {
        write_u32_le(p, indices[i]);
        p += 4;
    }
    return true;
}
AssetError skinned_mesh_decode_native(const AssetInput &in, AssetArena *arena, SkinnedMeshData **out) {
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    if(!in.bytes||in.size<header_size||memcmp(in.bytes,magic,4))return {ASSET_DECODE,0};
    const auto version=read_u32_le(in.bytes+4);
    if(version!=legacy_version&&version!=layout_version)return {ASSET_DECODE,0};
    const uint32_t count=read_u32_le(in.bytes+8),index_count=read_u32_le(in.bytes+12),
                   joint_count=read_u32_le(in.bytes+16);
    size_t layout_bytes=0,offset=header_size;
    SkeletonLayoutId layout{};
    if(version==layout_version){
        if(in.size<v2_header)return {ASSET_DECODE,0};
        layout_bytes=read_u32_le(in.bytes+header_size);
        if(!layout_bytes||layout_bytes>in.size-v2_header||
           !skeleton_layout_decode({in.bytes+v2_header,layout_bytes},joint_count,&layout))return {ASSET_DECODE,0};
        offset=v2_header+layout_bytes;
    }
    if(skinned_mesh_asset_size(count,index_count,joint_count,layout_bytes)!=in.size)return {ASSET_DECODE,0};
    auto *data = static_cast<SkinnedMeshData *>(
        asset_allocate(arena, sizeof(SkinnedMeshData), alignof(SkinnedMeshData)));
    if (!data)
        return {asset_allocation_status(arena), 0};
    auto *vertices = static_cast<SkinnedMeshVertex *>(
        asset_allocate(arena, size_t(count) * sizeof(SkinnedMeshVertex), alignof(SkinnedMeshVertex)));
    if (!vertices)
        return {asset_allocation_status(arena), 0};
    *data = {count,
             index_count,
             joint_count,
             vertices,
             nullptr,
             {FLT_MAX, FLT_MAX, FLT_MAX},
             {-FLT_MAX, -FLT_MAX, -FLT_MAX}};
    data->layout=layout;
    const uint8_t *p=in.bytes+offset;
    for (uint32_t i = 0; i < count; ++i) {
        const auto v = decode_vertex(p);
        if (!vertex_valid(v, joint_count))
            return {ASSET_DECODE, 0};
        vertices[i] = v;
        for (unsigned axis = 0; axis < 3; ++axis) {
            const float x = v.vertex.vertex.position[axis];
            if (x < data->bounds_min[axis])
                data->bounds_min[axis] = x;
            if (x > data->bounds_max[axis])
                data->bounds_max[axis] = x;
        }
    }
    if (index_count) {
        auto *indices = static_cast<uint32_t *>(
            asset_allocate(arena, size_t(index_count) * sizeof(uint32_t), alignof(uint32_t)));
        if (!indices)
            return {asset_allocation_status(arena), 0};
        for (uint32_t i = 0; i < index_count; ++i) {
            indices[i] = read_u32_le(p);
            p += 4;
            if (indices[i] >= count)
                return {ASSET_DECODE, 0};
        }
        data->indices = indices;
    }
    *out = data;
    return {ASSET_OK, 0};
}
AssetError mesh_decode_geometry_file(const AssetInput &in, AssetArena *arena, MeshGeometryData **out) {
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    const char *suffix = in.path ? strrchr(in.path, '.') : nullptr;
    MeshData *rigid{};
    SkinnedMeshData *skinned{};
    const auto status = suffix && !strcmp(suffix, ".skmesh") ? skinned_mesh_decode_native(in, arena, &skinned)
                                                             : mesh_decode_file(in, arena, &rigid);
    if (status.status != ASSET_OK)
        return status;
    auto *data = static_cast<MeshGeometryData *>(
        asset_allocate(arena, sizeof(MeshGeometryData), alignof(MeshGeometryData)));
    if (!data)
        return {asset_allocation_status(arena), 0};
    *data = {rigid, skinned};
    *out = data;
    return {ASSET_OK, 0};
}
const void *skinned_mesh_source_type_tag() {
    static const uint8_t tag{};
    return &tag;
}
AssetLoader skinned_mesh_source_loader() {
    return {decode, nullptr, nullptr, nullptr, skinned_mesh_source_type_tag()};
}
} // namespace veingine::assets
