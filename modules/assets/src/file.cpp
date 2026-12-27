#include "veingine/assets/file_metadata.hpp"
#include "veingine/assets/file.hpp"
#include "internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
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
    if (stat_result < 0 || !S_ISREG(actual.st_mode) || !file_same_identity(actual, expected)) {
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
namespace {
bool regular_or_absent(const char *path,bool create_only) {
    struct stat status{};
    if(lstat(path,&status)==0){
        if(create_only){errno=EEXIST;return false;}
        if(!S_ISREG(status.st_mode)){errno=EINVAL;return false;}
        return true;
    }
    return errno==ENOENT;
}
}
bool write_file_atomic(const char *path,bool create_only,FileWriter writer,void *context){
    if(!path||!*path||!writer){errno=EINVAL;return false;}
    if(!regular_or_absent(path,create_only))return false;
    constexpr char suffix[]=".tmp.XXXXXX";
    const size_t n=strlen(path);
    if(n>SIZE_MAX-sizeof(suffix)){errno=EOVERFLOW;return false;}
    auto *temp=static_cast<char *>(malloc(n+sizeof(suffix)));
    if(!temp){errno=ENOMEM;return false;}
    memcpy(temp,path,n);memcpy(temp+n,suffix,sizeof(suffix));
    const int fd=mkostemp(temp,O_CLOEXEC);
    int error=0;
    if(fd<0)error=errno?errno:EIO;
    else{
        FILE *file=fdopen(fd,"wb");
        if(!file){
            error=errno?errno:EIO;
            close(fd);
        }else{
            // The caller borrows the stream. Contain native exceptions before
            // any publication; always consume our stream exactly once.
            bool written=false;
            errno=0;
            try{written=writer(file,context);}
            catch(...){error=EIO;}
            if(!error){
                if(ferror(file))error=errno?errno:EIO;
                else if(!written)error=errno?errno:ECANCELED;
            }
            if(!error&&fflush(file)!=0)error=errno?errno:EIO;
            if(!error&&fsync(fd)!=0)error=errno?errno:EIO;
            const int closed=fclose(file);
            if(closed!=0&&!error)error=errno?errno:EIO;
            if(!error){
                const bool published=create_only?
                    renameat2(AT_FDCWD,temp,AT_FDCWD,path,RENAME_NOREPLACE)==0:
                    regular_or_absent(path,false)&&rename(temp,path)==0;
                if(!published)error=errno?errno:EIO;
            }
        }
        // Keep the first failure status even if cleanup reports another.
        if(error)unlink(temp);
    }
    free(temp);
    if(error)errno=error;
    return !error;
}
} // namespace veingine::assets
