#include "veingine/assets/file_io.hpp"
#include "veingine/assets/file_metadata.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/assets/file.hpp"
#include "internal.hpp"
#include "pack_format.hpp"
#include "pack_write_internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
namespace veingine::assets {
static_assert(sizeof(off_t)>=8);
using detail::pack_format::crc_update;
using detail::pack_format::snapshot;
using detail::PreparedWrite;
using detail::prepare_write;
namespace {
AssetError copy_disk_payload(FilePositionedHandle fd,void *context,const char *key,uint64_t offset,uint64_t remaining,
                             const PackLimits &limits,uint64_t *out_size,uint32_t *out_crc){
    const int rootfd=*static_cast<const int *>(context);
    const int source=detail::reopen_regular(detail::open_confined_path(rootfd,key,O_PATH|O_CLOEXEC));
    FileMetadata before{};
    if(source<0||file_observe(source,before)!=0||before.data.size<0){
        const int error=errno;if(source>=0)close(source);return {ASSET_IO,error};
    }
    const uint64_t size=uint64_t(before.data.size);
    if(size>limits.max_file_bytes||size>remaining){
        close(source);return {ASSET_LIMIT,0};
    }
    uint8_t buffer[65536];
    uint64_t read=0;uint32_t sum=UINT32_MAX;bool ok=true;
    while(read<size){
        const size_t part=size-read>sizeof(buffer)?sizeof(buffer):size_t(size-read);
        if(!file_read_exact_at(source,read,buffer,part)||!file_write_exact_at(fd,offset+read,buffer,part)){ok=false;break;}
        sum=crc_update(sum,buffer,part);read+=part;
    }
    ok=ok&&snapshot(source,before);close(source);
    if(!ok)return {ASSET_IO,EAGAIN};
    *out_size=size;*out_crc=~sum;return {ASSET_OK,0};
}
AssetError publish_pack(const char *dest,int rootfd,const PreparedWrite &prepared,const PackLimits &limits){
    const size_t table_size=prepared.table_size;
    auto *table=static_cast<uint8_t *>(malloc(table_size?table_size:1));
    if(!table)return {ASSET_MEMORY,0};
    struct WriteContext {
        const PreparedWrite *prepared;
        const PackLimits *limits;
        uint8_t *table;
        int rootfd;
        AssetError error;
    } context{&prepared,&limits,table,rootfd,{ASSET_OK,0}};
    const bool published=write_file_atomic(dest,true,[](FILE *stream,void *opaque){
        auto &w=*static_cast<WriteContext *>(opaque);
        const int fd=fileno(stream);
        if(fd<0){w.error={ASSET_IO,errno};return false;}
        w.error=detail::emit_prepared_pack(fd,*w.prepared,*w.limits,w.table,copy_disk_payload,&w.rootfd);
        return w.error.status==ASSET_OK;
    },&context);
    const int error=errno;free(table);
    return published?AssetError{ASSET_OK,0}:context.error.status!=ASSET_OK?context.error:AssetError{ASSET_IO,error};
}
}
AssetError asset_pack_write(const char *root,const char *dest,const char *const *keys,uint32_t count,const PackLimits &l){
    if(!root||!dest||!*dest)return {ASSET_INVALID,0};
    PreparedWrite prepared{};
    auto result=prepare_write(keys,nullptr,count,l,false,false,&prepared);
    if(result.status!=ASSET_OK)return result;
    const int rootfd=open(root,O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if(rootfd<0){const int error=errno;free(prepared.sorted);return {ASSET_IO,error};}
    result=publish_pack(dest,rootfd,prepared,l);
    close(rootfd);free(prepared.sorted);return result;
}
AssetError asset_pack_write_memory(const char *dest,const PackMemoryEntry *entries,uint32_t count,const PackLimits &l){
    if(!dest||!*dest)return {ASSET_INVALID,0};
    PreparedWrite prepared{};
    auto result=prepare_write(nullptr,entries,count,l,true,true,&prepared);
    if(result.status!=ASSET_OK)return result;
    result=publish_pack(dest,-1,prepared,l);
    free(prepared.sorted);return result;
}
}
