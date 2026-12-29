#include "veingine/assets/file_leaf.hpp"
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
#include <wchar.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace a=veingine::assets;
#if defined(__linux__)
namespace {bool reject_pin_close{};unsigned observed_closes{};}
extern "C" int __real_close(int);
extern "C" int __wrap_close(int fd){
    const int result=__real_close(fd);
    if(reject_pin_close&&++observed_closes==1){errno=EIO;return -1;}
    return result;
}
#endif
namespace {
void check(bool value,const char *label){if(!value){fprintf(stderr,"native file leaf: %s errno=%d\n",label,errno);abort();}}
void names(){
    const char *valid[]{"sample.bin",".hidden","ore-01.bin","COM0.txt","\xd1\x80\xd1\x83\xd0\xb4\xd0\xb0.bin"};
    for(auto *name:valid)check(a::file_leaf_name_valid(name,strlen(name)),"portable leaf accepted");
    const char *invalid[]{"",".","..","a/b","a\\b","a:stream","a.","a ","con","NUL.txt","prn.data","aux","COM1","lpt9.txt","COM\xc2\xb9" ".bin","LPT\xc2\xb2","a?b","a*b","a|b","\xc0\x80"};
    for(auto *name:invalid)check(!a::file_leaf_name_valid(name,strlen(name)),"outside portable leaf policy rejected");
    const char embedded[]{'a',0,'b'};check(!a::file_leaf_name_valid(embedded,sizeof(embedded)),"counted embedded NUL refused");
    char long_name[a::file_leaf_name_max+1];memset(long_name,'a',sizeof(long_name));
    check(a::file_leaf_name_valid(long_name,a::file_leaf_name_max)&&!a::file_leaf_name_valid(long_name,sizeof(long_name)),"bounded explicit byte length");
}
#if defined(_WIN32) || defined(__linux__)
constexpr char payload[]{'a',0,'b','c'};
void leaf_fixture(){
#if defined(_WIN32)
    wchar_t temporary[MAX_PATH]{},root[MAX_PATH]{},path[MAX_PATH]{},sub[MAX_PATH]{};
    const DWORD length=GetTempPathW(MAX_PATH,temporary);
    check(length&&length<MAX_PATH&&GetTempFileNameW(temporary,L"vng",0,root)&&DeleteFileW(root)&&CreateDirectoryW(root,nullptr),"ordinary native fixture directory");
    const int file_len=swprintf(path,MAX_PATH,L"%ls\\sample.bin",root),sub_len=swprintf(sub,MAX_PATH,L"%ls\\folder",root);
    check(file_len>0&&file_len<MAX_PATH&&sub_len>0&&sub_len<MAX_PATH&&CreateDirectoryW(sub,nullptr),"ordinary subdirectory fixture");
    constexpr DWORD sharing=FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE;
    const auto original=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,sharing,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    DWORD written{};check(original!=INVALID_HANDLE_VALUE&&WriteFile(original,payload,sizeof(payload),&written,nullptr)&&written==sizeof(payload),"ordinary native fixture file");
    const auto directory=CreateFileW(root,FILE_LIST_DIRECTORY|FILE_TRAVERSE|FILE_READ_ATTRIBUTES|SYNCHRONIZE,sharing,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    check(directory!=INVALID_HANDLE_VALUE,"borrowed native directory handle");
#else
    char root[]="/tmp/veingine-leaf-XXXXXX";check(mkdtemp(root)!=nullptr,"native fixture directory");
    const int directory=open(root,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    check(directory>=0&&mkdirat(directory,"folder",0700)==0,"borrowed native directory handle");
    const int original=openat(directory,"sample.bin",O_CREAT|O_EXCL|O_RDWR|O_CLOEXEC,0600);
    check(original>=0&&write(original,payload,sizeof(payload))==sizeof(payload),"ordinary native fixture file");
    check(symlinkat("sample.bin",directory,"link.bin")==0,"ordinary fixture link");
#endif
    auto owner=a::file_positioned_empty();
    check(!a::file_positioned_open_leaf(original,"sample.bin",10,&owner)&&!a::file_positioned_assigned(owner),"regular file is not a directory authority");
    check(!a::file_positioned_open_leaf(directory,"folder",6,&owner)&&!a::file_positioned_assigned(owner),"existing directory leaf refused");
    check(!a::file_positioned_open_leaf(directory,"missing",7,&owner)&&!a::file_positioned_assigned(owner),"missing leaf refused");
    check(!a::file_positioned_open_leaf(directory,"a/b",3,&owner)&&!a::file_positioned_assigned(owner),"invalid lexical leaf refused");
#if defined(__linux__)
    check(!a::file_positioned_open_leaf(directory,"link.bin",8,&owner)&&!a::file_positioned_assigned(owner),"symlink not opened for data");
    reject_pin_close=true;observed_closes=0;
    const bool opened=a::file_positioned_open_leaf(directory,"sample.bin",10,&owner);
    reject_pin_close=false;
    check(!opened&&!a::file_positioned_assigned(owner)&&errno==EIO&&observed_closes==2,"pin close failure rejects and retires data owner");
#endif
    check(a::file_positioned_open_leaf(directory,"sample.bin",10,&owner)&&a::file_positioned_assigned(owner),"ordinary native positioned leaf owner");
    const auto native=a::file_positioned_native(owner);
    check(!a::file_positioned_open_leaf(directory,"sample.bin",10,&owner)&&a::file_positioned_native(owner)==native,"occupied output untouched");
    a::FileBytes result{};check(a::read_file_snapshot_bytes(&owner,sizeof(payload),true,&result).status==a::ASSET_OK&&!a::file_positioned_assigned(owner)&&
          result.size==sizeof(payload)&&!memcmp(result.bytes,payload,sizeof(payload))&&!result.bytes[result.size],"native leaf and snapshot exact bytes");a::free_file_bytes(&result);
    check(a::file_positioned_open_leaf(directory,"sample.bin",10,&owner),"directory remains borrowed and usable");a::file_positioned_close(&owner);
#if defined(_WIN32)
    check(CloseHandle(original)&&CloseHandle(directory)&&DeleteFileW(path)&&RemoveDirectoryW(sub)&&RemoveDirectoryW(root),"ordinary native fixture cleanup");
#else
    check(close(original)==0&&unlinkat(directory,"link.bin",0)==0&&unlinkat(directory,"sample.bin",0)==0&&unlinkat(directory,"folder",AT_REMOVEDIR)==0&&close(directory)==0&&rmdir(root)==0,"ordinary native fixture cleanup");
#endif
    puts("native leaf: ordinary held directory, regular file, lexical policy, snapshot and owner PASS");
}
#endif
}
int main(){names();
#if defined(_WIN32) || defined(__linux__)
leaf_fixture();
#else
puts("portable leaf name policy PASS; native opener not offered by this OS");
#endif
}
