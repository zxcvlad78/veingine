#include "veingine/assets/file_metadata.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

namespace a = veingine::assets;

static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "file metadata: %s\n", label);
        exit(1);
    }
}

static void field_test(const struct stat &reference) {
    check(a::file_same_identity(reference, reference) &&
          a::file_same_size_and_times(reference, reference) &&
          a::file_same_snapshot(reference, reference), "reflexive comparison");

    auto other = reference;
    other.st_dev ^= 1;
    check(!a::file_same_identity(reference, other) && a::file_same_size_and_times(reference, other) &&
          !a::file_same_snapshot(reference, other), "different device only");
    other = reference;
    other.st_ino ^= 1;
    check(!a::file_same_identity(reference, other) && a::file_same_size_and_times(reference, other) &&
          !a::file_same_snapshot(reference, other), "different inode only");

    other = reference;
    ++other.st_size;
    check(a::file_same_identity(reference, other) && !a::file_same_size_and_times(reference, other) &&
          !a::file_same_snapshot(reference, other), "different size only");
    other = reference;
    ++other.st_mtim.tv_sec;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different modification second only");
    other = reference;
    other.st_mtim.tv_nsec ^= 1;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different modification nanosecond only");
    other = reference;
    ++other.st_ctim.tv_sec;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different change second only");
    other = reference;
    other.st_ctim.tv_nsec ^= 1;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different change nanosecond only");

    // Mode/access-time policy belongs to the caller, not this comparison.
    other = reference;
    other.st_mode ^= S_IXUSR;
    other.st_atim.tv_nsec ^= 1;
    check(a::file_same_snapshot(reference, other), "unrelated mode and access-time fields");
    other = reference;
    other.st_ctim.tv_nsec ^= 1;
    check(!a::file_same_snapshot(other, reference), "symmetric mismatch");
}

static void set_mtime(int fd, const timespec &mtime) {
    const timespec times[] = {{0, UTIME_OMIT}, mtime};
    check(futimens(fd, times) == 0, "set native timestamp");
}

int main() {
    char first[] = "/tmp/veingine-file-metadata-XXXXXX";
    char second[] = "/tmp/veingine-file-metadata-XXXXXX";
    const int fd = mkstemp(first);
    const int alternate = mkstemp(second);
    check(fd >= 0 && alternate >= 0, "private temporary files");
    // Open descriptors own the observations; names are immediately removed.
    check(unlink(first) == 0 && unlink(second) == 0, "unlink temporary names");
    check(write(fd, "abc", 3) == 3 && write(alternate, "abc", 3) == 3, "write fixture");
    const int another = dup(fd);
    check(another >= 0, "duplicate same file descriptor");
    struct stat saved{}, current{}, distinct{};
    check(fstat(fd, &saved) == 0 && fstat(another, &current) == 0 &&
          fstat(alternate, &distinct) == 0, "initial native snapshots");
    field_test(saved);
    check(a::file_same_snapshot(saved, current), "same unchanged file");
    check(!a::file_same_identity(saved, distinct) && !a::file_same_snapshot(saved, distinct),
          "distinct native file of equal length");
    char bytes[3]{};
    check(pread(fd, bytes, sizeof(bytes), 0) == 3 && fstat(fd, &current) == 0 &&
          a::file_same_snapshot(saved, current), "ordinary read leaves comparison unchanged");

    // Use filesystem-provided timestamps, then change within the same second.
    const timespec initial_time{saved.st_mtim.tv_sec, 123456789};
    const timespec changed_time{initial_time.tv_sec, 123456790};
    set_mtime(fd, initial_time);
    check(fstat(fd, &saved) == 0, "native timestamp observation");
    set_mtime(fd, changed_time);
    check(fstat(fd, &current) == 0, "changed timestamp observation");
    check(saved.st_mtim.tv_sec == current.st_mtim.tv_sec &&
          saved.st_mtim.tv_nsec == initial_time.tv_nsec &&
          current.st_mtim.tv_nsec == changed_time.tv_nsec &&
          a::file_same_identity(saved, current) &&
          !a::file_same_size_and_times(saved, current), "same-second nanosecond difference");

    saved = current;
    check(ftruncate(fd, 7) == 0 && fstat(fd, &current) == 0 &&
          current.st_size == 7 && a::file_same_identity(saved, current) &&
          !a::file_same_snapshot(saved, current), "same file changed size");
    check(close(another) == 0 && close(fd) == 0 && close(alternate) == 0, "close all descriptors");
    puts("file metadata: exact field policies, live descriptor identity, same-second nanoseconds and data changes PASS");
}
