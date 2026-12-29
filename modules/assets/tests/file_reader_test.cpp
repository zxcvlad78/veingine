#include "veingine/assets/file.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace a=veingine::assets;
namespace {
enum class Failure {none,read,close,stream_close};
Failure fail{};
int observed=-1;
bool raw_read{};
uint32_t close_calls{};
void check(bool value,const char *label){
    if(!value){fprintf(stderr,"checked reader: %s errno=%d\n",label,errno);exit(1);}
}
void reset(Failure mode=Failure::none){fail=mode;observed=-1;raw_read=false;close_calls=0;}
void closed_once(){
    check(close_calls==1&&observed>=0&&fcntl(observed,F_GETFD)<0&&errno==EBADF,"consumed owner exactly once");
}
constexpr char data[]{'a',0,'b','c'};
void write_file(const char *path,const char *bytes,size_t size){
    FILE *f=fopen(path,"wb");check(f&&fwrite(bytes,1,size,f)==size&&fclose(f)==0,"fixture write");
}
bool exact(FILE *f,uint64_t size,void *){
    observed=fileno(f);char bytes[sizeof(data)]{};
    return size==sizeof(data)&&fread(bytes,1,size,f)==size&&!memcmp(bytes,data,size);
}
bool partial(FILE *f,uint64_t,void *){observed=fileno(f);return fgetc(f)=='a';}
bool refusal(FILE *f,uint64_t,void *context){observed=fileno(f);errno=*static_cast<int *>(context);return false;}
bool fault(FILE *f,uint64_t,void *){observed=fileno(f);throw 7;}
bool changed(FILE *f,uint64_t size,void *opaque){
    if(!exact(f,size,nullptr))return false;
    FILE *w=fopen(static_cast<const char *>(opaque),"ab");check(w&&fputc('e',w)!=EOF&&fclose(w)==0,"mutate local fixture");
    // EOF may now see extra data; either detectable mismatch rejects.
    return true;
}
bool truncated(FILE *f,uint64_t,void *opaque){
    observed=fileno(f);check(truncate(static_cast<const char *>(opaque),0)==0,"mutate local fixture");
    return true; // EOF now appears valid, but metadata must reject.
}
bool invoked(FILE *,uint64_t,void *p){++*static_cast<uint32_t *>(p);return false;}
}
extern "C" ssize_t __real_pread(int,void *,size_t,off_t);
extern "C" int __real_close(int);
extern "C" int __real_fclose(FILE *);
extern "C" ssize_t __wrap_pread(int fd,void *output,size_t size,off_t offset){
    if(raw_read){observed=fd;if(fail==Failure::read){errno=EACCES;return -1;}}
    return __real_pread(fd,output,size,offset);
}
extern "C" int __wrap_close(int fd){
    const int result=__real_close(fd);
    if(observed==fd){++close_calls;if(fail==Failure::close||fail==Failure::read){errno=EIO;return -1;}}
    return result;
}
extern "C" int __wrap_fclose(FILE *file){
    const int fd=fileno(file);const int result=__real_fclose(file);
    if(observed==fd){++close_calls;if(fail==Failure::stream_close){errno=EIO;return EOF;}}
    return result;
}
int main(){
    char dir[]="/tmp/veingine-file-reader-XXXXXX";check(mkdtemp(dir),"temp dir");
    char path[128],link[128],empty[128],fifo[128];
    check(snprintf(path,sizeof(path),"%s/source",dir)>0&&snprintf(link,sizeof(link),"%s/link",dir)>0&&
          snprintf(empty,sizeof(empty),"%s/empty",dir)>0&&snprintf(fifo,sizeof(fifo),"%s/fifo",dir)>0,"fixture paths");
    write_file(path,data,sizeof(data));write_file(empty,"",0);
    check(symlink(path,link)==0&&mkfifo(fifo,0600)==0,"fixture link/fifo");
    a::FileBytes result{};
    reset();raw_read=true;
    check(a::read_file_bytes(link,sizeof(data),true,&result).status==a::ASSET_OK&&result.size==sizeof(data)&&
          !memcmp(result.bytes,data,sizeof(data))&&!result.bytes[result.size],"exact owned binary bytes plus terminator");
    closed_once();const auto *bytes=result.bytes;
    reset();check(a::read_file_bytes(path,64,false,&result).status==a::ASSET_INVALID&&result.bytes==bytes,"occupied output unchanged");
    a::free_file_bytes(&result);
    reset();raw_read=true;
    check(a::read_file_bytes(path,sizeof(data),false,&result).status==a::ASSET_OK&&result.size==sizeof(data)&&
          !memcmp(result.bytes,data,sizeof(data)),"exact unterminated bytes");closed_once();a::free_file_bytes(&result);
    reset();check(a::read_file_bytes(path,sizeof(data)-1,false,&result).status==a::ASSET_LIMIT&&
          a::read_file_bytes(empty,64,false,&result).status==a::ASSET_INVALID&&
          a::read_file_bytes(dir,64,false,&result).status==a::ASSET_IO&&
          a::read_file_bytes(fifo,64,false,&result).status==a::ASSET_IO&&!result.bytes&&!result.size,"bounds, empty, nonregular");
    reset(Failure::read);raw_read=true;
    auto error=a::read_file_bytes(path,64,true,&result);
    check(error.status==a::ASSET_IO&&error.detail==EACCES&&!result.bytes&&!result.size,"first raw read error survives close error");closed_once();
    reset(Failure::close);raw_read=true;error=a::read_file_bytes(path,64,true,&result);
    check(error.status==a::ASSET_IO&&error.detail==EIO&&!result.bytes&&!result.size,"close error prevents publish");closed_once();
    reset();check(a::read_file_checked(link,exact,nullptr),"checked stream exact");closed_once();
    reset();check(!a::read_file_checked(path,partial,nullptr)&&errno==EINVAL,"unconsumed bytes rejected");closed_once();
    reset();int expected=0;
    check(!a::read_file_checked(path,refusal,&expected)&&errno==ECANCELED,"callback false default");closed_once();
    reset(Failure::stream_close);expected=ERANGE;
    check(!a::read_file_checked(path,refusal,&expected)&&errno==ERANGE,"first callback error survives stream close error");closed_once();
    reset();check(!a::read_file_checked(path,fault,nullptr)&&errno==EIO,"callback exception contained");closed_once();
    reset(Failure::stream_close);check(!a::read_file_checked(path,exact,nullptr)&&errno==EIO,"stream close error prevents success");closed_once();
    reset();check(!a::read_file_checked(path,changed,path),"changed input rejected");closed_once();
    reset();write_file(path,data,sizeof(data));check(!a::read_file_checked(path,truncated,path)&&errno==EAGAIN,"snapshot size change rejected even at EOF");closed_once();
    reset();uint32_t calls=0;
    check(!a::read_file_checked(fifo,invoked,&calls)&&!a::read_file_checked(dir,invoked,&calls)&&!calls,"nonregular input rejected before callback");
    check(unlink(fifo)==0&&unlink(empty)==0&&unlink(link)==0&&unlink(path)==0&&rmdir(dir)==0,"fixture cleanup");
    puts("checked read ownership: exact binary, budget, callback, EOF, restat, native read/close errors PASS");
}
