#pragma once
#include "veingine/assets/file_snapshot.hpp"
#include <stdio.h>

namespace veingine::assets {
// Linux direct caller-chosen path (ordinary symlinks are followed). Pin the
// resolved inode without opening for data, reject nonregular files, then
// reopen the exact inode read-only and close-on-exec. Requires procfs; no
// fallback that opens a device or FIFO before checking its type. Returns
// an owned descriptor (caller closes) or -1 with errno. Unlike AssetServer,
// does not confine the caller's choice of path to an asset root.
int open_regular_readonly(const char *path);
// Checked caller-chosen reads. Native path admission is identical to
// open_regular_readonly. The stream and descriptor never escape the owner.
// A successful callback must consume the entire input; the caller commits
// its staged result only after this function returns true. The stream is
// borrowed, never closed or retained by the callback.
using FileReader=bool (*)(FILE *,uint64_t size,void *);
bool read_file_checked(const char *path,FileReader,void *context);
// Nonempty bounded whole-file read; owns exactly one malloc buffer. The
// optional trailing zero is not included in size. No domain text validation.
// Initialize out to {}; failures leave it unchanged. No AssetServer budget
// is implied: callers supply their own explicit maximum source size.
AssetError read_file_bytes(const char *path,size_t max_bytes,bool trailing_zero,FileBytes *out);
// Caller-chosen destination; stream callback does not close/retain FILE.
// Replace only a regular file (or absent target); create_only uses atomic
// no-clobber publication. Flush/fsync/close must all succeed before rename.
// Writer false without a reported errno means ECANCELED; a native C++
// exception or stream error without errno means EIO. First failure errno
// survives close/unlink; temporary cleanup is attempted before return.
// Existing target remains untouched on failure; not filesystem CAS.
using FileWriter=bool (*)(FILE *,void *);
bool write_file_atomic(const char *path,bool create_only,FileWriter,void *context);
} // namespace veingine::assets
