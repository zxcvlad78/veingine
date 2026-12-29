#include "veingine/assets/raw_bytes.hpp"
#include "internal.hpp"
#include <string.h>

namespace veingine::assets {

static AssetError decode_raw_bytes(const AssetInput &input, AssetArena *arena, void *, void **out) {
    if (!arena || !arena->server || !out || (input.size && !input.bytes))
        return {ASSET_INVALID, 0};
    *out = nullptr;
    if (input.size > size_t(PTRDIFF_MAX) - sizeof(RawBytes))
        return {ASSET_LIMIT, 0};
    auto *data = static_cast<RawBytes *>(
        asset_allocate(arena, sizeof(RawBytes) + input.size, alignof(RawBytes)));
    if (!data)
        return {asset_allocation_status(arena), 0};
    auto *bytes = input.size ? reinterpret_cast<uint8_t *>(data + 1) : nullptr;
    if (bytes)
        memcpy(bytes, input.bytes, input.size);
    *data = {bytes, input.size};
    *out = data;
    return {ASSET_OK, 0};
}

const void *raw_bytes_asset_tag(){static const char tag{};return &tag;}
AssetLoader raw_bytes_asset_loader() {
    return {decode_raw_bytes, nullptr, nullptr, nullptr, raw_bytes_asset_tag()};
}

} // namespace veingine::assets
