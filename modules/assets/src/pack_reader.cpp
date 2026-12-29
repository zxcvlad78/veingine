#include "veingine/assets/pack.hpp"
#if defined(__linux__) && !defined(VEINGINE_ASSETS_POSITIONED_PACK_ONLY)
#include "veingine/assets/file.hpp"
#endif
#include "pack_format.hpp"
#include "file_io_internal.hpp"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::assets {
using detail::pack_format::header_size;
using detail::pack_format::record_size;
using detail::pack_format::magic;
using detail::pack_format::u64;
using detail::pack_format::crc;
using detail::pack_format::limits_valid;
using detail::pack_format::snapshot;
using detail::pack_format::canonical;
struct AssetPack {FilePositionedHandle fd;FileMetadata file;uint32_t count;size_t table_size;uint8_t *table;PackEntry *entries;};
namespace {
void discard_pack(AssetPack *p){free(p->entries);free(p->table);free(p);}
}
void asset_pack_close(AssetPack *p){if(!p)return;file_positioned_close(&p->fd);discard_pack(p);}
uint32_t asset_pack_count(const AssetPack *p){return p?p->count:0;}
size_t asset_pack_metadata_bytes(const AssetPack *p){return p?sizeof(*p)+size_t(p->count)*sizeof(PackEntry)+p->table_size:0;}
const PackEntry *asset_pack_entry(const AssetPack *p,uint32_t i){return p&&i<p->count?p->entries+i:nullptr;}
const PackEntry *asset_pack_find(const AssetPack *p,const char *key){
    if(!p||!key)return nullptr;
    uint32_t lo=0,hi=p->count;while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(strcmp(p->entries[m].key,key)<0)lo=m+1;else hi=m;}
    return lo<p->count&&!strcmp(p->entries[lo].key,key)?p->entries+lo:nullptr;
}
namespace {
AssetError parse_pack(AssetPack *p,FilePositionedHandle *source,const PackLimits &l,AssetPack **out){
    p->fd=*source; // borrow until successful publication
    auto fail=[&](AssetStatus s){discard_pack(p);return AssetError{s,0};};
    if(!file_positioned_assigned(p->fd)||file_observe(file_positioned_native(p->fd),p->file)!=0)return fail(ASSET_IO);
    if(!p->file.regular)return fail(ASSET_INVALID);
    if(p->file.data.size<0||uint64_t(p->file.data.size)>l.max_package_bytes)return fail(ASSET_LIMIT);
    const uint64_t total=uint64_t(p->file.data.size);uint8_t h[header_size]{};
    if(total<header_size||!file_read_exact_at(p->fd,0,h,sizeof(h))||memcmp(h,magic,8)||read_u32_le(h+8)!=0)return fail(ASSET_DECODE);
    const uint32_t count=read_u32_le(h+12);const uint64_t start=u64(h+16),length=u64(h+24);
    if(count>l.max_entries||length>l.max_table_bytes||length>SIZE_MAX||count>SIZE_MAX/sizeof(PackEntry))return fail(ASSET_LIMIT);
    if(start<header_size||start>total||length!=total-start||count>length/(record_size+2)||read_u32_le(h+36)!=0)return fail(ASSET_DECODE);
    if(size_t(count)>(SIZE_MAX-sizeof(*p))/sizeof(PackEntry)||length>SIZE_MAX-sizeof(*p)-size_t(count)*sizeof(PackEntry))return fail(ASSET_LIMIT);
    p->count=count;p->table_size=size_t(length);
    if(length)p->table=static_cast<uint8_t *>(malloc(p->table_size));
    if(count)p->entries=static_cast<PackEntry *>(calloc(count,sizeof(PackEntry)));
    auto *scratch=count?static_cast<char *>(malloc(l.max_path_bytes)):nullptr;
    if((length&&!p->table)||(count&&(!p->entries||!scratch))){free(scratch);return fail(ASSET_MEMORY);}
    if(!file_read_exact_at(p->fd,start,p->table,p->table_size)||crc(p->table,p->table_size)!=read_u32_le(h+32)){free(scratch);return fail(ASSET_DECODE);}
    size_t cursor=0,key_bytes=0;uint64_t payload=header_size;bool valid=true;
    for(uint32_t i=0;i<count&&valid;++i){
        if(p->table_size-cursor<record_size){valid=false;break;}
        const auto *r=p->table+cursor;const uint32_t n=read_u32_le(r);const uint32_t sum=read_u32_le(r+4);
        const uint64_t offset=u64(r+8),size=u64(r+16);cursor+=record_size;
        if(n>=p->table_size-cursor||offset!=payload||size>start-payload||size>l.max_file_bytes){valid=false;break;}
        const auto *key=reinterpret_cast<const char *>(p->table+cursor);
        if(!canonical(key,n,scratch,l.max_path_bytes)||(i&&strcmp(p->entries[i-1].key,key)>=0)){valid=false;break;}
        // The entire wire table passed its CRC check. Compact each validated
        // key to the left of the unread wire records, retaining no duplicate
        // serialized offsets, sizes or checksums in the published pack.
        memmove(p->table+key_bytes,key,size_t(n)+1);
        p->entries[i]={reinterpret_cast<const char *>(p->table+key_bytes),offset,size,sum};
        key_bytes+=size_t(n)+1;cursor+=size_t(n)+1;payload+=size;
    }
    free(scratch);
    if(!valid||cursor!=p->table_size||payload!=start)return fail(ASSET_DECODE);
    if(!snapshot(file_positioned_native(p->fd),p->file))return fail(ASSET_IO);
    if(key_bytes&&key_bytes<p->table_size){
        // No entry or key has escaped yet. If shrinking fails, the compact
        // keys remain valid; continue accounting for the retained allocation.
        if(auto *compact=static_cast<uint8_t *>(realloc(p->table,key_bytes))){
            p->table=compact;p->table_size=key_bytes;
            size_t at=0;
            for(uint32_t i=0;i<count;++i){
                p->entries[i].key=reinterpret_cast<const char *>(compact+at);
                at+=strlen(p->entries[i].key)+1;
            }
        }
    }
    *source=file_positioned_empty();
    *out=p;return {ASSET_OK,0};
}
}
AssetError asset_pack_open_positioned(FilePositionedHandle *source,const PackLimits &l,AssetPack **out){
    if(!source||!file_positioned_assigned(*source)||!out||*out||!limits_valid(l))return {ASSET_INVALID,0};
    if(!detail::file_native_noninheritable(file_positioned_native(*source)))return {ASSET_INVALID,errno};
    auto *p=static_cast<AssetPack *>(calloc(1,sizeof(AssetPack)));if(!p)return {ASSET_MEMORY,0};
    return parse_pack(p,source,l,out);
}
#if defined(__linux__) && !defined(VEINGINE_ASSETS_POSITIONED_PACK_ONLY)
AssetError asset_pack_open(const char *path,const PackLimits &l,AssetPack **out){
    if(!out||*out||!limits_valid(l))return {ASSET_INVALID,0};
    auto *p=static_cast<AssetPack *>(calloc(1,sizeof(AssetPack)));if(!p)return {ASSET_MEMORY,0};
    auto source=open_regular_readonly(path);
    const auto result=parse_pack(p,&source,l,out);
    file_positioned_close(&source);
    return result;
}
#endif
namespace {
AssetError read_payload(const AssetPack *p,const PackEntry &e,void *output,size_t size){
    if(size!=e.size||(size&&!output))return {ASSET_INVALID,0};
    if(!snapshot(file_positioned_native(p->fd),p->file)||!file_read_exact_at(p->fd,e.offset,output,size)||!snapshot(file_positioned_native(p->fd),p->file))return {ASSET_IO,EAGAIN};
    return crc(output,size)==e.crc?AssetError{ASSET_OK,0}:AssetError{ASSET_DECODE,0};
}
}
AssetError asset_pack_read(const AssetPack *p,const char *key,void *output,size_t size){
    const auto *e=asset_pack_find(p,key);
    return e?read_payload(p,*e,output,size):AssetError{ASSET_IO,ENOENT};
}
AssetError asset_pack_read_entry(const AssetPack *p,const PackEntry *entry,void *output,size_t size){
    if(!p||!entry)return {ASSET_INVALID,0};
    // Compare integer offsets, never subtract unrelated C++ pointers or
    // dereference caller metadata before proving exact array membership.
    const uintptr_t base=reinterpret_cast<uintptr_t>(p->entries),address=reinterpret_cast<uintptr_t>(entry);
    if(address<base)return {ASSET_INVALID,0};
    const uintptr_t offset=address-base,index=offset/sizeof(PackEntry);
    if(offset%sizeof(PackEntry)||index>=p->count)return {ASSET_INVALID,0};
    return read_payload(p,p->entries[index],output,size);
}
uint32_t crc32c(const void *p,size_t n){return crc(p,n);}
}
