#include "operations.hpp"
#include "veingine/assets/file.hpp"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace veingine::tools::vngpck {
namespace {
using namespace assets;
AssetError io(){return {ASSET_IO,errno};}
AssetError copy_payload(const AssetPack *pack,const PackEntry &entry,uint8_t *buffer){
    return asset_pack_read_entry(pack,&entry,buffer,size_t(entry.size));
}
size_t payload_limit(const AssetPack *pack){
    size_t max=0;
    for(uint32_t i=0;i<asset_pack_count(pack);++i){
        const auto *e=asset_pack_entry(pack,i);if(e->size>max)max=size_t(e->size);
    }
    return max;
}
size_t path_limit(const AssetPack *pack){
    size_t max=1;
    for(uint32_t i=0;i<asset_pack_count(pack);++i){
        const size_t n=strlen(asset_pack_entry(pack,i)->key)+1;if(n>max)max=n;
    }
    return max;
}
// Opens only a direct directory child, never a symlink. Owns returned fd.
int child_directory(int parent,const char *name,bool make){
    if(make&&mkdirat(parent,name,0700)!=0&&errno!=EEXIST)return -1;
    return openat(parent,name,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
}
// Traverses canonical components from a pinned, privately-created root.
// Returns a descriptor for the final file's containing directory; leaf aliases scratch.
int parent_directory(int root,char *scratch,bool make,char **leaf){
    int parent=fcntl(root,F_DUPFD_CLOEXEC,0);if(parent<0)return -1;
    char *start=scratch;
    while(char *slash=strchr(start,'/')){
        *slash=0;const int next=child_directory(parent,start,make);const int error=errno;
        *slash='/';close(parent);
        if(next<0){errno=error;return -1;}
        parent=next;start=slash+1;
    }
    *leaf=start;return parent;
}
struct Payload {const uint8_t *bytes;size_t size;};
bool file_writer(FILE *file,void *opaque){
    const auto *data=static_cast<const Payload *>(opaque);
    return !data->size||fwrite(data->bytes,1,data->size,file)==data->size;
}
// A manifest can describe independent files only. Reject any file used as
// a directory prefix before publishing an output tree.
bool independent_paths(const AssetPack *pack,char *scratch){
    for(uint32_t i=0;i<asset_pack_count(pack);++i){
        strcpy(scratch,asset_pack_entry(pack,i)->key);
        for(char *p=scratch;*p;++p)if(*p=='/'){
            *p=0;const bool exists=asset_pack_find(pack,scratch)!=nullptr;*p='/';
            if(exists)return false;
        }
    }
    return true;
}
void remove_file(int root,char *key,bool file){
    char *leaf{};const int parent=parent_directory(root,key,false,&leaf);
    if(parent>=0){unlinkat(parent,leaf,file?0:AT_REMOVEDIR);close(parent);}
}
// Removes only paths this operation attempted in its newly-created staging
// directory. No scanning/deleting unrelated files or following symlinks.
void clean_attempted(int root,const AssetPack *pack,uint32_t attempted,uint32_t complete,char *scratch){
    while(attempted){
        const uint32_t i=--attempted;
        strcpy(scratch,asset_pack_entry(pack,i)->key);
        if(i<complete)remove_file(root,scratch,true);
        while(char *slash=strrchr(scratch,'/')){
            *slash=0;remove_file(root,scratch,false);
        }
    }
}
}
assets::AssetError pack_manifest(const char *root,const char *manifest,const char *destination,const assets::PackLimits &limits){
    if(!root||!manifest||!destination||!limits.max_entries||limits.max_path_bytes<2||
       limits.max_entries>SIZE_MAX/sizeof(char *)||limits.max_path_bytes>SIZE_MAX-1)return {ASSET_INVALID,0};
    const int fd=open_regular_readonly(manifest);if(fd<0)return io();
    FILE *f=fdopen(fd,"rb");if(!f){const auto error=io();close(fd);return error;}
    auto **keys=static_cast<char **>(calloc(limits.max_entries,sizeof(char *)));
    auto *line=static_cast<char *>(malloc(limits.max_path_bytes+1));
    uint32_t count=0;size_t used=0,n=0;
    AssetError result{ASSET_OK,0};
    if(!keys||!line)result={ASSET_MEMORY,0};
    while(result.status==ASSET_OK){
        const int c=fgetc(f);
        if(c==EOF&&ferror(f)){result=io();break;}
        if(c==EOF||c=='\n'){
            if(n&&line[n-1]=='\r')--n;
            if(n){
                if(n>=limits.max_path_bytes||n+1>limits.max_table_bytes-used||count==limits.max_entries){result={ASSET_LIMIT,0};break;}
                line[n]=0;keys[count]=strdup(line);
                if(!keys[count]){result={ASSET_MEMORY,0};break;}
                ++count;used+=n+1;
            }
            n=0;if(c==EOF)break;
        }else{
            if(c==0||n==limits.max_path_bytes){result={ASSET_INVALID,0};break;}
            line[n++]=char(c);
        }
    }
    if(fclose(f)!=0&&result.status==ASSET_OK)result=io();
    if(result.status==ASSET_OK)result=asset_pack_write(root,destination,keys,count,limits);
    for(uint32_t i=0;i<count;++i)free(keys[i]);
    free(line);free(keys);return result;
}
assets::AssetError verify(const assets::AssetPack *pack){
    if(!pack)return {ASSET_INVALID,0};
    const size_t size=payload_limit(pack);auto *buffer=size?static_cast<uint8_t *>(malloc(size)):nullptr;
    if(size&&!buffer)return {ASSET_MEMORY,0};
    AssetError result{ASSET_OK,0};
    for(uint32_t i=0;i<asset_pack_count(pack)&&result.status==ASSET_OK;++i)
        result=copy_payload(pack,*asset_pack_entry(pack,i),buffer);
    free(buffer);return result;
}
assets::AssetError unpack(const assets::AssetPack *pack,const char *destination){
    if(!pack||!destination||!*destination)return {ASSET_INVALID,0};
    const size_t n=strlen(destination),key_bytes=path_limit(pack),payload_bytes=payload_limit(pack);
    auto *target=strdup(destination);auto *scratch=static_cast<char *>(malloc(key_bytes));
    auto *buffer=payload_bytes?static_cast<uint8_t *>(malloc(payload_bytes)):nullptr;
    if(!target||!scratch||(payload_bytes&&!buffer)){free(target);free(scratch);free(buffer);return {ASSET_MEMORY,0};}
    auto finish=[&](AssetError result){free(target);free(scratch);free(buffer);return result;};
    if(!independent_paths(pack,scratch))return finish({ASSET_INVALID,0});
    char *leaf=target;const char *dir=".";
    if(char *slash=strrchr(target,'/')){*slash=0;leaf=slash+1;dir=slash==target?"/":target;}
    if(!n||!*leaf||!strcmp(leaf,".")||!strcmp(leaf,".."))return finish({ASSET_INVALID,0});
    const int parent=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(parent<0)return finish(io());
    struct stat existing{};
    if(fstatat(parent,leaf,&existing,AT_SYMLINK_NOFOLLOW)==0){close(parent);return finish({ASSET_IO,EEXIST});}
    if(errno!=ENOENT){const auto error=io();close(parent);return finish(error);}
    // No original destination ever exists while extracting. Stage in a
    // mode-0700 directory under the pinned parent and publish by no-clobber rename.
    char temp[128]{};const int length=snprintf(temp,sizeof(temp),"/proc/self/fd/%d/.vngpck.XXXXXX",parent);
    if(length<0||size_t(length)>=sizeof(temp)){close(parent);return finish({ASSET_LIMIT,0});}
    if(!mkdtemp(temp)){const auto error=io();close(parent);return finish(error);}
    const char *stage=strrchr(temp,'/')+1;
    const int root=child_directory(parent,stage,false);
    if(root<0){const auto error=io();unlinkat(parent,stage,AT_REMOVEDIR);close(parent);return finish(error);}
    AssetError result{ASSET_OK,0};uint32_t attempted=0,complete=0;
    for(uint32_t i=0;i<asset_pack_count(pack);++i){
        const auto &entry=*asset_pack_entry(pack,i);
        result=copy_payload(pack,entry,buffer);if(result.status!=ASSET_OK)break;
        strcpy(scratch,entry.key);attempted=i+1;
        char *name{};const int file_parent=parent_directory(root,scratch,true,&name);
        if(file_parent<0){result=io();break;}
        // Reuse the same atomic writer through a pinned parent descriptor.
        char prefix[64]{};const int plen=snprintf(prefix,sizeof(prefix),"/proc/self/fd/%d/",file_parent);
        const size_t name_len=strlen(name);
        if(plen<0||size_t(plen)>=sizeof(prefix)||name_len>SIZE_MAX-size_t(plen)-1){close(file_parent);result={ASSET_LIMIT,0};break;}
        auto *path=static_cast<char *>(malloc(size_t(plen)+name_len+1));
        if(!path){close(file_parent);result={ASSET_MEMORY,0};break;}
        memcpy(path,prefix,size_t(plen));memcpy(path+plen,name,name_len+1);
        Payload data{buffer,size_t(entry.size)};
        const bool ok=write_file_atomic(path,true,file_writer,&data);const int error=errno;
        free(path);close(file_parent);
        if(!ok){result={ASSET_IO,error};break;}
        ++complete;
    }
    if(result.status==ASSET_OK&&renameat2(parent,stage,parent,leaf,RENAME_NOREPLACE)!=0)result=io();
    if(result.status!=ASSET_OK){clean_attempted(root,pack,attempted,complete,scratch);unlinkat(parent,stage,AT_REMOVEDIR);}
    close(root);close(parent);return finish(result);
}
}
