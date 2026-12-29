#pragma once
#include "veingine/assets/file_io.hpp"
#include <errno.h>
#include <stddef.h>
#include <stdint.h>

namespace veingine::assets::detail {

// Validate the open native reference without changing inheritance flags.
bool file_native_noninheritable(FileNativeHandle);
// Consume a native reference; return zero or the originating portable errno.
// Do not retry an uncertain close.
int file_native_close_checked(FileNativeHandle);
// Reject native append-only/readonly semantics where observable; Windows
// verifies actual requested read/write rights during positioned reopen and I/O.
bool file_native_positioned_write_preflight(FilePositionedHandle);
bool file_native_positioned_flush(FilePositionedHandle);

// Native operation returns a signed transfer count, or -1 with errno.
template <size_t NativeLimit, typename Byte, typename Operation>
bool exact_transfer(Byte *cursor, size_t remaining, Operation operation) {
    if (!remaining)
        return true;
    if (!cursor) {
        errno = EINVAL;
        return false;
    }
    for (;;) {
        const size_t count = remaining > NativeLimit ? NativeLimit : remaining;
        const auto transferred = operation(cursor, count);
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

inline bool exact_span(uint64_t offset, size_t bytes, uint64_t native_max) {
    if (bytes && (offset > native_max || bytes > native_max - offset)) {
        errno = EOVERFLOW;
        return false;
    }
    return true;
}

} // namespace veingine::assets::detail
