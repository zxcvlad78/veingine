#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::assets {

// Exact native descriptor transfers. The caller retains the descriptor and
// owns its lifetime, type/path checks, admitted byte limits, and publication.
// A zero-length transfer is a no-op. On failure a prefix may have been
// transferred: no rollback or transaction is implied.
// EINTR is retried; short positive results continue; EOF/zero progress
// before completion reports EIO. A nonempty null buffer reports EINVAL.
// Native errors remain in errno.
bool file_read_exact(int fd, void *output, size_t bytes);
// Positioned transfers do not mutate the descriptor's current offset.
// An unrepresentable native offset/span is rejected with EOVERFLOW before
// I/O. Use a regular descriptor without append semantics for writes.
bool file_read_exact_at(int fd, uint64_t offset, void *output, size_t bytes);
bool file_write_exact_at(int fd, uint64_t offset, const void *input, size_t bytes);

} // namespace veingine::assets
