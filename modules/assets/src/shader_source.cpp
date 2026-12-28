#include "veingine/assets/shader_source.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/file_io.hpp"
#include "veingine/assets/file_metadata.hpp"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
    const int fd = open_regular_readonly(path);
    if (fd < 0)
        return {ASSET_IO, errno};
    FileMetadata before{};
    if (file_observe(fd, before) < 0) {
        const int error = errno;
        close(fd);
        return {ASSET_IO, error};
    }
    if (!before.regular || before.data.size <= 0) {
        close(fd);
        return {ASSET_INVALID, 0};
    }
    if (uint64_t(before.data.size) > max_bytes || uint64_t(before.data.size) > max_source_size) {
        close(fd);
        return {ASSET_LIMIT, 0};
    }
    const size_t size = size_t(before.data.size);
    auto *bytes = static_cast<char *>(malloc(size));
    if (!bytes) {
        close(fd);
        return {ASSET_MEMORY, 0};
    }
    const bool read = file_read_exact(fd, bytes, size);
    const int read_error = read ? 0 : errno;
    FileMetadata after{};
    const int restat = file_observe(fd, after);
    const int stat_error = restat ? errno : 0;
    const int closed = close(fd);
    const int close_error = closed ? errno : 0;
    if (!read || restat || !file_same_size_and_times(before, after) || closed) {
        free(bytes);
        return {ASSET_IO, read_error ? read_error : stat_error ? stat_error : close_error ? close_error : EAGAIN};
    }
    const ShaderSource source{bytes, size};
    if (!shader_source_valid(source)) {
        free(bytes);
        return {ASSET_DECODE, 0};
    }
    *out = {bytes, size};
    return {ASSET_OK, 0};
}
void shader_source_free_file(ShaderSourceFile *source) {
    if (source) {
        free(source->bytes);
        *source = {};
    }
}

} // namespace veingine::assets
