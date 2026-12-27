#pragma once
#include <sys/stat.h>

namespace veingine::assets {

// Native filesystem observations, not a byte-content guarantee.
// The caller owns descriptors, type checks, and any I/O error status.
inline bool file_same_identity(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

// Compare metadata of a file whose identity is already established,
// e.g. two observations of the same live descriptor. Access time and
// the mode field are not compared directly; ctime is still observed.
inline bool file_same_size_and_times(const struct stat &a, const struct stat &b) {
    return a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

// Include both identity and data metadata when the caller's contract
// requires matching identity as well as size and modification/change times.
inline bool file_same_snapshot(const struct stat &a, const struct stat &b) {
    return file_same_identity(a, b) && file_same_size_and_times(a, b);
}

} // namespace veingine::assets
