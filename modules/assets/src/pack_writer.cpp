#include "pack_write_internal.hpp"
#include "pack_format.hpp"
#include "file_io_internal.hpp"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::assets {
using detail::pack_format::header_size;
using detail::pack_format::record_size;
using detail::pack_format::magic;
using detail::pack_format::put64;
using detail::pack_format::crc;
using detail::pack_format::limits_valid;
using detail::pack_format::canonical;
namespace detail {
namespace {
const char *write_key(const void *row,bool memory){
    return memory?static_cast<const PackMemoryEntry *>(row)->key:static_cast<const char *>(row);
}
}
AssetError prepare_write(const char *const *keys,const PackMemoryEntry *entries,uint32_t count,
                         const PackLimits &l,bool memory,bool require_data,PreparedWrite *out){
    if(!out||!limits_valid(l)||(count&&(memory?!entries:!keys)))return {ASSET_INVALID,0};
    if(count>l.max_entries||count>SIZE_MAX/sizeof(void *))return {ASSET_LIMIT,0};
    auto **sorted=static_cast<const void **>(malloc(size_t(count?count:1)*sizeof(void *)));
    auto *scratch=static_cast<char *>(malloc(l.max_path_bytes));
    if(!sorted||!scratch){free(sorted);free(scratch);return {ASSET_MEMORY,0};}
    auto fail=[&](AssetStatus status){free(sorted);free(scratch);return AssetError{status,0};};
    size_t table_size=0;
    uint64_t payload=header_size;
    for(uint32_t i=0;i<count;++i){
        const auto *key=memory?entries[i].key:keys[i];
        const size_t n=key?strnlen(key,l.max_path_bytes):0;
        if(!canonical(key,n,scratch,l.max_path_bytes)||n>UINT32_MAX)return fail(ASSET_INVALID);
        if(record_size+1>l.max_table_bytes-table_size||n>l.max_table_bytes-table_size-record_size-1)
            return fail(ASSET_LIMIT);
        table_size+=record_size+n+1;
        if(memory){
            const auto &entry=entries[i];
            if(require_data&&entry.size&&!entry.data)return fail(ASSET_INVALID);
            if(entry.size>l.max_file_bytes||entry.size>l.max_package_bytes-payload)return fail(ASSET_LIMIT);
            payload+=entry.size;
            sorted[i]=&entry;
        }else sorted[i]=key;
    }
    if(table_size>l.max_package_bytes-payload)return fail(ASSET_LIMIT);
    free(scratch);scratch=nullptr;
    auto compare_keys=[](const void *a,const void *b){
        return strcmp(static_cast<const char *>(*static_cast<const void *const *>(a)),
                      static_cast<const char *>(*static_cast<const void *const *>(b)));
    };
    auto compare_memory=[](const void *a,const void *b){
        return strcmp(static_cast<const PackMemoryEntry *>(*static_cast<const void *const *>(a))->key,
                      static_cast<const PackMemoryEntry *>(*static_cast<const void *const *>(b))->key);
    };
    qsort(sorted,count,sizeof(void *),memory?+compare_memory:+compare_keys);
    for(uint32_t i=1;i<count;++i)
        if(!strcmp(write_key(sorted[i-1],memory),write_key(sorted[i],memory)))return fail(ASSET_INVALID);
    *out={sorted,table_size,payload+table_size,count,memory};
    return {ASSET_OK,0};
}
AssetError emit_prepared_pack(FilePositionedHandle fd,const PreparedWrite &p,const PackLimits &limits,
                              uint8_t *table,DiskPackPayload copy_disk,void *context) {
    uint64_t payload=header_size;size_t at=0;
    for(uint32_t i=0;i<p.count;++i){
        const auto *key=write_key(p.sorted[i],p.memory);
        uint64_t size{};uint32_t sum{};
        if(p.memory){
            const auto &entry=*static_cast<const PackMemoryEntry *>(p.sorted[i]);
            // All memory rows and their bytes remain immutable throughout
            // the synchronous call. One exact transfer, no staging copy.
            size=entry.size;
            if(!file_write_exact_at(fd,payload,entry.data,entry.size))return {ASSET_IO,errno};
            sum=crc(entry.data,entry.size);
        }else{
            const auto error=copy_disk(fd,context,key,payload,limits.max_package_bytes-p.table_size-payload,limits,&size,&sum);
            if(error.status!=ASSET_OK)return error;
        }
        const size_t keylen=strlen(key);auto *r=table+at;
        write_u32_le(r,uint32_t(keylen));write_u32_le(r+4,sum);put64(r+8,payload);put64(r+16,size);
        memcpy(r+record_size,key,keylen+1);at+=record_size+keylen+1;payload+=size;
    }
    uint8_t h[header_size]{};memcpy(h,magic,8);write_u32_le(h+12,p.count);
    put64(h+16,payload);put64(h+24,p.table_size);write_u32_le(h+32,crc(table,p.table_size));
    if(!file_write_exact_at(fd,0,h,sizeof(h))||!file_write_exact_at(fd,payload,table,p.table_size))return {ASSET_IO,errno};
    return {ASSET_OK,0};
}
}
using detail::PreparedWrite;
using detail::prepare_write;
AssetError asset_pack_memory_size(const PackMemoryEntry *entries,uint32_t count,const PackLimits &l,uint64_t *out){
    if(!out)return {ASSET_INVALID,0};
    PreparedWrite prepared{};
    const auto error=prepare_write(nullptr,entries,count,l,true,false,&prepared);
    if(error.status==ASSET_OK){*out=prepared.package_size;free(prepared.sorted);}
    return error;
}
AssetError asset_pack_write_memory_positioned(FilePositionedHandle destination,const PackMemoryEntry *entries,
                                              uint32_t count,const PackLimits &limits) {
    if(!file_positioned_assigned(destination))return {ASSET_INVALID,0};
    const auto native=file_positioned_native(destination);
    FileMetadata before{};
    if(!detail::file_native_positioned_write_preflight(destination))return {ASSET_INVALID,errno};
    if(file_observe(native,before)!=0)return {ASSET_IO,errno};
    if(!before.regular||before.data.size!=0)return {ASSET_INVALID,0};

    PreparedWrite prepared{};
    auto result=prepare_write(nullptr,entries,count,limits,true,true,&prepared);
    if(result.status!=ASSET_OK)return result;
    auto *table=static_cast<uint8_t *>(malloc(prepared.table_size?prepared.table_size:1));
    if(!table){free(prepared.sorted);return {ASSET_MEMORY,0};}
    result=detail::emit_prepared_pack(destination,prepared,limits,table,nullptr,nullptr);
    free(table);free(prepared.sorted);
    if(result.status!=ASSET_OK)return result;
    if(!detail::file_native_positioned_flush(destination))return {ASSET_IO,errno};
    FileMetadata after{};
    if(file_observe(native,after)!=0)return {ASSET_IO,errno};
    if(!after.regular||!file_same_identity(before,after)||after.data.size<0||
       uint64_t(after.data.size)!=prepared.package_size)return {ASSET_IO,EAGAIN};
    return {ASSET_OK,0};
}
}
