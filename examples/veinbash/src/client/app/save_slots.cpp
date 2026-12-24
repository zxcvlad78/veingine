#include "client/app/save_slots.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <dirent.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
namespace veingine::examples::veinbash::client {
namespace {
constexpr char extension[]=".vbsave";
constexpr schema::Property slot_field{"slot","Save name",schema::PropertyType::text,0,save_slot_bytes};
bool slot_value(const void *p){return save_slot_valid(static_cast<const char *>(p));}
bool run(Client &c,const char *slot,bool overwrite,char *out,size_t bytes){
    char path[4096]{};const char *label="Save directory or exact session unavailable";
    if(c.match&&c.config&&c.authority_fingerprint&&save_slot_path(c,slot,path,sizeof(path))){
        const auto result=match_save_file(*c.match,path,c.authority_fingerprint,save_limits(*c.config),!overwrite);
        label=result==MATCH_SAVE_IO&&!overwrite?"Save not created (name already exists or file I/O failed); use save_overwrite explicitly for replacement":save_status_label(result);
        if(result==MATCH_SAVE_OK)label="Saved";
        const int n=snprintf(out,bytes,"%s: %s",label,slot);return result==MATCH_SAVE_OK&&n>=0&&size_t(n)<bytes;
    }
    snprintf(out,bytes,"%s",label);return false;
}
}
const schema::Schema save_slot_schema{"console.save_slot","Local save", &slot_field,nullptr,{save_slot_bytes,alignof(char),ecs::ECS_SPARSE},1,false,slot_value};
bool save_slot_valid(const char *s){
    if(!s)return false;
    const size_t n=strnlen(s,save_slot_bytes);if(!n||n==save_slot_bytes)return false;
    for(size_t i=0;i<n;++i){const char v=s[i];if(!((v>='a'&&v<='z')||(v>='A'&&v<='Z')||(v>='0'&&v<='9')||v=='_'||v=='-'))return false;}
    return true;
}
bool save_directory_open(Client &c,const char *over,bool diagnostics){
    if(!c.config||!c.config->saves.enabled)return !over;
    if(diagnostics&&!over)return true;
    char path[4096]{};
    if(over){if(strlen(over)>=sizeof(path))return false;strcpy(path,over);}
    else{char *pref=SDL_GetPrefPath("Veingine","Veinbash");if(!pref)return false;const int n=snprintf(path,sizeof(path),"%s%s",pref,c.config->saves.directory);SDL_free(pref);if(n<=0||size_t(n)>=sizeof(path))return false;}
    if(mkdir(path,0700)!=0&&errno!=EEXIST)return false;
    const int fd=open(path,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);if(fd<0)return false;
    c.save_directory=SDL_strdup(path);if(!c.save_directory){close(fd);return false;}
    c.save_dir_fd=fd;return true;
}
bool save_slot_path(const Client &c,const char *slot,char *out,size_t bytes){
    if(c.save_dir_fd<0||!save_slot_valid(slot)||!out||!bytes)return false;
    // Keep every write in the original opened directory, even if its path is
    // renamed during the operation. Atomic writer never follows target links.
    const int n=snprintf(out,bytes,"/proc/self/fd/%d/%s%s",c.save_dir_fd,slot,extension);return n>0&&size_t(n)<bytes;
}
int save_slot_pin(const Client &c,const char *slot,char *out,size_t bytes){
    if(c.save_dir_fd<0||!save_slot_valid(slot)||!out||!bytes)return -1;
    char name[save_slot_bytes+sizeof(extension)]{};
    const int n=snprintf(name,sizeof(name),"%s%s",slot,extension);if(n<=0||size_t(n)>=sizeof(name))return -1;
    // Pin without opening an unknown file for data; reject a symlink, FIFO,
    // device or nonregular before passing the exact inode to the shared codec.
    const int fd=openat(c.save_dir_fd,name,O_PATH|O_NOFOLLOW|O_CLOEXEC);if(fd<0)return -1;
    struct stat st{};const int len=snprintf(out,bytes,"/proc/self/fd/%d",fd);
    if(fstat(fd,&st)!=0||!S_ISREG(st.st_mode)||len<=0||size_t(len)>=bytes){close(fd);return -1;}
    return fd;
}
void save_directory_close(Client &c){
    if(c.save_dir_fd>=0)close(c.save_dir_fd);
    c.save_dir_fd=-1;SDL_free(c.save_directory);c.save_directory=nullptr;
}
bool save_slot_list(const Client &c,SaveSlot *rows,uint32_t capacity,uint32_t *count){
    if(!count||!rows||!capacity||c.save_dir_fd<0)return false;
    *count=0;const int fd=openat(c.save_dir_fd,".",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(fd<0)return false;
    DIR *dir=fdopendir(fd);if(!dir){close(fd);return false;}
    bool ok=true;uint32_t n=0;
    for(;;){
        errno=0;const auto *e=readdir(dir);if(!e){ok=errno==0;break;}
        const size_t len=strlen(e->d_name),suffix=sizeof(extension)-1;
        if(len<=suffix||len-suffix>=save_slot_bytes||strcmp(e->d_name+len-suffix,extension))continue;
        SaveSlot slot{};memcpy(slot.name,e->d_name,len-suffix);if(!save_slot_valid(slot.name))continue;
        struct stat st{};if(fstatat(dirfd(dir),e->d_name,&st,AT_SYMLINK_NOFOLLOW)!=0){ok=false;break;}
        if(!S_ISREG(st.st_mode))continue;
        if(n==capacity){ok=false;break;}rows[n++]=slot;
    }
    if(closedir(dir)!=0)ok=false;
    if(ok){if(n)algorithm::heap_sort(rows,n,[](const SaveSlot &a,const SaveSlot &b){return strcmp(a.name,b.name)<0;});*count=n;}
    return ok;
}
MatchSaveLimits save_limits(const ClientConfig &c){constexpr size_t mib=1024u*1024u;return {size_t(c.saves.file_mib)*mib,size_t(c.saves.scratch_mib)*mib,c.saves.rows};}
const char *save_status_label(MatchSaveStatus s){return match_save_status_name(s);}
bool client_save_named(void *ctx,const void *slot,char *out,size_t bytes){return run(*static_cast<Client *>(ctx),static_cast<const char *>(slot),false,out,bytes);}
bool client_overwrite_named(void *ctx,const void *slot,char *out,size_t bytes){return run(*static_cast<Client *>(ctx),static_cast<const char *>(slot),true,out,bytes);}
}
