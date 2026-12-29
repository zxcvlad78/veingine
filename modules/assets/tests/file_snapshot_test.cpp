#include "veingine/assets/file_snapshot.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
namespace a=veingine::assets;
namespace {
constexpr char payload[]{'a',0,'b','c'};
void check(bool value,const char *label){
    if(!value){fprintf(stderr,"native file snapshot: %s errno=%d\n",label,errno);abort();}
}
a::FilePositionedHandle loan(a::FileNativeHandle original){
#if defined(_WIN32)
    a::FilePositionedHandle result{};
    check(a::file_positioned_reopen(original,false,&result),"native positioned reopen of admitted fixture");
    return result;
#else
    const int fd=fcntl(original,F_DUPFD_CLOEXEC,0);
    check(fd>=0,"duplicate positioned fixture owner");return fd;
#endif
}
void closed(a::FilePositionedHandle file){
#if defined(_WIN32)
    DWORD flags{};check(!GetHandleInformation(a::file_positioned_native(file),&flags)&&GetLastError()==ERROR_INVALID_HANDLE,"consumed native owner");
#else
    check(fcntl(file,F_GETFD)<0&&errno==EBADF,"consumed native owner");
#endif
}
void append_byte(a::FileNativeHandle original){
    const char extra='e';
#if defined(_WIN32)
    LARGE_INTEGER zero{};DWORD written{};
    check(SetFilePointerEx(original,zero,nullptr,FILE_END)&&WriteFile(original,&extra,1,&written,nullptr)&&written==1,"ordinary fixture append");
#else
    check(pwrite(original,&extra,1,sizeof(payload))==1,"ordinary fixture append");
#endif
}
struct CallbackState {uint32_t calls;};
a::AssetError exact(a::FilePositionedHandle input,uint64_t size,void *opaque){
    auto &ctx=*static_cast<CallbackState *>(opaque);++ctx.calls;
    char bytes[sizeof(payload)]{};
    check(size==sizeof(bytes)&&a::file_read_exact_at(input,2,bytes+2,2)&&a::file_read_exact_at(input,0,bytes,2)&&!memcmp(bytes,payload,sizeof(payload)),"positioned exact data and size");
    return {a::ASSET_OK,0};
}
a::AssetError reject(a::FilePositionedHandle,uint64_t,void *){return {a::ASSET_LIMIT,0};}
a::AssetError exception(a::FilePositionedHandle,uint64_t,void *){throw 7;}
a::AssetError changed(a::FilePositionedHandle input,uint64_t size,void *opaque){
    CallbackState ctx{};exact(input,size,&ctx);
    append_byte(*static_cast<a::FileNativeHandle *>(opaque));return {a::ASSET_OK,0};
}
}
int main(){
#if defined(_WIN32)
    wchar_t directory[MAX_PATH]{},path[MAX_PATH]{};
    const DWORD length=GetTempPathW(MAX_PATH,directory);
    check(length&&length<MAX_PATH&&GetTempFileNameW(directory,L"vng",0,path),"native temp name");
    constexpr DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
    a::FileNativeHandle original=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,sharing,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(original!=INVALID_HANDLE_VALUE,"fixture file owner");
    DWORD written{};LARGE_INTEGER offset{};offset.QuadPart=1;
    check(WriteFile(original,payload,sizeof(payload),&written,nullptr)&&written==sizeof(payload)&&SetFilePointerEx(original,offset,nullptr,FILE_BEGIN),"ordinary fixture content/cursor");
#else
    char path[]="/tmp/veingine-file-snapshot-XXXXXX";
    a::FileNativeHandle original=mkstemp(path);
    check(original>=0&&write(original,payload,sizeof(payload))==sizeof(payload)&&lseek(original,1,SEEK_SET)==1,"ordinary fixture content/cursor");
#endif
    CallbackState callbacks{};
    auto file=loan(original);const auto first=file;
    check(a::read_file_snapshot(&file,nullptr,nullptr).status==a::ASSET_INVALID&&a::file_positioned_assigned(file),"invalid callback preserves owner");
    check(a::read_file_snapshot(&file,exact,&callbacks).status==a::ASSET_OK&&callbacks.calls==1&&!a::file_positioned_assigned(file),"snapshot success consumes owner");closed(first);
#if defined(_WIN32)
    LARGE_INTEGER zero{},current{};check(SetFilePointerEx(original,zero,&current,FILE_CURRENT)&&current.QuadPart==1,"independent original cursor");
#else
    check(lseek(original,0,SEEK_CUR)==1,"positioned borrow leaves original cursor");
#endif
    file=loan(original);auto old=file;a::FileBytes result{};
    check(a::read_file_snapshot_bytes(&file,0,false,&result).status==a::ASSET_INVALID&&a::file_positioned_assigned(file),"invalid budget preserves owner");
    check(a::read_file_snapshot_bytes(&file,sizeof(payload),true,&result).status==a::ASSET_OK&&result.size==sizeof(payload)&&
          !memcmp(result.bytes,payload,result.size)&&!result.bytes[result.size]&&!a::file_positioned_assigned(file),"bounded raw binary snapshot with terminator");closed(old);
    file=loan(original);old=file;const auto *bytes=result.bytes;
    check(a::read_file_snapshot_bytes(&file,sizeof(payload),false,&result).status==a::ASSET_INVALID&&result.bytes==bytes&&a::file_positioned_assigned(file),"occupied output and owner unchanged");
    a::free_file_bytes(&result);
    check(a::read_file_snapshot_bytes(&file,sizeof(payload)-1,false,&result).status==a::ASSET_LIMIT&&!result.bytes&&!result.size&&!a::file_positioned_assigned(file),"budget refusal consumes owner");closed(old);
    file=loan(original);old=file;
    check(a::read_file_snapshot(&file,reject,nullptr).status==a::ASSET_LIMIT&&!a::file_positioned_assigned(file),"callback refusal consumes owner");closed(old);
    file=loan(original);old=file;
    const auto thrown=a::read_file_snapshot(&file,exception,nullptr);
    check(thrown.status==a::ASSET_IO&&thrown.detail==EIO&&!a::file_positioned_assigned(file),"callback exception contained");closed(old);
    file=loan(original);old=file;
#if defined(_WIN32)
    check(SetHandleInformation(a::file_positioned_native(file),HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT),"fixture inheritance edit");
#else
    check(fcntl(file,F_SETFD,0)==0,"fixture inheritance edit");
#endif
    const auto inherited=a::read_file_snapshot(&file,exact,&callbacks);
    check(inherited.status==a::ASSET_IO&&inherited.detail==EACCES&&callbacks.calls==1&&!a::file_positioned_assigned(file),"inherited owner refused before reader");closed(old);
    file=loan(original);old=file;
    const auto mutation=a::read_file_snapshot(&file,changed,&original);
    check(mutation.status==a::ASSET_IO&&mutation.detail==EAGAIN&&!a::file_positioned_assigned(file),"detectable ordinary fixture size change rejected");closed(old);
    file=loan(original);old=file;
    check(a::read_file_snapshot_bytes(&file,sizeof(payload)+1,false,&result).status==a::ASSET_OK&&result.size==sizeof(payload)+1&&
          !memcmp(result.bytes,payload,sizeof(payload))&&result.bytes[sizeof(payload)]=='e',"subsequent fresh snapshot accepted");closed(old);a::free_file_bytes(&result);
#if defined(_WIN32)
    LARGE_INTEGER beginning{};check(SetFilePointerEx(original,beginning,nullptr,FILE_BEGIN)&&SetEndOfFile(original),"empty fixture");
#else
    check(ftruncate(original,0)==0,"empty fixture");
#endif
    file=loan(original);old=file;
    check(a::read_file_snapshot_bytes(&file,16,true,&result).status==a::ASSET_INVALID&&!result.bytes&&!result.size&&!a::file_positioned_assigned(file),"empty blob refusal");closed(old);
#if defined(_WIN32)
    check(CloseHandle(original)&&DeleteFileW(path),"ordinary fixture cleanup");
#else
    check(close(original)==0&&unlink(path)==0,"ordinary fixture cleanup");
#endif
    puts("native positioned snapshot: exact data, owner and output admission, close, mutation, exception and inheritance PASS");
}
