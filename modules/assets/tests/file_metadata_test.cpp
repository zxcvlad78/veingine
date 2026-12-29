#include "veingine/assets/file_metadata.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace a = veingine::assets;

static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "file metadata: %s\n", label);
        exit(1);
    }
}

static void portable_fields(const a::FileMetadata &reference) {
    check(a::file_same_snapshot(reference, reference), "portable reflexive comparison");
    auto other = reference;
    other.identity.volume ^= 1;
    check(!a::file_same_identity(reference, other) && a::file_same_size_and_times(reference, other),
          "volume only");
    other = reference;
    other.identity.low ^= 1;
    check(!a::file_same_identity(reference, other), "low identity bits");
    other = reference;
    other.identity.high ^= UINT64_C(1) << 63;
    check(!a::file_same_identity(reference, other) && !a::file_same_snapshot(reference, other),
          "high identity bits");
    other = reference;
    ++other.data.size;
    check(!a::file_same_size_and_times(reference, other) && a::file_same_identity(reference, other),
          "logical size only");
    other = reference;
    ++other.data.modified;
    check(!a::file_same_size_and_times(reference, other), "modification whole unit");
    other = reference;
    other.data.modified_fraction ^= 1;
    check(!a::file_same_size_and_times(reference, other), "modification fraction");
    other = reference;
    ++other.data.changed;
    check(!a::file_same_size_and_times(reference, other), "change whole unit");
    other = reference;
    other.data.changed_fraction ^= 1;
    check(!a::file_same_size_and_times(reference, other), "change fraction");
    other = reference;
    other.regular = !other.regular;
    check(a::file_same_snapshot(reference, other), "type remains caller policy");
}

#if defined(_WIN32)
static HANDLE temp_file(wchar_t (&path)[MAX_PATH]) {
    wchar_t directory[MAX_PATH]{};
    const DWORD n = GetTempPathW(MAX_PATH, directory);
    check(n && n < MAX_PATH, "temporary directory");
    check(GetTempFileNameW(directory, L"vng", 0, path), "temporary name");
    HANDLE handle = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(handle != INVALID_HANDLE_VALUE, "open existing file");
    DWORD written{};
    check(WriteFile(handle, "abc", 3, &written, nullptr) && written == 3 && FlushFileBuffers(handle),
          "write temporary fixture");
    return handle;
}

static void native_test() {
    wchar_t first[MAX_PATH]{}, second[MAX_PATH]{};
    const HANDLE fd = temp_file(first), distinct = temp_file(second);
    HANDLE another{};
    check(DuplicateHandle(GetCurrentProcess(), fd, GetCurrentProcess(), &another, 0,
                          FALSE, DUPLICATE_SAME_ACCESS), "duplicate open handle");
    a::FileMetadata saved{}, current{}, different{};
    check(a::file_observe(fd, saved) == 0 && a::file_observe(another, current) == 0 &&
          a::file_observe(distinct, different) == 0, "native handle observations");
    portable_fields(saved);
    check(saved.regular && saved.data.size == 3 && a::file_same_snapshot(saved, current),
          "same file duplicated handle");
    check(!a::file_same_identity(saved, different), "distinct equal-length file");
    FILE_ID_INFO id{};
    FILE_BASIC_INFO basic{};
    FILE_STANDARD_INFO standard{};
    check(GetFileInformationByHandleEx(fd, FileIdInfo, &id, sizeof(id)) &&
          GetFileInformationByHandleEx(fd, FileBasicInfo, &basic, sizeof(basic)) &&
          GetFileInformationByHandleEx(fd, FileStandardInfo, &standard, sizeof(standard)),
          "independent native observation");
    uint64_t words[2]{};
    memcpy(words, id.FileId.Identifier, sizeof(words));
    check(saved.identity.volume == id.VolumeSerialNumber && saved.identity.low == words[0] &&
          saved.identity.high == words[1] && saved.data.modified == basic.LastWriteTime.QuadPart &&
          saved.data.changed == basic.ChangeTime.QuadPart && saved.data.size == standard.EndOfFile.QuadPart &&
          !saved.data.modified_fraction && !saved.data.changed_fraction, "exact full ID and 100ns clocks");
    // Authored timestamp differs by less than a second; filesystems which do
    // not retain this precision cannot satisfy this fixture.
    FILETIME time{};
    const uint64_t ticks = uint64_t(saved.data.modified) / UINT64_C(10000000) * UINT64_C(10000000) + 1234567;
    time.dwLowDateTime = DWORD(ticks);
    time.dwHighDateTime = DWORD(ticks >> 32);
    check(SetFileTime(fd, nullptr, nullptr, &time) && a::file_observe(fd, saved) == 0, "set last write");
    const uint64_t next = ticks + 1;
    time.dwLowDateTime = DWORD(next);
    time.dwHighDateTime = DWORD(next >> 32);
    check(SetFileTime(fd, nullptr, nullptr, &time) && a::file_observe(fd, current) == 0 &&
          uint64_t(saved.data.modified) == ticks && uint64_t(current.data.modified) == next &&
          a::file_same_identity(saved, current) && !a::file_same_size_and_times(saved, current),
          "100ns difference");
    LARGE_INTEGER size{};
    size.QuadPart = 7;
    check(SetFilePointerEx(fd, size, nullptr, FILE_BEGIN) && SetEndOfFile(fd) &&
          a::file_observe(fd, current) == 0 && current.data.size == 7 &&
          a::file_same_identity(saved, current), "same file changed size");
    const auto preserved = current;
    check(a::file_observe(INVALID_HANDLE_VALUE, current) == -1 && errno == EBADF &&
          GetLastError() == ERROR_INVALID_HANDLE && a::file_same_snapshot(preserved, current) &&
          current.regular == preserved.regular, "failure preserves output");
    check(CloseHandle(another) && CloseHandle(fd) && CloseHandle(distinct) &&
          DeleteFileW(first) && DeleteFileW(second), "close and delete temporary files");
}

