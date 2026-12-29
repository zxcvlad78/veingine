#include "veingine/assets/file_io.hpp"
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

namespace a=veingine::assets;
namespace t=veingine::threading;
static void check(bool valid,const char *label) {
    if(!valid){fprintf(stderr,"Portable file I/O: %s (%d)\n",label,errno);abort();}
}
constexpr size_t region_bytes=8192;
constexpr unsigned workers=4;
struct Region {
    a::FilePositionedHandle fd;
    unsigned index;
};
static void *transfer(void *opaque) {
    auto &region=*static_cast<Region *>(opaque);
    uint8_t data[region_bytes], actual[region_bytes];
    for(size_t i=0;i<sizeof(data);++i)data[i]=uint8_t(i*13+region.index*37);
    const uint64_t offset=uint64_t(region.index)*region_bytes;
    for(unsigned iteration=0;iteration<32;++iteration) {
        check(a::file_write_exact_at(region.fd,offset,data,sizeof(data)),"disjoint native positioned write");
        check(a::file_read_exact_at(region.fd,offset,actual,sizeof(actual))&&!memcmp(data,actual,sizeof(data)),"exact concurrent readback");
    }
    return nullptr;
}
int main() {
#if defined(_WIN32)
    wchar_t directory[MAX_PATH]{},path[MAX_PATH]{};
    const DWORD length=GetTempPathW(MAX_PATH,directory);
    check(length&&length<MAX_PATH&&GetTempFileNameW(directory,L"vng",0,path),"native temp name");
    constexpr DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
    const auto sequential=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,sharing,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(sequential!=INVALID_HANDLE_VALUE,"synchronous owner");
    a::FilePositionedHandle positioned{};
    check(a::file_positioned_reopen(sequential,true,&positioned)&&positioned.native,"same object native overlapped owner");
    const auto metadata_handle=positioned.native;
    DWORD owner_flags{};
    check(GetHandleInformation(metadata_handle,&owner_flags)&&!(owner_flags&HANDLE_FLAG_INHERIT),"noninheritable positioned owner");
    a::FilePositionedHandle rejected{};
    check(!a::file_positioned_reopen(INVALID_HANDLE_VALUE,false,&rejected)&&!rejected.native&&errno==EBADF,"invalid source rollback");
    check(!a::file_positioned_reopen(sequential,false,&positioned)&&positioned.native==metadata_handle&&errno==EINVAL,"occupied output unchanged");
    LARGE_INTEGER zero{},offset{};offset.QuadPart=3;
    check(SetFilePointerEx(sequential,offset,nullptr,FILE_BEGIN),"sequential cursor");
    const a::FileNativeHandle invalid=INVALID_HANDLE_VALUE;
    const a::FilePositionedHandle invalid_positioned{};
#else
    char path[]="/tmp/veingine-io-XXXXXX";
    const auto sequential=mkstemp(path);
    check(sequential>=0,"native temp owner");
    const auto positioned=sequential; // same open file description, position invariant
    const auto metadata_handle=positioned;
    check(lseek(sequential,3,SEEK_SET)==3,"sequential cursor");
    const a::FileNativeHandle invalid=-1;
    const a::FilePositionedHandle invalid_positioned=invalid;
#endif
    a::FileMetadata first{},second{};
    check(a::file_observe(sequential,first)==0&&a::file_observe(metadata_handle,second)==0&&
          first.regular&&second.regular&&a::file_same_identity(first,second),"same regular object");
    t::Thread threads[workers]{};
    Region regions[workers]{};
    for(unsigned i=0;i<workers;++i){
        regions[i]={positioned,i};
        check(t::thread_start(&threads[i],transfer,&regions[i])==0,"start actual concurrent I/O");
    }
    for(auto &thread:threads)check(t::thread_join(&thread)==0,"join transfer");
    char bytes[8]{};
    check(a::file_read_exact(sequential,bytes,sizeof(bytes)),"sequential read at cursor");
    for(size_t i=0;i<sizeof(bytes);++i)check(uint8_t(bytes[i])==uint8_t((i+3)*13),"position retained");
#if defined(_WIN32)
    LARGE_INTEGER current{};
    check(SetFilePointerEx(sequential,zero,&current,FILE_CURRENT)&&current.QuadPart==11,"native synchronous cursor");
#else
    check(lseek(sequential,0,SEEK_CUR)==11,"native shared descriptor cursor");
#endif
    check(a::file_observe(metadata_handle,second)==0&&second.data.size==workers*region_bytes,"exact data length");
    errno=0;
    check(!a::file_read_exact_at(positioned,workers*region_bytes,bytes,1)&&errno==EIO,"EOF");
    errno=0;
    check(!a::file_read_exact_at(positioned,UINT64_MAX,bytes,1)&&errno==EOVERFLOW,"span rejected");
    errno=0;
    check(!a::file_write_exact_at(positioned,0,nullptr,1)&&errno==EINVAL,"nonempty null");
    errno=0;
    check(!a::file_read_exact_at(invalid_positioned,0,bytes,1)&&errno==EBADF,"native invalid handle");
    check(a::file_read_exact_at(invalid_positioned,UINT64_MAX,nullptr,0)&&
          a::file_write_exact_at(invalid_positioned,UINT64_MAX,nullptr,0)&&a::file_read_exact(invalid,nullptr,0),"zero is no-op");
#if defined(_WIN32)
    a::FilePositionedHandle readonly{};
    check(a::file_positioned_reopen(sequential,false,&readonly)&&readonly.native,"read-only positioned owner");
    check(!a::file_write_exact_at(readonly,0,"z",1)&&errno==EACCES,"read-only access enforced by native file");
    a::file_positioned_close(&readonly);
    a::file_positioned_close(&positioned);
    check(!readonly.native&&!positioned.native&&CloseHandle(sequential)&&DeleteFileW(path),"close and remove");
#else
    check(close(sequential)==0&&unlink(path)==0,"close and remove");
#endif
    puts("Portable file I/O: four concurrent disjoint writers/readers, 256 exact transfers, cursor/metadata/EOF/bounds PASS");
}
