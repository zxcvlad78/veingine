#pragma once
#include "veingine/assets/file_io.hpp"
#include "veingine/assets/types.hpp"

namespace veingine::assets {
// The caller supplies an already-admitted owned regular positioned file.
// This API does not resolve a path or establish filesystem confinement.
// Invalid arguments leave the owner unchanged; otherwise the owner is
// consumed once, even on failure. The reader borrows the handle and exact
// initial size during the call only, and may skip regions via positioned I/O.
// It stages its result and commits only after this function succeeds:
// detectable metadata changes, native close failure and exceptions reject.
using FileSnapshotReader=AssetError (*)(FilePositionedHandle,uint64_t size,void *);
AssetError read_file_snapshot(FilePositionedHandle *owned,FileSnapshotReader,void *context);

// Read a nonempty snapshot from offset zero into exactly one malloc buffer.
// The optional trailing zero is not included in size. Initialize out to {}.
// On failure out stays unchanged; invalid args do not consume the owner.
// No domain validation or AssetServer budget is implied.
struct FileBytes {char *bytes;size_t size;};
AssetError read_file_snapshot_bytes(FilePositionedHandle *owned,size_t max_bytes,bool trailing_zero,FileBytes *out);
void free_file_bytes(FileBytes *);
} // namespace veingine::assets
