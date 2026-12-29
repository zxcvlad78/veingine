#include "veingine/assets/file_io.hpp"
#include "veingine/assets/file_metadata.hpp"
#include "file_io_internal.hpp"
#include "file_windows_internal.hpp"
#include <stdlib.h>

namespace veingine::assets::detail {
int file_native_close_checked(FileNativeHandle file){
    if(CloseHandle(file))return 0;
    file_native_error(GetLastError());return errno?errno:EIO;
}
bool file_native_noninheritable(FileNativeHandle file) {
    DWORD flags{};
    if (!GetHandleInformation(file, &flags)) {
        file_native_error(GetLastError());
        return false;
    }
    if (flags & HANDLE_FLAG_INHERIT) {
        file_native_error(ERROR_ACCESS_DENIED);
        return false;
    }
    return true;
}
bool file_native_positioned_write_preflight(FilePositionedHandle file) {
    // The verified positioned reopen never requests append-only rights.
    // The native WriteFile/FlushFileBuffers calls enforce actual write rights.
    return file_native_noninheritable(file.native);
}
bool file_native_positioned_flush(FilePositionedHandle file) {
    if(!FlushFileBuffers(file.native)){file_native_error(GetLastError());return false;}
    return true;
}

}

namespace veingine::assets {
namespace {

template <typename Byte, typename Operation>
bool exact_at(FileNativeHandle file, uint64_t offset, Byte *cursor, size_t bytes, Operation operation) {
    if (!detail::exact_span(offset, bytes, INT64_MAX))
        return false;
    if (!bytes)
        return true;
    if (!cursor) {
        errno = EINVAL;
        return false;
    }
    if (!file || file == INVALID_HANDLE_VALUE) {
        detail::file_native_error(ERROR_INVALID_HANDLE);
        return false;
    }
    // One private, noninheritable, manual-reset completion event per
    // exact operation. It is reused across short transfers, not shared
    // across workers issuing requests on the same overlapped file.
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event) {
        detail::file_native_error(GetLastError());
        return false;
    }
    const bool ok = detail::exact_transfer<MAXDWORD>(cursor, bytes,
        [file, event, &offset, operation](Byte *data, size_t count) -> int64_t {
            OVERLAPPED request{};
            request.Offset = DWORD(offset);
            request.OffsetHigh = DWORD(offset >> 32);
            request.hEvent = event;
            if (!operation(file, data, DWORD(count), nullptr, &request)) {
                const DWORD error = GetLastError();
                if (error != ERROR_IO_PENDING)
                    return detail::file_native_error(error);
            }
            DWORD transferred{};
            if (!GetOverlappedResult(file, &request, &transferred, TRUE)) {
                const DWORD error = GetLastError();
                // A caller must not close the borrowed file or event while
                // I/O is outstanding. Never return a live stack request.
                if (!HasOverlappedIoCompleted(&request))
                    abort();
                return detail::file_native_error(error);
            }
            offset += transferred;
            return transferred;
        });
    const int error = errno;
    const DWORD native_error = GetLastError();
    if (!CloseHandle(event))
        abort(); // private event ownership invariant
    if (!ok) {
        errno = error;
        SetLastError(native_error);
    }
    return ok;
}

} // namespace

bool file_positioned_reopen(FileNativeHandle source, bool writable, FilePositionedHandle *out) {
    if (!out || out->native) {
        detail::file_native_error(ERROR_INVALID_PARAMETER);
        return false;
    }
    FileMetadata before{};
    if (file_observe(source, before) != 0)
        return false;
    if (!before.regular) {
        detail::file_native_error(ERROR_INVALID_PARAMETER);
        return false;
    }
    constexpr DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const DWORD access = GENERIC_READ | (writable ? GENERIC_WRITE : 0);
    HANDLE reopened = ReOpenFile(source, access, sharing, FILE_FLAG_OVERLAPPED | FILE_FLAG_OPEN_REPARSE_POINT);
    if (reopened == INVALID_HANDLE_VALUE) {
        detail::file_native_error(GetLastError());
        return false;
    }
    if (!detail::file_native_noninheritable(reopened)) {
        const DWORD error = GetLastError();
        if (!CloseHandle(reopened))
            abort();
        detail::file_native_error(error);
        return false;
    }
    FileMetadata after{};
    const int observed = file_observe(reopened, after);
    if (observed != 0 || !after.regular || !file_same_identity(before, after)) {
        const int error = observed != 0 ? errno : EAGAIN;
        const DWORD native_error = observed != 0 ? GetLastError() : ERROR_FILE_INVALID;
        if (!CloseHandle(reopened))
            abort();
        errno = error;
        SetLastError(native_error);
        return false;
    }
    *out = {reopened};
    return true;
}

void file_positioned_close(FilePositionedHandle *file) {
    if (!file || !file->native)
        return;
    if (detail::file_native_close_checked(file->native))
        abort(); // consuming owned native handle
    *file = {};
}

bool file_read_exact(FileNativeHandle file, void *output, size_t bytes) {
    return detail::exact_transfer<MAXDWORD>(static_cast<uint8_t *>(output), bytes,
        [file](uint8_t *data, size_t count) -> int64_t {
            DWORD transferred{};
            if (!ReadFile(file, data, DWORD(count), &transferred, nullptr))
                return detail::file_native_error(GetLastError());
            return transferred;
        });
}

bool file_read_exact_at(FilePositionedHandle file, uint64_t offset, void *output, size_t bytes) {
    return exact_at(file.native, offset, static_cast<uint8_t *>(output), bytes, ReadFile);
}

bool file_write_exact_at(FilePositionedHandle file, uint64_t offset, const void *input, size_t bytes) {
    return exact_at(file.native, offset, static_cast<const uint8_t *>(input), bytes, WriteFile);
}

} // namespace veingine::assets
