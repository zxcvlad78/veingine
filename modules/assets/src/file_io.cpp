#include "veingine/assets/file_io.hpp"
#include <errno.h>
#include <limits.h>
#include <unistd.h>

namespace veingine::assets {
namespace {

// Operation is a compile-time callable, not a per-transfer virtual dispatch.
template <typename Byte, typename Operation>
bool exact_transfer(Byte *cursor, size_t remaining, Operation operation) {
    if (!remaining)
        return true;
    if (!cursor) {
        errno = EINVAL;
        return false;
    }
    for (;;) {
        const size_t count = remaining > size_t(SSIZE_MAX) ? size_t(SSIZE_MAX) : remaining;
        const ssize_t transferred = operation(cursor, count);
        if (transferred > 0) {
            const size_t done = size_t(transferred);
            if (done == remaining)
                return true;
            cursor += done;
            remaining -= done;
            continue;
        }
        if (transferred < 0 && errno == EINTR)
            continue;
        if (!transferred)
            errno = EIO;
        return false;
    }
}

template <auto operation, typename Byte>
bool exact_at(int fd, uint64_t offset, Byte *cursor, size_t bytes) {
    static_assert(off_t(-1) < 0 && sizeof(off_t) <= sizeof(uint64_t));
    constexpr uint64_t native_max = (UINT64_C(1) << (sizeof(off_t) * CHAR_BIT - 1)) - 1;
    if (bytes && (offset > native_max || bytes > native_max - offset)) {
        errno = EOVERFLOW;
        return false;
    }
    return exact_transfer(cursor, bytes, [fd, &offset](Byte *data, size_t count) {
        const ssize_t transferred = operation(fd, data, count, off_t(offset));
        if (transferred > 0)
            offset += uint64_t(transferred);
        return transferred;
    });
}

} // namespace

bool file_read_exact(int fd, void *output, size_t bytes) {
    return exact_transfer(static_cast<uint8_t *>(output), bytes,
                          [fd](uint8_t *p, size_t n) { return read(fd, p, n); });
}

bool file_read_exact_at(int fd, uint64_t offset, void *output, size_t bytes) {
    return exact_at<pread>(fd, offset, static_cast<uint8_t *>(output), bytes);
}

bool file_write_exact_at(int fd, uint64_t offset, const void *input, size_t bytes) {
    return exact_at<pwrite>(fd, offset, static_cast<const uint8_t *>(input), bytes);
}

} // namespace veingine::assets
