#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {

// Immutable uninterpreted bytes; empty input has a null bytes pointer.
// The byte storage is owned by AssetServer and follows its borrowing rules.
struct RawBytes {
    const uint8_t *bytes;
    size_t size;
};
// Copies source into the worker arena; no file IO or external lifetime.
AssetLoader raw_bytes_asset_loader();
const void *raw_bytes_asset_tag();

} // namespace veingine::assets