#else
#if defined(__APPLE__)
#define TEST_MTIME st_mtimespec
#define TEST_CTIME st_ctimespec
#define TEST_ATIME st_atimespec
#else
#define TEST_MTIME st_mtim
#define TEST_CTIME st_ctim
#define TEST_ATIME st_atim
#endif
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
    ++other.TEST_MTIME.tv_sec;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different modification second only");
    other = reference;
    other.TEST_MTIME.tv_nsec ^= 1;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different modification nanosecond only");
    other = reference;
    ++other.TEST_CTIME.tv_sec;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different change second only");
    other = reference;
    other.TEST_CTIME.tv_nsec ^= 1;
    check(!a::file_same_size_and_times(reference, other) && !a::file_same_snapshot(reference, other),
          "different change nanosecond only");

    // Mode/access-time policy belongs to the caller, not this comparison.
    other = reference;
    other.st_mode ^= S_IXUSR;
    other.TEST_ATIME.tv_nsec ^= 1;
    check(a::file_same_snapshot(reference, other), "unrelated mode and access-time fields");
    other = reference;
    other.TEST_CTIME.tv_nsec ^= 1;
    check(!a::file_same_snapshot(other, reference), "symmetric mismatch");
}

static void set_mtime(int fd, const timespec &mtime) {
    const timespec times[] = {{0, UTIME_OMIT}, mtime};
    check(futimens(fd, times) == 0, "set native timestamp");
}

static void native_test() {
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
    a::FileMetadata value{}, peer{}, other_file{};
    check(a::file_observe(fd, value) == 0 && a::file_observe(another, peer) == 0 &&
          a::file_observe(alternate, other_file) == 0, "already-open portable observations");
    portable_fields(value);
    check(value.regular && value.data.size == 3 && value.identity.volume == uint64_t(saved.st_dev) &&
          value.identity.low == uint64_t(saved.st_ino) && value.identity.high == 0 &&
          value.data.modified == saved.TEST_MTIME.tv_sec && value.data.modified_fraction == uint32_t(saved.TEST_MTIME.tv_nsec) &&
          value.data.changed == saved.TEST_CTIME.tv_sec && value.data.changed_fraction == uint32_t(saved.TEST_CTIME.tv_nsec),
          "exact POSIX conversion");
    check(a::file_same_snapshot(value, peer) && !a::file_same_identity(value, other_file),
          "portable identity: duplicate vs distinct equal-size file");
    const auto preserved = value;
    check(a::file_observe(-1, value) == -1 && errno == EBADF &&
          a::file_same_snapshot(value, preserved) && value.regular == preserved.regular,
          "invalid fd leaves observation unchanged");
    check(a::file_same_snapshot(saved, current), "same unchanged file");
    check(!a::file_same_identity(saved, distinct) && !a::file_same_snapshot(saved, distinct),
          "distinct native file of equal length");
    char bytes[3]{};
    check(pread(fd, bytes, sizeof(bytes), 0) == 3 && fstat(fd, &current) == 0 &&
          a::file_same_snapshot(saved, current), "ordinary read leaves comparison unchanged");

    // Use filesystem-provided timestamps, then change within the same second.
    const timespec initial_time{saved.TEST_MTIME.tv_sec, 123456789};
    const timespec changed_time{initial_time.tv_sec, 123456790};
    set_mtime(fd, initial_time);
    check(fstat(fd, &saved) == 0 && a::file_observe(fd, value) == 0, "native timestamp observation");
    set_mtime(fd, changed_time);
    check(fstat(fd, &current) == 0 && a::file_observe(fd, peer) == 0, "changed timestamp observation");
    check(value.data.modified == peer.data.modified && value.data.modified_fraction == uint32_t(initial_time.tv_nsec) &&
          peer.data.modified_fraction == uint32_t(changed_time.tv_nsec) && a::file_same_identity(value, peer) &&
          !a::file_same_size_and_times(value, peer), "portable same-second nanosecond difference");
    check(saved.TEST_MTIME.tv_sec == current.TEST_MTIME.tv_sec &&
          saved.TEST_MTIME.tv_nsec == initial_time.tv_nsec &&
          current.TEST_MTIME.tv_nsec == changed_time.tv_nsec &&
          a::file_same_identity(saved, current) &&
          !a::file_same_size_and_times(saved, current), "same-second nanosecond difference");

    saved = current;
    check(ftruncate(fd, 7) == 0 && fstat(fd, &current) == 0 &&
          current.st_size == 7 && a::file_same_identity(saved, current) &&
          !a::file_same_snapshot(saved, current), "same file changed size");
    check(a::file_observe(fd, value) == 0 && value.data.size == 7 && a::file_same_identity(value, peer),
          "portable same file changed size");
    check(close(another) == 0 && close(fd) == 0 && close(alternate) == 0, "close all descriptors");
}
#undef TEST_MTIME
#undef TEST_CTIME
#undef TEST_ATIME
#endif

int main() {
    native_test();
    puts("file metadata: exact field policies, live descriptor identity, same-second nanoseconds and data changes PASS");
}
