#include "veingine/assets/file.hpp"
#include "file_open_linux.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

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
