#include "veingine/assets/file.hpp"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>
#include <dirent.h>

namespace a=veingine::assets;
namespace {
enum class Failure {none,allocation,temporary_open,fdopen,flush,sync,close};
Failure failure;
bool secondary_close;
int observed_fd=-1;
void *tracked_temp=nullptr;
uint32_t flushes{},syncs{},closes{};
void reset(Failure mode=Failure::none,bool later_close=false){
    failure=mode;secondary_close=later_close;observed_fd=-1;tracked_temp=nullptr;flushes=syncs=closes=0;
}
void check(bool value,const char *label){
    if(!value){fprintf(stderr,"atomic writer: %s (errno %d)\n",label,errno);exit(1);}
}
bool write_original(FILE *file,void *){return fputs("original",file)>=0;}
bool write_replacement(FILE *file,void *){
    observed_fd=fileno(file);return fputs("replacement",file)>=0;
}
bool throw_after_partial(FILE *file,void *){
    observed_fd=fileno(file);
    if(fputs("partial",file)<0)return false;
    throw 7;
}
bool false_after_partial(FILE *file,void *context){
    observed_fd=fileno(file);
    if(fputs("partial",file)<0)return false;
    errno=*static_cast<int *>(context);
    return false;
}
bool ignore_stream_error(FILE *file,void *context){
    observed_fd=fileno(file);
    if(setvbuf(file,nullptr,_IONBF,0)!=0)return false;
    const char payload[]="too long";
    const size_t n=fwrite(payload,1,sizeof(payload)-1,file);
    *static_cast<bool *>(context)=n<sizeof(payload)-1&&ferror(file);
    return true; // Stream error must prevent publication regardless.
}
bool closed_fd(){return observed_fd>=0&&fcntl(observed_fd,F_GETFD)<0&&errno==EBADF;}
bool file_equals(const char *path,const char *expected){
    FILE *file=fopen(path,"rb");if(!file)return false;
    char data[32]{};const size_t n=fread(data,1,sizeof(data),file);
    const bool match=n==strlen(expected)&&!memcmp(data,expected,n)&&!ferror(file);
    return fclose(file)==0&&match;
}
bool no_temporaries(const char *dir){
    DIR *d=opendir(dir);if(!d)return false;
    bool ok=true;
    while(auto *entry=readdir(d)){
        if(strcmp(entry->d_name,".")&&strcmp(entry->d_name,"..")&&strcmp(entry->d_name,"target")){
            ok=false;break;
        }
    }
    return closedir(d)==0&&ok;
}
void reject(const char *dir,const char *path,bool create_only,a::FileWriter writer,void *context,
            int expected_error,uint32_t expected_flush,uint32_t expected_sync,uint32_t expected_close){
    bool returned{};
    try{returned=a::write_file_atomic(path,create_only,writer,context);}
    catch(...){check(false,"native callback exception escaped");}
    const int error=errno;
    check(!returned&&error==expected_error,"expected first failure errno");
    check(flushes==expected_flush&&syncs==expected_sync&&closes==expected_close,"failure phase and stream consumption");
    check(closed_fd(),"temporary descriptor closed");
    reset();
    if(create_only)check(access(path,F_OK)<0&&errno==ENOENT,"create-only failure leaves no destination");
    else check(file_equals(path,"original"),"replacement failure preserves original content");
    check(no_temporaries(dir),"temporary sibling cleanup");
}
}
extern "C" void *__real_malloc(size_t);
extern "C" void __real_free(void *);
extern "C" int __real_mkostemp(char *,int);
extern "C" void *__wrap_malloc(size_t size){
    if(failure==Failure::allocation){errno=ENOMEM;return nullptr;}
    void *result=__real_malloc(size);
    if(failure==Failure::temporary_open)tracked_temp=result;
    return result;
}
extern "C" void __wrap_free(void *p){
    if(p==tracked_temp)tracked_temp=nullptr;
    __real_free(p);
}
extern "C" int __wrap_mkostemp(char *path,int flags){
    if(failure==Failure::temporary_open){errno=EMFILE;return -1;}
    return __real_mkostemp(path,flags);
}
extern "C" FILE *__real_fdopen(int,const char *);
extern "C" int __real_fflush(FILE *);
extern "C" int __real_fsync(int);
extern "C" int __real_fclose(FILE *);
extern "C" FILE *__wrap_fdopen(int fd,const char *mode){
    if(failure==Failure::fdopen){observed_fd=fd;errno=EMFILE;return nullptr;}
    return __real_fdopen(fd,mode);
}
extern "C" int __wrap_fflush(FILE *file){
    ++flushes;
    if(failure==Failure::flush){errno=ENOSPC;return EOF;}
    return __real_fflush(file);
}
extern "C" int __wrap_fsync(int fd){
    ++syncs;
    if(failure==Failure::sync){errno=EIO;return -1;}
    return __real_fsync(fd);
}
extern "C" int __wrap_fclose(FILE *file){
    ++closes;
    const int result=__real_fclose(file); // Actually consume our native stream.
    if(failure==Failure::close||secondary_close){errno=EPIPE;return EOF;}
    return result;
}
int main(){
    char dir[]="/tmp/veingine-file-failure-XXXXXX";
    check(mkdtemp(dir),"temp directory");
    char path[128]{};
    snprintf(path,sizeof(path),"%s/target",dir);
    check(!a::write_file_atomic(nullptr,false,write_original,nullptr)&&errno==EINVAL&&
          !a::write_file_atomic(path,false,nullptr,nullptr)&&errno==EINVAL,"invalid writer inputs");
    for(uint32_t i=0;i<32;++i){
        reset();
        reject(dir,path,true,throw_after_partial,nullptr,EIO,0,0,1);
        reset();
        check(a::write_file_atomic(path,true,write_original,nullptr),"create retry");
        reset();
        reject(dir,path,false,throw_after_partial,nullptr,EIO,0,0,1);
        reset();
        check(unlink(path)==0,"cleanup committed fixture");
    }
    check(a::write_file_atomic(path,true,write_original,nullptr),"initial target");
    int reported=ENOSPC,unspecified=0;
    reset(Failure::none,true);
    reject(dir,path,false,false_after_partial,&reported,ENOSPC,0,0,1);
    reset();
    reject(dir,path,false,false_after_partial,&unspecified,ECANCELED,0,0,1);
    constexpr Failure setup_failures[]{Failure::allocation,Failure::temporary_open};
    for(Failure mode:setup_failures){
        reset(mode);
        check(!a::write_file_atomic(path,false,write_replacement,nullptr)&&
              errno==(mode==Failure::allocation?ENOMEM:EMFILE),"setup failure errno");
        check(observed_fd<0&&!tracked_temp&&!flushes&&!syncs&&!closes,"setup failure leaves no stream or allocated path");
        reset();check(file_equals(path,"original")&&no_temporaries(dir),"setup failure preserves target");
    }
    reset(Failure::fdopen);
    reject(dir,path,false,write_replacement,nullptr,EMFILE,0,0,0);
    reset(Failure::flush,true);
    reject(dir,path,false,write_replacement,nullptr,ENOSPC,1,0,1);
    reset(Failure::sync,true);
    reject(dir,path,false,write_replacement,nullptr,EIO,1,1,1);
    reset(Failure::close);
    reject(dir,path,false,write_replacement,nullptr,EPIPE,1,1,1);

    // Native stream error under this test process's temporary file-size
    // limit, even when a caller mistakenly returns true. Restore immediately.
    rlimit previous{};
    check(getrlimit(RLIMIT_FSIZE,&previous)==0&&previous.rlim_max>=1,"read process file-size limit");
    auto old_signal=signal(SIGXFSZ,SIG_IGN);
    check(old_signal!=SIG_ERR,"ignore test process write-limit signal");
    rlimit limited=previous;limited.rlim_cur=1;
    check(setrlimit(RLIMIT_FSIZE,&limited)==0,"set test process file-size limit");
    reset();bool stream_error=false;
    const bool returned=a::write_file_atomic(path,false,ignore_stream_error,&stream_error);
    const int error=errno;
    const bool descriptor_closed=closed_fd();
    const uint32_t did_flush=flushes,did_sync=syncs,did_close=closes;
    const int restore_limit=setrlimit(RLIMIT_FSIZE,&previous);
    const auto restore_signal=signal(SIGXFSZ,old_signal);
    reset();
    check(restore_limit==0&&restore_signal!=SIG_ERR,"restore test process limits");
    check(stream_error&&!returned&&error==EFBIG&&descriptor_closed&&did_flush==0&&did_sync==0&&did_close==1,
          "actual stream error rejects false success and consumes stream");
    check(file_equals(path,"original")&&no_temporaries(dir),"stream failure preserves destination");
    reset();
    check(a::write_file_atomic(path,false,write_replacement,nullptr)&&closed_fd(),"successful replacement retry");
    check(flushes==1&&syncs==1&&closes==1,"success phase sequence");
    reset();check(file_equals(path,"replacement")&&no_temporaries(dir),"exact replacement retry");
    check(unlink(path)==0&&rmdir(dir)==0,"fixture cleanup");
    puts("Atomic file writer: throwing callback, first errno, native stream error, fault phases and retry PASS");
}
