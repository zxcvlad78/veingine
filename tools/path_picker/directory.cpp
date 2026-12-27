#include "directory.hpp"
#include "veingine/threading/sync.hpp"
#include "veingine/ui/font.hpp"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
namespace veingine::tools::path_picker {
namespace {
int entry_compare(const void *a,const void *b){
    const auto &x=*static_cast<const Entry *>(a),&y=*static_cast<const Entry *>(b);
    if(x.kind!=y.kind)return int(x.kind)-int(y.kind);
    return strcmp(x.name,y.name);
}
// After safe open, canonicalize only lexical dot components; no filesystem walk.
bool normalize(const char *path,char *out){
    if(!path||*path!='/')return false;
    size_t n=1;out[0]='/';out[1]=0;
    for(const char *p=path;*p;){while(*p=='/')++p;const char *start=p;while(*p&&*p!='/')++p;
        const size_t len=size_t(p-start);if(!len||(len==1&&start[0]=='.'))continue;
        if(len==2&&start[0]=='.'&&start[1]=='.'){
            if(n>1){while(n>1&&out[n-1]!='/')--n;if(n>1)--n;out[n]=0;}continue;
        }
        if(len>=path_capacity-n-(n>1))return false;
        if(n>1)out[n++]='/';
        memcpy(out+n,start,len);n+=len;out[n]=0;
    }
    return true;
}
void *scan_worker(void *opaque){
    auto &s=*static_cast<DirectoryScan *>(opaque);
    open_how how{O_RDONLY|O_DIRECTORY|O_CLOEXEC,0,RESOLVE_NO_SYMLINKS|RESOLVE_NO_MAGICLINKS};
    long fd;do{fd=syscall(SYS_openat2,AT_FDCWD,s.path,&how,sizeof(how));}while(fd<0&&errno==EINTR);
    if(fd<0){s.error=errno;threading::atomic_store_release(s.done,1);return nullptr;}
    DIR *dir=fdopendir(int(fd));
    if(!dir){s.error=errno;close(int(fd));threading::atomic_store_release(s.done,1);return nullptr;}
    auto &l=s.result;uint32_t capacity=0,visited=0;
    if(!normalize(s.path,l.path))s.error=ENAMETOOLONG;
    while(!s.error){
        errno=0;const dirent *d=readdir(dir);if(!d){s.error=errno;break;}
        if(!strcmp(d->d_name,".")||!strcmp(d->d_name,".."))continue;
        if(visited++==s.limit){l.truncated=true;break;}
        if(!name_valid(d->d_name))continue;
        struct stat st{};EntryKind kind=EntryKind::other;
        if(fstatat(int(fd),d->d_name,&st,AT_SYMLINK_NOFOLLOW)==0){
            if(S_ISDIR(st.st_mode))kind=EntryKind::directory;
            else if(S_ISREG(st.st_mode))kind=EntryKind::file;
            else if(S_ISLNK(st.st_mode))kind=EntryKind::symlink;
        }else if(errno==ENOENT)continue;
        if(l.count==capacity){
            const uint32_t next=capacity?capacity> s.limit/2?s.limit:capacity*2:(s.limit<64?s.limit:64);
            auto *grown=static_cast<Entry *>(realloc(l.entries,size_t(next)*sizeof(Entry)));
            if(!grown){s.error=ENOMEM;break;}l.entries=grown;capacity=next;
        }
        auto &e=l.entries[l.count++];strcpy(e.name,d->d_name);e.kind=kind;
    }
    closedir(dir);
    if(s.error)listing_destroy(l);
    else if(l.count>1)qsort(l.entries,l.count,sizeof(Entry),entry_compare);
    threading::atomic_store_release(s.done,1);return nullptr;
}
}
bool name_valid(const char *name){
    if(!name)return false;
    const size_t n=strnlen(name,name_capacity);
    if(!n||n==name_capacity||!strcmp(name,".")||!strcmp(name,".."))return false;
    for(size_t at=0;at<n;){const size_t before=at;const auto c=ui::ui_utf8_next(name,n,&at);
        if(c<32||c==127||c=='/'||(c==0xFFFD&&at-before==1))return false;}
    return true;
}
bool absolute_path(const char *path,char out[path_capacity]){
    if(!out||!path||!*path||strnlen(path,path_capacity)==path_capacity)return false;
    if(*path=='/'){memcpy(out,path,strlen(path)+1);return true;}
    char cwd[path_capacity];if(!getcwd(cwd,sizeof(cwd)))return false;
    const int n=snprintf(out,path_capacity,"%s/%s",cwd,path);return n>0&&size_t(n)<path_capacity;
}
bool join_path(const char *dir,const char *name,char out[path_capacity]){
    if(!dir||*dir!='/'||!name_valid(name)||!out||strnlen(dir,path_capacity)==path_capacity)return false;
    const int n=snprintf(out,path_capacity,"%s%s%s",dir,dir[strlen(dir)-1]=='/'?"":"/",name);
    return n>0&&size_t(n)<path_capacity;
}
bool parent_path(const char *path,char out[path_capacity]){
    if(!path||!out||*path!='/'||strnlen(path,path_capacity)==path_capacity)return false;
    const size_t n=strlen(path);if(n==1)return false;
    size_t end=n;while(end>1&&path[end-1]=='/')--end;while(end>1&&path[end-1]!='/')--end;
    if(end>1)--end;
    memcpy(out,path,end);out[end]=0;return true;
}
int scan_start(DirectoryScan &s,const char *path,uint32_t limit){
    if(scan_active(s))return EBUSY;
    if(!limit||limit>SIZE_MAX/sizeof(Entry)||!absolute_path(path,s.path))return EINVAL;
    s.limit=limit;s.error=0;listing_destroy(s.result);s.done=0;
    return threading::thread_start(&s.thread,scan_worker,&s);
}
bool scan_poll(DirectoryScan &s,Listing *out,int *error){
    if(!scan_active(s)||!out||!error||!threading::atomic_load_acquire(s.done))return false;
    threading::require_sync(threading::thread_join(&s.thread),"path picker");*error=s.error;
    if(!*error){listing_destroy(*out);*out=s.result;s.result={};}
    return true;
}
void scan_destroy(DirectoryScan &s){if(scan_active(s))threading::require_sync(threading::thread_join(&s.thread),"path picker");listing_destroy(s.result);s={};}
void listing_destroy(Listing &l){free(l.entries);l={};}
const Entry *listing_find(const Listing &l,const char *name){if(!name)return nullptr;for(uint32_t i=0;i<l.count;++i)if(!strcmp(l.entries[i].name,name))return l.entries+i;return nullptr;}
}
