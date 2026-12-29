#pragma once
#include "veingine/assets/file_handle.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::assets {

#if defined(_WIN32)
// An owned verified overlapped handle, obtained through the reopen API.
// Borrowed copies may issue transfers; only the owner closes. Do not assign
// native manually, close during a transfer, or attach to another I/O port.
struct FilePositionedHandle { FileNativeHandle native{}; };
// Reopen the already-admitted regular object with explicit read or read/write
// rights, not a path lookup. Verify identity before publishing. OS access
// policy is authoritative; the caller must authorize the requested rights.
bool file_positioned_reopen(FileNativeHandle source, bool writable, FilePositionedHandle *out);
#else
// POSIX pread/pwrite already accept ordinary non-append native descriptors.
using FilePositionedHandle = FileNativeHandle;
#endif

inline constexpr FilePositionedHandle file_positioned_empty() {
#if defined(_WIN32)
    return {};
#else
    return -1;
#endif
}
inline constexpr FileNativeHandle file_positioned_native(FilePositionedHandle file) {
#if defined(_WIN32)
    return file.native;
#else
    return file;
#endif
}
inline constexpr bool file_positioned_assigned(FilePositionedHandle file) {
#if defined(_WIN32)
    return file.native != nullptr;
#else
    return file >= 0;
#endif
}
// Consume an owned positioned reference; empty references are no-ops.
void file_positioned_close(FilePositionedHandle *);

// Exact native descriptor transfers. The caller retains the descriptor and
// owns its lifetime, type/path checks, admitted byte limits, and publication.
// A zero-length transfer is a no-op. On failure a prefix may have been
// transferred: no rollback or transaction is implied.
// EINTR is retried; short positive results continue; EOF/zero progress
// before completion reports EIO. A nonempty null buffer reports EINVAL.
// Native errors remain in errno.
// Windows: sequential reads require a synchronous native HANDLE.
bool file_read_exact(FileNativeHandle fd, void *output, size_t bytes);
// Positioned transfers do not mutate the descriptor's current offset.
// An unrepresentable native offset/span is rejected with EOVERFLOW before
// I/O. Use a regular descriptor without append semantics for writes.
// Windows: supply the verified positioned owner (a raw synchronous HANDLE
// can change the file pointer). Blocking exact operations over native
// completions; no path admission, durability or transaction is implied.
bool file_read_exact_at(FilePositionedHandle fd, uint64_t offset, void *output, size_t bytes);
bool file_write_exact_at(FilePositionedHandle fd, uint64_t offset, const void *input, size_t bytes);

} // namespace veingine::assets
