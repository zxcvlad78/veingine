#pragma once
#include "veingine/assets/file_snapshot.hpp"

namespace veingine::assets::detail {
// Borrowed positioned input for formats whose parser skips payloads or
// visits chunks out of sequence. The owner checks metadata and close
// before accepting a staged successful result. No full-file allocation.
AssetError read_positioned_checked(const char *path,FileSnapshotReader,void *context);
}
