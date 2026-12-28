#pragma once
#include <stdint.h>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace veingine::assets {

// An observation of an already-open native file. Identity and timestamps
// are comparable within one native filesystem/backend, never a wire format.
// POSIX stores seconds + nanoseconds; Windows stores exact 100ns ticks with
// zero fractions. Metadata equality is not a byte-content guarantee.
struct FileIdentity {
    uint64_t volume;
    uint64_t low, high;
};

struct FileDataState {
    int64_t size;
    int64_t modified, changed;
    uint32_t modified_fraction, changed_fraction;
};

struct FileMetadata {
    FileIdentity identity;
    FileDataState data;
    bool regular;
};

namespace detail {
inline bool same_file_identity(const FileIdentity &a, const FileIdentity &b) {
    return a.volume == b.volume && a.low == b.low && a.high == b.high;
}
inline bool same_file_data(const FileDataState &a, const FileDataState &b) {
    return a.size == b.size && a.modified == b.modified &&
           a.modified_fraction == b.modified_fraction && a.changed == b.changed &&
           a.changed_fraction == b.changed_fraction;
}
}

inline bool file_same_identity(const FileMetadata &a, const FileMetadata &b) {
    return detail::same_file_identity(a.identity, b.identity);
}

// Mode and access time are not directly compared; change time is observed.
inline bool file_same_size_and_times(const FileMetadata &a, const FileMetadata &b) {
    return detail::same_file_data(a.data, b.data);
}

inline bool file_same_snapshot(const FileMetadata &a, const FileMetadata &b) {
    return file_same_identity(a, b) && file_same_size_and_times(a, b);
}

// Borrowed handle; no open, close or path admission. Returns zero on success,
// -1 with errno on failure; output is unchanged on failure.
#if defined(_WIN32)
using FileNativeHandle = void *;
// Win32 HANDLE (not a CRT descriptor). GetLastError retains native failure.
int file_observe(FileNativeHandle handle, FileMetadata &out);
#else
using FileNativeHandle = int;

// Keep native POSIX source compatibility for caller-owned path/type/mode checks.
namespace detail {
inline FileIdentity file_identity_from_stat(const struct stat &s) {
    static_assert(sizeof(s.st_dev) <= sizeof(uint64_t) && sizeof(s.st_ino) <= sizeof(uint64_t));
    return {uint64_t(s.st_dev), uint64_t(s.st_ino), 0};
}
inline FileDataState file_data_from_stat(const struct stat &s) {
    static_assert(sizeof(s.st_size) <= sizeof(int64_t));
#if defined(__APPLE__)
    const auto &modified = s.st_mtimespec;
    const auto &changed = s.st_ctimespec;
#else
    const auto &modified = s.st_mtim;
    const auto &changed = s.st_ctim;
#endif
    static_assert(sizeof(modified.tv_sec) <= sizeof(int64_t) && sizeof(changed.tv_sec) <= sizeof(int64_t));
    return {int64_t(s.st_size), int64_t(modified.tv_sec), int64_t(changed.tv_sec),
            uint32_t(modified.tv_nsec), uint32_t(changed.tv_nsec)};
}
}
inline FileMetadata file_metadata_from_stat(const struct stat &s) {
    return {detail::file_identity_from_stat(s), detail::file_data_from_stat(s), S_ISREG(s.st_mode)};
}

inline int file_observe(FileNativeHandle fd, FileMetadata &out) {
    struct stat s{};
    if (fstat(fd, &s) < 0)
        return -1;
    out = file_metadata_from_stat(s);
    return 0;
}

inline bool file_same_identity(const struct stat &a, const struct stat &b) {
    return detail::same_file_identity(detail::file_identity_from_stat(a), detail::file_identity_from_stat(b));
}
inline bool file_same_size_and_times(const struct stat &a, const struct stat &b) {
    return detail::same_file_data(detail::file_data_from_stat(a), detail::file_data_from_stat(b));
}
inline bool file_same_snapshot(const struct stat &a, const struct stat &b) {
    return file_same_identity(a, b) && file_same_size_and_times(a, b);
}
#endif

} // namespace veingine::assets
