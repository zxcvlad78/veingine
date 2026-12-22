#include "internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace veingine::assets::detail {
void queue_push(Queue &q, uint32_t capacity, uint32_t value) {
    q.items[q.write] = value;
    q.write = q.write + 1 == capacity ? 0 : q.write + 1;
    ++q.count;
}
uint32_t queue_pop(Queue &q, uint32_t capacity) {
    const auto v = q.items[q.read];
    q.read = q.read + 1 == capacity ? 0 : q.read + 1;
    --q.count;
    return v;
}
void free_work_payload(AssetServer *s, Work &w) {
    budget_free(s, w.input, w.input_size);
    w.input = nullptr;
    w.input_size = 0;
    arena_clear(&w.arena);
    w.decoded = nullptr;
}
// A single confined path walk prevents intermediate directory-rename escapes
// between separate openat operations. Pin with O_PATH and inspect the inode
// before opening for data, so an attacker cannot make a device/FIFO open cause
// side effects before fstat. Reopen through the owned procfs descriptor, not
// the mutable original path. No insecure compatibility fallback.
static int open_file(int root, const char *path) {
    if (root < 0) {
        errno = EBADF;
        return -1;
    }
    const open_how how{O_PATH | O_CLOEXEC, 0, RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS};
    long result;
    do {
        result = syscall(SYS_openat2, root, path, &how, sizeof(how));
    } while (result < 0 && errno == EINTR);
    if (result < 0)
        return -1;
    const int pinned = static_cast<int>(result);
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
static AssetError read_file(AssetServer *s, Work &work, const char *path) {
    const int fd = open_file(s->root_fd, path);
    if (fd < 0)
        return {ASSET_IO, errno};
    struct stat before{}, after{};
    if (fstat(fd, &before) < 0) {
        const int error = errno;
        close(fd);
        return {ASSET_IO, error};
    }
    if (!S_ISREG(before.st_mode) || before.st_size < 0) {
        close(fd);
        return {ASSET_IO, EINVAL};
    }
    if (uintmax_t(before.st_size) > s->config.max_source_bytes || uintmax_t(before.st_size) > SIZE_MAX) {
        close(fd);
        return {ASSET_LIMIT, 0};
    }
    const size_t size = size_t(before.st_size);
    if (size) {
        AssetStatus status;
        work.input = static_cast<uint8_t *>(budget_alloc(s, size, &status));
        if (!work.input) {
            close(fd);
            return {status, 0};
        }
        work.input_size = size;
    }
    size_t pos = 0;
    while (pos < size) {
        const size_t remaining = size - pos;
        const size_t count = remaining > size_t(SSIZE_MAX) ? size_t(SSIZE_MAX) : remaining;
        const ssize_t n = read(fd, work.input + pos, count);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            const int error = n < 0 ? errno : EIO;
            close(fd);
            return {ASSET_IO, error};
        }
        pos += size_t(n);
    }
    const int rc = fstat(fd, &after);
    const int error = errno;
    close(fd);
    if (rc < 0)
        return {ASSET_IO, error};
    if (before.st_size != after.st_size || before.st_mtim.tv_sec != after.st_mtim.tv_sec ||
        before.st_mtim.tv_nsec != after.st_mtim.tv_nsec || before.st_ctim.tv_sec != after.st_ctim.tv_sec ||
        before.st_ctim.tv_nsec != after.st_ctim.tv_nsec)
        return {ASSET_IO, EAGAIN};
    return {ASSET_OK, 0};
}
void *worker(void *opaque) {
    auto *s = static_cast<AssetServer *>(opaque);
    for (;;) {
        pthread_mutex_lock(&s->mutex);
        while (!s->stopping && !s->jobs.count)
            pthread_cond_wait(&s->available, &s->mutex);
        if (s->stopping) {
            pthread_mutex_unlock(&s->mutex);
            return nullptr;
        }
        const uint32_t index = queue_pop(s->jobs, s->config.max_pending);
        pthread_mutex_unlock(&s->mutex);
        auto &w = s->work[index];
        if (__atomic_load_n(&w.cancel_requested, __ATOMIC_ACQUIRE)) {
            // Last reference disappeared while the job was queued. A key hit
            // may revive it before the owner processes this completion. Keep
            // the untouched memory payload until the owner decides.
            w.skipped = true;
        } else {
            const auto &m = s->meta[w.slot];
            const auto &loader = s->types[s->slots[w.slot].type - 1];
            w.result = m.memory ? AssetError{ASSET_OK, 0} : read_file(s, w, m.key);
            if (w.result.status == ASSET_OK) {
                const AssetInput input{w.input, w.input_size, m.key, m.variant};
                w.result = loader.decode(input, &w.arena, loader.user, &w.decoded);
                if (w.result.status == ASSET_OK && !arena_owns(&w.arena, w.decoded))
                    w.result = {ASSET_DECODE, 0};
            }
            // A rejected decode cannot publish an object. Free its scratch
            // immediately instead of consuming global payload capacity until
            // the next owner pump. Decoders never own external handles.
            if (w.result.status != ASSET_OK) {
                arena_clear(&w.arena);
                w.decoded = nullptr;
            }
            // Source buffers never enter the resident lifetime.
            budget_free(s, w.input, w.input_size);
            w.input = nullptr;
            w.input_size = 0;
        }
        pthread_mutex_lock(&s->mutex);
        queue_push(s->completed, s->config.max_pending, index);
        pthread_mutex_unlock(&s->mutex);
    }
}
} // namespace veingine::assets::detail
