#include "veingine/assets/file_snapshot.hpp"
#include "file_snapshot_internal.hpp"
#include "file_io_internal.hpp"
#include <errno.h>
#include <stdlib.h>

namespace veingine::assets::detail {
int observe_regular_snapshot(FileNativeHandle native,FileMetadata &before){
    if(file_observe(native,before)!=0)return errno?errno:EIO;
    return before.regular&&before.data.size>=0?0:EINVAL;
}
int verify_snapshot(FileNativeHandle native,const FileMetadata &before){
    FileMetadata after{};
    if(file_observe(native,after)!=0)return errno?errno:EIO;
    return after.regular&&file_same_snapshot(before,after)?0:EAGAIN;
}
}
namespace veingine::assets {
AssetError detail::read_owned_snapshot(FilePositionedHandle *owned,FileSnapshotReader reader,void *context,bool verify_inheritance){
    if(!owned||!reader||!file_positioned_assigned(*owned))return {ASSET_INVALID,0};
    const auto file=*owned;*owned=file_positioned_empty();
    const auto native=file_positioned_native(file);
    FileMetadata before{};
    int error=detail::observe_regular_snapshot(native,before);
    if(!error&&verify_inheritance&&!detail::file_native_noninheritable(native))error=errno?errno:EIO;
    AssetError result{error?ASSET_IO:ASSET_OK,error};
    if(!error){
        try{result=reader(file,uint64_t(before.data.size),context);}
        catch(...){result={ASSET_IO,EIO};}
        if(result.status==ASSET_OK){
            error=detail::verify_snapshot(native,before);
            if(error)result={ASSET_IO,error};
        }
    }
    const int close_error=detail::file_native_close_checked(native);
    if(result.status==ASSET_OK&&close_error)result={ASSET_IO,close_error};
    if(result.status==ASSET_IO&&result.detail)errno=result.detail;
    return result;
}
AssetError read_file_snapshot(FilePositionedHandle *owned,FileSnapshotReader reader,void *context){
    return detail::read_owned_snapshot(owned,reader,context,true);
}
namespace {
struct ByteRead {size_t maximum;bool trailing_zero;FileBytes value;};
AssetError read_bytes(FilePositionedHandle input,uint64_t size64,void *opaque){
    auto &ctx=*static_cast<ByteRead *>(opaque);
    if(!size64)return {ASSET_INVALID,0};
    if(size64>ctx.maximum||size64>SIZE_MAX-size_t(ctx.trailing_zero))return {ASSET_LIMIT,0};
    const size_t size=size_t(size64);
    auto *bytes=static_cast<char *>(malloc(size+size_t(ctx.trailing_zero)));
    if(!bytes)return {ASSET_MEMORY,0};
    if(!file_read_exact_at(input,0,bytes,size)){
        const int error=errno?errno:EIO;free(bytes);return {ASSET_IO,error};
    }
    if(ctx.trailing_zero)bytes[size]=0;
    ctx.value={bytes,size};return {ASSET_OK,0};
}
}
AssetError detail::read_owned_snapshot_bytes(FilePositionedHandle *owned,size_t max_bytes,bool trailing_zero,FileBytes *out,bool verify_inheritance){
    if(!max_bytes||!out||out->bytes||out->size)return {ASSET_INVALID,0};
    ByteRead ctx{max_bytes,trailing_zero,{}};
    const auto result=detail::read_owned_snapshot(owned,read_bytes,&ctx,verify_inheritance);
    if(result.status==ASSET_OK)*out=ctx.value;
    else free_file_bytes(&ctx.value);
    return result;
}
AssetError read_file_snapshot_bytes(FilePositionedHandle *owned,size_t max_bytes,bool trailing_zero,FileBytes *out){
    return detail::read_owned_snapshot_bytes(owned,max_bytes,trailing_zero,out,true);
}
void free_file_bytes(FileBytes *out){
    if(out){free(out->bytes);*out={};}
}
}
