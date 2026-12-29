#pragma once
#include "veingine/assets/file_metadata.hpp"
#include "veingine/assets/file_snapshot.hpp"

namespace veingine::assets::detail {
// Error code (zero on success); no transfer or lifetime change.
int observe_regular_snapshot(FileNativeHandle,FileMetadata &before);
int verify_snapshot(FileNativeHandle,const FileMetadata &before);
// The only false caller is the Linux chosen-path owner that opens with
// O_CLOEXEC. Public native owners must pass the inheritance observation.
AssetError read_owned_snapshot(FilePositionedHandle *,FileSnapshotReader,void *,bool verify_inheritance);
AssetError read_owned_snapshot_bytes(FilePositionedHandle *,size_t,bool,FileBytes *,bool verify_inheritance);
}
