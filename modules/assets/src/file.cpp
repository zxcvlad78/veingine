#include "veingine/assets/file.hpp"
#include "internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace veingine::assets::detail {
int open_confined_path(int root, const char *path, uint64_t flags) {
    if (root < 0) {
        errno = EBADF;
        return -1;
    }
    const open_how how{flags, 0, RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS};
    long result;
    do {
        result = syscall(SYS_openat2, root, path, &how, sizeof(how));
    } while (result < 0 && errno == EINTR);
    return result < 0 ? -1 : static_cast<int>(result);
}
// The caller hands off an O_PATH pin; inspect before opening for data.
int reopen_regular(int pinned) {
    if (pinned < 0)
        return -1;
    struct stat expected{};
    if (fstat(pinned, &expected) < 0) {
        const int error = errno;
        close(pinned);
        errno = error;
        return -1;
    }
    if (!S_ISREG(expected.st_mode)) {
        close(pinned);
        errno = EINVAL;
        return -1;
    }
    char proc_path[sizeof("/proc/self/fd/") + sizeof(int) * 3];
    int n = snprintf(proc_path, sizeof(proc_path), "/proc/self/fd/%d", pinned);
    if (n < 0 || size_t(n) >= sizeof(proc_path)) {
        close(pinned);
        errno = EOVERFLOW;
        return -1;
    }
    int fd;
    do {
        fd = open(proc_path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        const int error = errno;
        close(pinned);
        errno = error;
        return -1;
    }
    struct stat actual{};
    const int stat_result = fstat(fd, &actual);
    const int error = errno;
    close(pinned);
    if (stat_result < 0 || !S_ISREG(actual.st_mode) || actual.st_dev != expected.st_dev ||
        actual.st_ino != expected.st_ino) {
        close(fd);
        errno = stat_result < 0 ? error : EAGAIN;
        return -1;
    }
    return fd;
}
} // namespace veingine::assets::detail

namespace veingine::assets {
int open_regular_readonly(const char *path) {
    if (!path || !*path) {
        errno = EINVAL;
        return -1;
    }
    int pinned;
    do {
        pinned = open(path, O_PATH | O_CLOEXEC);
    } while (pinned < 0 && errno == EINTR);
    return detail::reopen_regular(pinned);
}
} // namespace veingine::assets
