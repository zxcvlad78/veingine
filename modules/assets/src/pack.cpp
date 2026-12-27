#include "veingine/assets/pack.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/binary.hpp"
#include "internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#include <nmmintrin.h>
#endif
namespace veingine::assets {
namespace {
static_assert(sizeof(off_t)>=8);
constexpr size_t header_size=40, record_size=24;
constexpr uint8_t magic[8]={'V','N','G','P','C','K',0,1};
uint64_t u64(const uint8_t *p){return uint64_t(read_u32_le(p))|(uint64_t(read_u32_le(p+4))<<32);}
void put64(uint8_t *p,uint64_t v){write_u32_le(p,uint32_t(v));write_u32_le(p+4,uint32_t(v>>32));}
// CRC32C (Castagnoli); 1 KiB constant table avoids eight branches per byte.
struct CrcTable {uint32_t words[256];};
constexpr CrcTable make_crc_table(){
    CrcTable table{};
    for(uint32_t n=0;n<256;++n){
        uint32_t c=n;
        for(unsigned i=0;i<8;++i)c=(c>>1)^(UINT32_C(0x82f63b78)&uint32_t(0-(c&1)));
        table.words[n]=c;
    }
    return table;
}
constexpr auto crc_table=make_crc_table();
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
__attribute__((target("sse4.2"))) uint32_t crc_hardware(uint32_t c,const uint8_t *p,size_t n){
    uint64_t state=c;
    while(n>=sizeof(uint64_t)){
        uint64_t word;memcpy(&word,p,sizeof(word));
        state=_mm_crc32_u64(state,word);p+=sizeof(word);n-=sizeof(word);
    }
    c=uint32_t(state);
    while(n--)c=_mm_crc32_u8(c,*p++);
    return c;
}
#endif
uint32_t crc_update(uint32_t c,const uint8_t *p,size_t n){
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    // CRC32C instruction is optional on x86-64; retain the exact portable path
    // for other CPUs without raising the module's ISA baseline.
    if(__builtin_cpu_supports("sse4.2"))return crc_hardware(c,p,n);
#endif
    while(n--)c=(c>>8)^crc_table.words[(c^*p++)&255u];
    return c;
}
uint32_t crc(const void *p,size_t n){return ~crc_update(UINT32_MAX,static_cast<const uint8_t *>(p),n);}
bool limits_valid(const PackLimits &l){
    return l.max_entries&&l.max_table_bytes>=record_size+2&&l.max_path_bytes>=2&&l.max_file_bytes&&
           l.max_package_bytes>=header_size&&l.max_package_bytes<=uint64_t(INT64_MAX);
}
bool same(const struct stat &a,const struct stat &b){
    return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&
           a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec&&
           a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec;
}
bool snapshot(int fd,const struct stat &saved){struct stat now{};return fstat(fd,&now)==0&&same(saved,now);}
bool read_at(int fd,uint64_t pos,void *out,size_t size){
    auto *p=static_cast<uint8_t *>(out);
    while(size){const size_t n=size>size_t(SSIZE_MAX)?size_t(SSIZE_MAX):size;const ssize_t got=pread(fd,p,n,off_t(pos));
        if(got<0&&errno==EINTR)continue;
        if(got<=0)return false;
        p+=got;pos+=uint64_t(got);size-=size_t(got);
    }return true;
}
bool write_at(int fd,uint64_t pos,const void *in,size_t size){
    auto *p=static_cast<const uint8_t *>(in);
    while(size){const size_t n=size>size_t(SSIZE_MAX)?size_t(SSIZE_MAX):size;const ssize_t got=pwrite(fd,p,n,off_t(pos));
        if(got<0&&errno==EINTR)continue;
        if(got<=0)return false;
        p+=got;pos+=uint64_t(got);size-=size_t(got);
    }return true;
}
bool canonical(const char *key,size_t size,char *scratch,size_t cap){
    // Strict wire paths, unlike AssetServer caller aliases, cannot contain
    // redundant components. A terminator must be inside the validated span.
    if(!key||!size||size>=cap||memchr(key,0,size)||key[size]!=0)return false;
    size_t written{};
    if(!detail::normalize_path(key,scratch,cap,&written)||written!=size||memcmp(key,scratch,size))return false;
    for(size_t i=0;i<size;++i){const auto c=uint8_t(key[i]);if(c<0x20||c==0x7f)return false;}
    return detail::valid_path_utf8(key,size);
}
}
struct AssetPack {int fd;struct stat file;uint32_t count;size_t table_size;uint8_t *table;PackEntry *entries;};
void asset_pack_close(AssetPack *p){if(!p)return;if(p->fd>=0)close(p->fd);free(p->entries);free(p->table);free(p);}
uint32_t asset_pack_count(const AssetPack *p){return p?p->count:0;}
size_t asset_pack_metadata_bytes(const AssetPack *p){return p?sizeof(*p)+size_t(p->count)*sizeof(PackEntry)+p->table_size:0;}
const PackEntry *asset_pack_entry(const AssetPack *p,uint32_t i){return p&&i<p->count?p->entries+i:nullptr;}
const PackEntry *asset_pack_find(const AssetPack *p,const char *key){
    if(!p||!key)return nullptr;
    uint32_t lo=0,hi=p->count;while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(strcmp(p->entries[m].key,key)<0)lo=m+1;else hi=m;}
    return lo<p->count&&!strcmp(p->entries[lo].key,key)?p->entries+lo:nullptr;
}
AssetError asset_pack_open(const char *path,const PackLimits &l,AssetPack **out){
    if(!out||*out||!limits_valid(l))return {ASSET_INVALID,0};
    auto *p=static_cast<AssetPack *>(calloc(1,sizeof(AssetPack)));if(!p)return {ASSET_MEMORY,0};
    p->fd=open_regular_readonly(path);
    auto fail=[&](AssetStatus s){asset_pack_close(p);return AssetError{s,0};};
    if(p->fd<0||fstat(p->fd,&p->file)!=0)return fail(ASSET_IO);
    if(p->file.st_size<0||uint64_t(p->file.st_size)>l.max_package_bytes)return fail(ASSET_LIMIT);
    const uint64_t total=uint64_t(p->file.st_size);uint8_t h[header_size]{};
    if(total<header_size||!read_at(p->fd,0,h,sizeof(h))||memcmp(h,magic,8)||read_u32_le(h+8)!=0)return fail(ASSET_DECODE);
    const uint32_t count=read_u32_le(h+12);const uint64_t start=u64(h+16),length=u64(h+24);
    if(count>l.max_entries||length>l.max_table_bytes||length>SIZE_MAX||count>SIZE_MAX/sizeof(PackEntry))return fail(ASSET_LIMIT);
    if(start<header_size||start>total||length!=total-start||count>length/(record_size+2)||read_u32_le(h+36)!=0)return fail(ASSET_DECODE);
    if(size_t(count)>(SIZE_MAX-sizeof(*p))/sizeof(PackEntry)||length>SIZE_MAX-sizeof(*p)-size_t(count)*sizeof(PackEntry))return fail(ASSET_LIMIT);
    p->count=count;p->table_size=size_t(length);
    if(length)p->table=static_cast<uint8_t *>(malloc(p->table_size));
    if(count)p->entries=static_cast<PackEntry *>(calloc(count,sizeof(PackEntry)));
    auto *scratch=count?static_cast<char *>(malloc(l.max_path_bytes)):nullptr;
    if((length&&!p->table)||(count&&(!p->entries||!scratch))){free(scratch);return fail(ASSET_MEMORY);}
    if(!read_at(p->fd,start,p->table,p->table_size)||crc(p->table,p->table_size)!=read_u32_le(h+32)){free(scratch);return fail(ASSET_DECODE);}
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
    if(!snapshot(p->fd,p->file))return fail(ASSET_IO);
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
    *out=p;return {ASSET_OK,0};
}
namespace {
AssetError read_payload(const AssetPack *p,const PackEntry &e,void *output,size_t size){
    if(size!=e.size||(size&&!output))return {ASSET_INVALID,0};
    if(!snapshot(p->fd,p->file)||!read_at(p->fd,e.offset,output,size)||!snapshot(p->fd,p->file))return {ASSET_IO,EAGAIN};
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
AssetError asset_pack_write(const char *root,const char *dest,const char *const *keys,uint32_t count,const PackLimits &l){
    if(!root||!dest||!*dest||!limits_valid(l)||(count&&!keys))return {ASSET_INVALID,0};
    if(count>l.max_entries||count>SIZE_MAX/sizeof(char *))return {ASSET_LIMIT,0};
    auto **sorted=static_cast<const char **>(malloc(size_t(count?count:1)*sizeof(char *)));
    auto *scratch=static_cast<char *>(malloc(l.max_path_bytes));
    if(!sorted||!scratch){free(sorted);free(scratch);return {ASSET_MEMORY,0};}
    size_t table_size=0;
    for(uint32_t i=0;i<count;++i){
        const size_t n=keys[i]?strnlen(keys[i],l.max_path_bytes):0;
        if(!canonical(keys[i],n,scratch,l.max_path_bytes)||n>UINT32_MAX){free(sorted);free(scratch);return {ASSET_INVALID,0};}
        if(record_size+1>l.max_table_bytes-table_size||n>l.max_table_bytes-table_size-record_size-1){free(sorted);free(scratch);return {ASSET_LIMIT,0};}
        table_size+=record_size+n+1;sorted[i]=keys[i];
    }
    free(scratch);
    qsort(sorted,count,sizeof(char *),[](const void *a,const void *b){return strcmp(*static_cast<const char *const *>(a),*static_cast<const char *const *>(b));});
    for(uint32_t i=1;i<count;++i)if(!strcmp(sorted[i-1],sorted[i])){free(sorted);return {ASSET_INVALID,0};}
    if(table_size>l.max_package_bytes-header_size){free(sorted);return {ASSET_LIMIT,0};}
    auto *table=static_cast<uint8_t *>(malloc(table_size?table_size:1));
    if(!table){free(sorted);return {ASSET_MEMORY,0};}
    const int rootfd=open(root,O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if(rootfd<0){const int error=errno;free(table);free(sorted);return {ASSET_IO,error};}
    struct WriteContext {
        const PackLimits *limits;
        const char **sorted;
        uint8_t *table;
        size_t table_size;
        uint32_t count;
        int rootfd;
        AssetError error;
    } context{&l,sorted,table,table_size,count,rootfd,{ASSET_OK,0}};
    const bool published=write_file_atomic(dest,true,[](FILE *stream,void *opaque){
        auto &w=*static_cast<WriteContext *>(opaque);
        const auto &limits=*w.limits;
        const int fd=fileno(stream);
        auto fail=[&](AssetStatus status,int detail){w.error={status,detail};return false;};
        if(fd<0)return fail(ASSET_IO,errno);
        // Only positional descriptor operations, no buffered stream writes.
        // The shared writer performs flush/fsync/close and no-clobber rename.
        uint64_t payload=header_size;size_t at=0;uint8_t buffer[65536];
        for(uint32_t i=0;i<w.count;++i){
            const int source=detail::reopen_regular(detail::open_confined_path(w.rootfd,w.sorted[i],O_PATH|O_CLOEXEC));
            struct stat before{};
            if(source<0||fstat(source,&before)!=0||before.st_size<0){
                const int error=errno;if(source>=0)close(source);return fail(ASSET_IO,error);
            }
            const uint64_t size=uint64_t(before.st_size);
            if(size>limits.max_file_bytes||size>limits.max_package_bytes-w.table_size-payload){
                close(source);return fail(ASSET_LIMIT,0);
            }
            uint64_t read=0;uint32_t sum=UINT32_MAX;bool ok=true;
            while(read<size){
                const size_t part=size-read>sizeof(buffer)?sizeof(buffer):size_t(size-read);
                if(!read_at(source,read,buffer,part)||!write_at(fd,payload+read,buffer,part)){ok=false;break;}
                sum=crc_update(sum,buffer,part);read+=part;
            }
            ok=ok&&snapshot(source,before);close(source);
            if(!ok)return fail(ASSET_IO,EAGAIN);
            const size_t keylen=strlen(w.sorted[i]);auto *r=w.table+at;
            write_u32_le(r,uint32_t(keylen));write_u32_le(r+4,~sum);put64(r+8,payload);put64(r+16,size);
            memcpy(r+record_size,w.sorted[i],keylen+1);at+=record_size+keylen+1;payload+=size;
        }
        uint8_t h[header_size]{};memcpy(h,magic,8);write_u32_le(h+12,w.count);
        put64(h+16,payload);put64(h+24,w.table_size);write_u32_le(h+32,crc(w.table,w.table_size));
        if(!write_at(fd,0,h,sizeof(h))||!write_at(fd,payload,w.table,w.table_size))return fail(ASSET_IO,errno);
        return true;
    },&context);
    const int error=errno;
    close(rootfd);free(table);free(sorted);
    return published?AssetError{ASSET_OK,0}:context.error.status!=ASSET_OK?context.error:AssetError{ASSET_IO,error};
}
uint32_t crc32c(const void *p,size_t n){return crc(p,n);}
}
