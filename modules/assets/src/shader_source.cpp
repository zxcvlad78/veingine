#include "veingine/assets/shader_source.hpp"
#include "veingine/assets/file.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::assets {
namespace {
// GLSL backends accept explicit signed 32-bit lengths. The AssetServer
// configuration independently bounds the source and retained allocation.
constexpr size_t max_source_size = INT32_MAX;
const char source_tag{};

AssetError decode(const AssetInput &input, AssetArena *arena, void *, void **out) {
    if (!arena || !out)
        return {ASSET_INVALID, 0};
    if (input.size > max_source_size || input.size > size_t(PTRDIFF_MAX) - sizeof(ShaderSource))
        return {ASSET_LIMIT, 0};
    const ShaderSource source{reinterpret_cast<const char *>(input.bytes), input.size};
    if (!shader_source_valid(source))
        return {ASSET_DECODE, 0};
    auto *value = static_cast<ShaderSource *>(
        asset_allocate(arena, sizeof(ShaderSource) + input.size, alignof(ShaderSource)));
    if (!value)
        return {asset_allocation_status(arena), 0};
    auto *bytes = reinterpret_cast<char *>(value + 1);
    memcpy(bytes, source.bytes, source.size);
    *value = {bytes, source.size};
    *out = value;
    return {ASSET_OK, 0};
}
} // namespace

bool shader_source_valid(const ShaderSource &source) {
    return source.bytes && source.size && source.size <= max_source_size &&
           !memchr(source.bytes, 0, source.size);
}
const void *shader_source_type_tag() { return &source_tag; }
AssetLoader shader_source_loader() { return {decode, nullptr, nullptr, nullptr, shader_source_type_tag()}; }

AssetError shader_source_read_file(const char *path, size_t max_bytes, ShaderSourceFile *out) {
    if (!path || !*path || !max_bytes || !out || out->bytes || out->size)
        return {ASSET_INVALID, 0};
    FileBytes file{};
    const auto error=read_file_bytes(path,max_bytes<max_source_size?max_bytes:max_source_size,false,&file);
    if(error.status!=ASSET_OK)return error;
    if(!shader_source_valid({file.bytes,file.size})){
        free_file_bytes(&file);
        return {ASSET_DECODE,0};
    }
    *out={file.bytes,file.size};
    return {ASSET_OK, 0};
}
void shader_source_free_file(ShaderSourceFile *source) {
    if (source) {
        free(source->bytes);
        *source = {};
    }
}

} // namespace veingine::assets
