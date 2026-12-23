#pragma once
#include "veingine/assets/pack.hpp"

namespace veingine::tools::vngpck {
// Manifest is LF or CRLF-delimited canonical asset keys. No directory walk.
// Destination archive and extracted directory must not already exist.
assets::AssetError pack_manifest(const char *root,const char *manifest,const char *destination,const assets::PackLimits &);
assets::AssetError verify(const assets::AssetPack *);
assets::AssetError unpack(const assets::AssetPack *,const char *destination);
}
