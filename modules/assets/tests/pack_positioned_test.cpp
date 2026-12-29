#include "veingine/assets/pack.hpp"
#include "veingine/assets/file_metadata.hpp"
#include "veingine/threading/thread.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#if defined(__linux__)
namespace { unsigned fault_write{}; bool fault_flush{}; }
extern "C" ssize_t __real_pwrite(int,const void *,size_t,off_t);
extern "C" int __real_fsync(int);
extern "C" ssize_t __wrap_pwrite(int fd,const void *data,size_t bytes,off_t offset) {
    if(fault_write==1){fault_write=2;return __real_pwrite(fd,data,bytes>2?2:bytes,offset);}
    if(fault_write==2){errno=EIO;return -1;}
    return __real_pwrite(fd,data,bytes,offset);
}
extern "C" int __wrap_fsync(int fd) {
    if(fault_flush){errno=EIO;return -1;}
    return __real_fsync(fd);
}
#endif

namespace a=veingine::assets;
namespace t=veingine::threading;
namespace {
// Independently authored golden vngpck fixture: 2 entries, exact wire bytes.
constexpr uint8_t golden_pack[]{
    0x56, 0x4e, 0x47, 0x50, 0x43, 0x4b, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x2d, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x5b, 0x47, 0x34,
    0x00, 0x00, 0x00, 0x00, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x05, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x65, 0x6d, 0x70,
    0x74, 0x79, 0x00, 0x05, 0x00, 0x00, 0x00, 0x4c, 0xbb, 0x71, 0x9a, 0x28,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x68, 0x65, 0x6c, 0x6c, 0x6f, 0x00,
};
void check(bool valid,const char *label) {
    if(!valid){fprintf(stderr,"positioned pack: %s (%d)\n",label,errno);abort();}
}
struct Fixture {
#if defined(_WIN32)
    wchar_t path[MAX_PATH]{};
    a::FileNativeHandle source{};
#else
    char path[64]{};
    a::FileNativeHandle source=-1;
#endif
    a::FilePositionedHandle owner=a::file_positioned_empty();
};
void create(Fixture *f,bool malformed,bool empty=false,bool writable=false) {
    uint8_t wire[sizeof(golden_pack)];
    memcpy(wire,golden_pack,sizeof(wire));
    if(malformed)wire[0]^=1;
#if defined(_WIN32)
    wchar_t temp[MAX_PATH]{};
    const DWORD length=GetTempPathW(MAX_PATH,temp);
    check(length&&length<MAX_PATH&&GetTempFileNameW(temp,L"vng",0,f->path),"temp file");
    constexpr DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
    f->source=CreateFileW(f->path,GENERIC_READ|GENERIC_WRITE,sharing,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(f->source!=INVALID_HANDLE_VALUE,"synchronous owner");
    DWORD written{};
    if(!empty)check(WriteFile(f->source,wire,DWORD(sizeof(wire)),&written,nullptr)&&written==sizeof(wire),"golden write");
    check(a::file_positioned_reopen(f->source,writable,&f->owner),"native overlapped read owner");
#else
    memcpy(f->path,"/tmp/veingine-pack-owner-XXXXXX",sizeof("/tmp/veingine-pack-owner-XXXXXX"));
    f->source=mkstemp(f->path);
    check(f->source>=0&&(empty||a::file_write_exact_at(f->source,0,wire,sizeof(wire))),"golden write");
    f->owner=empty&&!writable?open(f->path,O_RDONLY|O_CLOEXEC):fcntl(f->source,F_DUPFD_CLOEXEC,0);
    check(f->owner>=0,"native positioned owner");
#endif
    a::FileMetadata original{},positioned{};
    check(a::file_observe(f->source,original)==0&&a::file_observe(a::file_positioned_native(f->owner),positioned)==0&&
          a::file_same_identity(original,positioned),"same native object");
}
void grow(Fixture *f) {
#if defined(_WIN32)
    DWORD written{};
    check(WriteFile(f->source,"x",1,&written,nullptr)&&written==1,"actual external size change");
#else
    check(a::file_write_exact_at(f->source,sizeof(golden_pack),"x",1),"actual external size change");
#endif
}
void destroy(Fixture *f) {
    a::file_positioned_close(&f->owner);
#if defined(_WIN32)
    check(CloseHandle(f->source)&&DeleteFileW(f->path),"cleanup");
#else
    check(close(f->source)==0&&unlink(f->path)==0,"cleanup");
#endif
}
void expect_size(const Fixture &fixture,int64_t size,const char *label) {
    a::FileMetadata observed{};
    check(a::file_observe(a::file_positioned_native(fixture.owner),observed)==0&&observed.data.size==size,label);
}
void write_fixture(const a::PackLimits &limits) {
    const a::PackMemoryEntry rows[]={{"hello","hello",5},{"empty",nullptr,0}};
    uint64_t expected{};
    check(a::asset_pack_memory_size(rows,2,limits,&expected).status==a::ASSET_OK&&expected==sizeof(golden_pack),"planned size");
    Fixture writable{};create(&writable,false,true,true);
    const auto native=a::file_positioned_native(writable.owner);
    auto result=[&](const a::PackMemoryEntry *entries,uint32_t count,const a::PackLimits &l){
        return a::asset_pack_write_memory_positioned(writable.owner,entries,count,l);
    };
    const a::PackMemoryEntry duplicate[]={rows[0],rows[0]};
    const a::PackMemoryEntry missing[]={{"hello",nullptr,5}};
    auto too_small=limits;too_small.max_package_bytes=sizeof(golden_pack)-1;
    check(result(duplicate,2,limits).status==a::ASSET_INVALID&&
          result(missing,1,limits).status==a::ASSET_INVALID&&
          result(rows,2,too_small).status==a::ASSET_LIMIT,"preflight input rejection");
    expect_size(writable,0,"invalid input leaves empty file");
#if defined(_WIN32)
    check(SetHandleInformation(native,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT),"test inherited output");
    check(result(rows,2,limits).status==a::ASSET_INVALID&&SetHandleInformation(native,HANDLE_FLAG_INHERIT,0),"reject inherited output");
#else
    const int flags=fcntl(native,F_GETFD);
    check(flags>=0&&fcntl(native,F_SETFD,flags&~FD_CLOEXEC)==0,"test inherited output");
    check(result(rows,2,limits).status==a::ASSET_INVALID&&fcntl(native,F_SETFD,flags)==0,"reject inherited output");
    const int status=fcntl(native,F_GETFL);
    check(status>=0&&fcntl(native,F_SETFL,status|O_APPEND)==0,"test append mode");
    check(result(rows,2,limits).status==a::ASSET_INVALID&&fcntl(native,F_SETFL,status)==0,"reject append mode");
    check(lseek(native,7,SEEK_SET)==7,"position sentinel");
#endif
    expect_size(writable,0,"invalid native state leaves empty file");
    check(result(rows,2,limits).status==a::ASSET_OK&&a::file_positioned_native(writable.owner)==native,"borrowed native output");
    expect_size(writable,sizeof(golden_pack),"exact wire size");
#if !defined(_WIN32)
    check(lseek(native,0,SEEK_CUR)==7,"native position unchanged");
#endif
    uint8_t bytes[sizeof(golden_pack)]{};
    check(a::file_read_exact_at(writable.owner,0,bytes,sizeof(bytes))&&!memcmp(bytes,golden_pack,sizeof(bytes)),"golden authored wire");
    check(result(rows,2,limits).status==a::ASSET_INVALID,"existing bytes never replaced");
    check(a::file_read_exact_at(writable.owner,0,bytes,sizeof(bytes))&&!memcmp(bytes,golden_pack,sizeof(bytes)),"existing bytes preserved");
    a::AssetPack *pack{};
    check(a::asset_pack_open_positioned(&writable.owner,limits,&pack).status==a::ASSET_OK&&pack,"actual native writer to reader");
    char payload[5]{};
    check(a::asset_pack_read(pack,"hello",payload,sizeof(payload)).status==a::ASSET_OK&&!memcmp(payload,"hello",5),"native roundtrip payload");
    a::asset_pack_close(pack);destroy(&writable);

    Fixture readonly{};create(&readonly,false,true,false);
    check(a::asset_pack_write_memory_positioned(readonly.owner,rows,2,limits).status!=a::ASSET_OK,"readonly output refused");
    expect_size(readonly,0,"readonly leaves empty file");destroy(&readonly);
    Fixture empty{};create(&empty,false,true,true);
    check(a::asset_pack_write_memory_positioned(empty.owner,nullptr,0,limits).status==a::ASSET_OK,"empty archive");
    pack=nullptr;
    check(a::asset_pack_open_positioned(&empty.owner,limits,&pack).status==a::ASSET_OK&&a::asset_pack_count(pack)==0,"empty archive roundtrip");
    a::asset_pack_close(pack);destroy(&empty);
#if defined(__linux__)
    Fixture partial{};create(&partial,false,true,true);
    fault_write=1;
    const auto failed=a::asset_pack_write_memory_positioned(partial.owner,rows,2,limits);
    fault_write=0;
    check(failed.status==a::ASSET_IO&&failed.detail==EIO,"native short write then I/O error");
    expect_size(partial,42,"partial file retained for caller cleanup");
    check(a::asset_pack_write_memory_positioned(partial.owner,rows,2,limits).status==a::ASSET_INVALID,"partial file not overwritten");
    destroy(&partial);
    Fixture flushing{};create(&flushing,false,true,true);
    fault_flush=true;
    const auto unflushed=a::asset_pack_write_memory_positioned(flushing.owner,rows,2,limits);
    fault_flush=false;
    check(unflushed.status==a::ASSET_IO&&unflushed.detail==EIO,"failed native flush is not success");
    expect_size(flushing,sizeof(golden_pack),"full unflushed file retained for caller cleanup");destroy(&flushing);
#endif
}
void *reader(void *opaque) {
    auto *pack=static_cast<a::AssetPack *>(opaque);
    const auto *entry=a::asset_pack_find(pack,"hello");
    check(entry&&entry->size==5,"stable entry");
    for(unsigned i=0;i<64;++i) {
        char bytes[5]{};
        check(a::asset_pack_read_entry(pack,entry,bytes,sizeof(bytes)).status==a::ASSET_OK&&!memcmp(bytes,"hello",5),"native shared positioned read");
    }
    return nullptr;
}
}
int main() {
    constexpr a::PackLimits limits{8,512,64,256,1024};
#if !defined(_WIN32)
    int ends[2]{};
    check(pipe(ends)==0,"native nonregular object");
    check(fcntl(ends[0],F_SETFD,FD_CLOEXEC)==0&&fcntl(ends[0],F_SETFL,O_NONBLOCK)==0,"private nonregular owner");
    a::FilePositionedHandle nonregular=ends[0];a::AssetPack *rejected{};
    check(a::asset_pack_open_positioned(&nonregular,limits,&rejected).status==a::ASSET_INVALID&&
          !rejected&&nonregular==ends[0],"reject nonregular before payload read");
    a::file_positioned_close(&nonregular);
    close(ends[1]);
#endif
    write_fixture(limits);
    Fixture bad{};create(&bad,true);
    const auto old_bad=a::file_positioned_native(bad.owner);
    a::AssetPack *pack{};
    check(a::asset_pack_open_positioned(&bad.owner,limits,&pack).status==a::ASSET_DECODE&&!pack&&
          a::file_positioned_native(bad.owner)==old_bad,"malformed ownership rollback");
    a::FileMetadata observed{};
    check(a::file_observe(old_bad,observed)==0&&observed.regular,"failed parse retains native owner");
    destroy(&bad);

    Fixture good{};create(&good,false);
    const auto old_good=a::file_positioned_native(good.owner);
#if defined(_WIN32)
    check(SetHandleInformation(old_good,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT),"test inheritable owner");
#else
    const int old_flags=fcntl(old_good,F_GETFD);
    check(old_flags>=0&&fcntl(old_good,F_SETFD,old_flags&~FD_CLOEXEC)==0,"test inheritable owner");
#endif
    check(a::asset_pack_open_positioned(&good.owner,limits,&pack).status==a::ASSET_INVALID&&!pack&&
          a::file_positioned_native(good.owner)==old_good,"inheritable owner rejected and retained");
#if defined(_WIN32)
    check(SetHandleInformation(old_good,HANDLE_FLAG_INHERIT,0),"restore native flag");
#else
    check(fcntl(old_good,F_SETFD,old_flags)==0,"restore native flag");
#endif
    auto invalid=limits;invalid.max_entries=0;
    check(a::asset_pack_open_positioned(&good.owner,invalid,&pack).status==a::ASSET_INVALID&&!pack&&
          a::file_positioned_native(good.owner)==old_good,"invalid limit no consumption");
    check(a::asset_pack_open_positioned(&good.owner,limits,&pack).status==a::ASSET_OK&&pack&&
          !a::file_positioned_assigned(good.owner),"successful publication consumes native owner");
    check(a::asset_pack_count(pack)==2&&a::asset_pack_find(pack,"empty")&&
          a::asset_pack_read(pack,"empty",nullptr,0).status==a::ASSET_OK,"empty payload");
    auto *stable=pack;
    check(a::asset_pack_open_positioned(&good.owner,limits,&pack).status==a::ASSET_INVALID&&pack==stable,"occupied output");
    t::Thread workers[4]{};
    for(auto &worker:workers)check(t::thread_start(&worker,reader,pack)==0,"thread");
    for(auto &worker:workers)check(t::thread_join(&worker)==0,"join");
    grow(&good);
    char bytes[5]{};
    check(a::asset_pack_read(pack,"hello",bytes,sizeof(bytes)).status==a::ASSET_IO,"size change rejected");
    a::asset_pack_close(pack);
    check(a::file_observe(old_good,observed)!=0&&errno==EBADF,"native owner consumed on close");
    destroy(&good);
    puts("positioned pack: golden write/read, native preflight and flush, 256 concurrent reads, mutation refusal, ownership rollback PASS");
}
