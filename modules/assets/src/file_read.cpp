#include "veingine/assets/file.hpp"
#include "file_read_internal.hpp"
#include "file_snapshot_internal.hpp"
#include "file_io_internal.hpp"
#include "veingine/assets/file_io.hpp"
#include "veingine/assets/file_metadata.hpp"
#include <errno.h>

namespace veingine::assets {
namespace {
int close_snapshot(int fd,FILE *stream,int error){
    if(stream){if(fclose(stream)!=0&&!error)error=errno?errno:EIO;}
    else {const int closed=detail::file_native_close_checked(fd);if(!error)error=closed;}
    return error;
}
int open_snapshot(const char *path,FileMetadata &before){
    const int fd=open_regular_readonly(path);
    if(fd<0)return -1;
    const int error=detail::observe_regular_snapshot(fd,before);
    if(error){
        errno=close_snapshot(fd,nullptr,error);
        return -1;
    }
    return fd;
}
int finish_snapshot(int fd,FILE *stream,const FileMetadata &before,int error){
    if(!error)error=detail::verify_snapshot(fd,before);
    return close_snapshot(fd,stream,error);
}
}
bool read_file_checked(const char *path,FileReader reader,void *context){
    if(!path||!*path||!reader){errno=EINVAL;return false;}
    FileMetadata before{};
    const int fd=open_snapshot(path,before);
    if(fd<0)return false;
    FILE *stream=fdopen(fd,"rb");
    if(!stream){errno=close_snapshot(fd,nullptr,errno?errno:EIO);return false;}
    int error=0;bool accepted=false;
    errno=0;
    try{accepted=reader(stream,uint64_t(before.data.size),context);}
    catch(...){error=EIO;}
    if(!error){
        if(ferror(stream))error=errno?errno:EIO;
        else if(!accepted)error=errno?errno:ECANCELED;
        else if(fgetc(stream)!=EOF)error=EINVAL;
        else if(ferror(stream))error=errno?errno:EIO;
    }
    error=finish_snapshot(fd,stream,before,error);
    if(error)errno=error;
    return !error;
}
AssetError detail::read_positioned_checked(const char *path,FileSnapshotReader reader,void *context){
    if(!path||!*path||!reader)return {ASSET_INVALID,0};
    auto file=open_regular_readonly(path);
    if(file<0)return {ASSET_IO,errno};
    return detail::read_owned_snapshot(&file,reader,context,false);
}
AssetError read_file_bytes(const char *path,size_t max_bytes,bool trailing_zero,FileBytes *out){
    if(!path||!*path||!max_bytes||!out||out->bytes||out->size)return {ASSET_INVALID,0};
    auto file=open_regular_readonly(path);
    if(file<0)return {ASSET_IO,errno};
    return detail::read_owned_snapshot_bytes(&file,max_bytes,trailing_zero,out,false);
}
} // namespace veingine::assets
