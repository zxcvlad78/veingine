#include "veingine/assets/file_io.hpp"
#include "file_io_internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <unistd.h>

namespace veingine::assets::detail {
int file_native_close_checked(FileNativeHandle fd){
    return close(fd)==0?0:(errno?errno:EIO);
}
bool file_native_noninheritable(FileNativeHandle fd) {
    const int flags = fcntl(fd, F_GETFD);
    if (flags < 0)
        return false;
    if (!(flags & FD_CLOEXEC)) {
        errno = EACCES;
        return false;
    }
    return true;
}
bool file_native_positioned_write_preflight(FilePositionedHandle fd) {
    if(!file_native_noninheritable(fd))return false;
    const int flags=fcntl(fd,F_GETFL);
    if(flags<0)return false;
    if((flags&O_APPEND)||(flags&O_ACCMODE)==O_RDONLY){errno=EINVAL;return false;}
    return true;
}
bool file_native_positioned_flush(FilePositionedHandle fd) {
    int result;
    do {result=fsync(fd);} while(result<0&&errno==EINTR);
    return result==0;
}

}

namespace veingine::assets {
namespace {

template <auto operation, typename Byte>
bool exact_at(int fd, uint64_t offset, Byte *cursor, size_t bytes) {
    static_assert(off_t(-1) < 0 && sizeof(off_t) <= sizeof(uint64_t));
    constexpr uint64_t native_max = (UINT64_C(1) << (sizeof(off_t) * CHAR_BIT - 1)) - 1;
    if (!detail::exact_span(offset, bytes, native_max))
        return false;
    return detail::exact_transfer<SSIZE_MAX>(cursor, bytes, [fd, &offset](Byte *data, size_t count) {
        const ssize_t transferred = operation(fd, data, count, off_t(offset));
        if (transferred > 0)
            offset += uint64_t(transferred);
        return transferred;
    });
}

} // namespace

void file_positioned_close(FilePositionedHandle *file) {
    if (file && file_positioned_assigned(*file)) {
        const auto fd = *file;
        *file = file_positioned_empty();
        (void)detail::file_native_close_checked(fd);
    }
}

bool file_read_exact(int fd, void *output, size_t bytes) {
    return detail::exact_transfer<SSIZE_MAX>(static_cast<uint8_t *>(output), bytes,
                          [fd](uint8_t *p, size_t n) { return read(fd, p, n); });
}

bool file_read_exact_at(int fd, uint64_t offset, void *output, size_t bytes) {
    return exact_at<pread>(fd, offset, static_cast<uint8_t *>(output), bytes);
}

bool file_write_exact_at(int fd, uint64_t offset, const void *input, size_t bytes) {
    return exact_at<pwrite>(fd, offset, static_cast<const uint8_t *>(input), bytes);
}

} // namespace veingine::assets
