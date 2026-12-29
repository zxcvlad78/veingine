#include "veingine/assets/file_io.hpp"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace a = veingine::assets;

extern "C" ssize_t __real_read(int, void *, size_t);
extern "C" ssize_t __real_pread(int, void *, size_t, off_t);
extern "C" ssize_t __real_pwrite(int, const void *, size_t, off_t);

namespace {
enum class Operation { none, read, pread, pwrite };
constexpr uint32_t no_call = UINT32_MAX;
struct FaultPlan {
    Operation operation{};
    int fd{-1};
    size_t max_positive{};
    uint32_t interrupt_at{no_call}, fail_at{no_call}, calls{};
    int failure{};
    off_t offsets[16]{};
};
FaultPlan plan{};

void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "file I/O: %s\n", label);
        exit(1);
    }
}
void start(Operation op, int fd, size_t max_positive = 0) {
    plan = {};
    plan.operation = op;
    plan.fd = fd;
    plan.max_positive = max_positive;
}
// Only requests against the isolated fixture descriptor are changed.
bool inject(Operation operation, int fd, size_t &count, off_t offset, ssize_t &result) {
    if (operation != plan.operation || fd != plan.fd)
        return false;
    const uint32_t call = plan.calls++;
    check(call < sizeof(plan.offsets) / sizeof(*plan.offsets), "bounded fixture calls");
    plan.offsets[call] = offset;
    if (call == plan.interrupt_at) {
        errno = EINTR;
        result = -1;
        return true;
    }
    if (call == plan.fail_at) {
        if (plan.failure) {
            errno = plan.failure;
            result = -1;
        } else
            result = 0;
        return true;
    }
    if (plan.max_positive && count > plan.max_positive)
        count = plan.max_positive;
    return false;
}
} // namespace

extern "C" ssize_t __wrap_read(int fd, void *out, size_t count) {
    ssize_t result{};
    return inject(Operation::read, fd, count, 0, result) ? result : __real_read(fd, out, count);
}
extern "C" ssize_t __wrap_pread(int fd, void *out, size_t count, off_t offset) {
    ssize_t result{};
    return inject(Operation::pread, fd, count, offset, result) ? result : __real_pread(fd, out, count, offset);
}
extern "C" ssize_t __wrap_pwrite(int fd, const void *in, size_t count, off_t offset) {
    ssize_t result{};
    return inject(Operation::pwrite, fd, count, offset, result) ? result : __real_pwrite(fd, in, count, offset);
}

int main() {
    char path[]="/tmp/veingine-file-io-XXXXXX";
    const int fd=mkstemp(path);
    check(fd>=0 && unlink(path)==0, "private file");
    constexpr char original[]="0123456789abcdefgh";
    constexpr size_t length=sizeof(original)-1;
    check(__real_pwrite(fd, original, length, 0)==ssize_t(length), "seed fixture");
    check(lseek(fd, 0, SEEK_SET)==0, "initial offset");

    char bytes[32]{};
    start(Operation::read, fd, 3);
    plan.interrupt_at=0;
    check(a::file_read_exact(fd, bytes, 10) && !memcmp(bytes, original, 10) &&
          plan.calls==5 && lseek(fd,0,SEEK_CUR)==10, "sequential exact EINTR/partial progress");

    start(Operation::pread, fd, 3);
    plan.interrupt_at=0;
    check(a::file_read_exact_at(fd, 2, bytes, 8) && !memcmp(bytes, original+2, 8) &&
          plan.calls==4 && plan.offsets[0]==2 && plan.offsets[1]==2 &&
          plan.offsets[2]==5 && plan.offsets[3]==8 &&
          lseek(fd,0,SEEK_CUR)==10, "positioned read exact retry and offsets");

    constexpr char replacement[]="ABCDEFGH";
    start(Operation::pwrite, fd, 3);
    plan.interrupt_at=0;
    check(a::file_write_exact_at(fd, 4, replacement, sizeof(replacement)-1) &&
          plan.calls==4 && plan.offsets[0]==4 && plan.offsets[1]==4 &&
          plan.offsets[2]==7 && plan.offsets[3]==10 &&
          lseek(fd,0,SEEK_CUR)==10, "positioned write exact retry and offsets");
    check(__real_pread(fd,bytes,length,0)==ssize_t(length) &&
          !memcmp(bytes,"0123ABCDEFGHcdefgh",length), "exact positioned write contents");

    start(Operation::pread,fd,3);
    plan.fail_at=1;plan.failure=EACCES;
    memset(bytes,'?',sizeof(bytes));
    check(!a::file_read_exact_at(fd,4,bytes,8) && errno==EACCES && plan.calls==2 &&
          !memcmp(bytes,"ABC?",4) && lseek(fd,0,SEEK_CUR)==10,
          "partial read preserves native failure and prefix");

    start(Operation::pwrite,fd,3);
    plan.fail_at=2;plan.failure=ENOSPC;
    check(!a::file_write_exact_at(fd,0,"abcdefgh",8) && errno==ENOSPC &&
          plan.calls==3 && plan.offsets[2]==6 &&
          __real_pread(fd,bytes,length,0)==ssize_t(length) &&
          !memcmp(bytes,"abcdefCDEFGHcdefgh",length),
          "partial write preserves first native error and visible prefix");

    start(Operation::pwrite,fd);
    plan.fail_at=0;plan.failure=0;errno=ERANGE;
    check(!a::file_write_exact_at(fd,0,"z",1) && errno==EIO && plan.calls==1,
          "zero write progress is EIO");

    start(Operation::pread,fd);
    memset(bytes,'?',sizeof(bytes));
    check(!a::file_read_exact_at(fd,length-2,bytes,4) && errno==EIO &&
          plan.calls==2 && !memcmp(bytes,"gh??",4), "native positioned EOF reports EIO");
    check(lseek(fd,off_t(length-2),SEEK_SET)==off_t(length-2), "seek to two remaining bytes");
    start(Operation::read,fd);
    check(!a::file_read_exact(fd,bytes,4) && errno==EIO && plan.calls==2 &&
          lseek(fd,0,SEEK_CUR)==off_t(length), "native sequential EOF reports EIO");

    start(Operation::pread,fd);
    check(a::file_read_exact_at(-1,UINT64_MAX,nullptr,0) &&
          a::file_write_exact_at(-1,UINT64_MAX,nullptr,0) &&
          a::file_read_exact(-1,nullptr,0) && !plan.calls, "empty transfers are no-ops");
    check(!a::file_read_exact_at(fd,UINT64_MAX,bytes,1) && errno==EOVERFLOW && !plan.calls,
          "out of native offset range");
    constexpr uint64_t native_max=(UINT64_C(1)<<(sizeof(off_t)*CHAR_BIT-1))-1;
    check(!a::file_read_exact_at(fd,native_max-1,bytes,2) && errno==EOVERFLOW && !plan.calls,
          "out of native span range");
    start(Operation::pwrite,fd);
    check(!a::file_write_exact_at(fd,native_max,bytes,1) && errno==EOVERFLOW && !plan.calls,
          "positioned write overflow preflight");
    check(!a::file_write_exact_at(fd,0,nullptr,1) && errno==EINVAL && !plan.calls,"nonempty null input");
    start(Operation::read,fd);
    check(!a::file_read_exact(fd,nullptr,1) && errno==EINVAL && !plan.calls,"nonempty null output");
    check(!a::file_read_exact(-1,bytes,1) && errno==EBADF,"native bad descriptor");
    check(close(fd)==0,"close descriptor");
    puts("file I/O: sequential/positioned exact transfers, actual prefixes, EINTR, native errors, EOF and span checks PASS");
}
