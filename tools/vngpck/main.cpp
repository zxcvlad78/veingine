#include "operations.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
namespace a=veingine::assets;
namespace p=veingine::tools::vngpck;
void usage(){
    fprintf(stderr,
        "Usage: vngpck [limits] pack ROOT MANIFEST DEST.vngpck\n"
        "       vngpck [limits] list PACKAGE\n"
        "       vngpck [limits] verify PACKAGE\n"
        "       vngpck [limits] unpack PACKAGE NEW_DIRECTORY\n"
        "Limits (decimal): --max-entries N --max-table-bytes N --max-path-bytes N\n"
        "                  --max-file-bytes N --max-package-bytes N\n");
}
bool number(const char *text,uint64_t *value){
    if(!text||!*text)return false;
    for(const char *p=text;*p;++p)if(*p<'0'||*p>'9')return false;
    errno=0;char *end{};const unsigned long long parsed=strtoull(text,&end,10);
    if(errno||!end||*end||!parsed)return false;
    *value=uint64_t(parsed);return true;
}
bool options(int argc,char **argv,int *start,a::PackLimits *l){
    // Technical defaults bound untrusted archives; every limit is overridable.
    *l={65536u,64u*1024u*1024u,4096u,256u*1024u*1024u,UINT64_C(64)*1024*1024*1024};
    int i=1;
    while(i<argc&&argv[i][0]=='-'&&argv[i][1]=='-'){
        const char *key=argv[i++];uint64_t value{};
        if(i==argc||!number(argv[i++],&value))return false;
        if(!strcmp(key,"--max-entries")&&value<=UINT32_MAX)l->max_entries=uint32_t(value);
        else if(!strcmp(key,"--max-table-bytes")&&value<=SIZE_MAX)l->max_table_bytes=size_t(value);
        else if(!strcmp(key,"--max-path-bytes")&&value<=SIZE_MAX-1)l->max_path_bytes=size_t(value);
        else if(!strcmp(key,"--max-file-bytes")&&value<=SIZE_MAX)l->max_file_bytes=size_t(value);
        else if(!strcmp(key,"--max-package-bytes")&&value<=INT64_MAX)l->max_package_bytes=value;
        else return false;
    }
    *start=i;return i<argc;
}
int result(a::AssetError e,const char *op){
    if(e.status==a::ASSET_OK)return 0;
    fprintf(stderr,"vngpck %s failed: status=%u detail=%d\n",op,unsigned(e.status),e.detail);
    return 1;
}
}
int main(int argc,char **argv){
    a::PackLimits limits{};int start{};
    if(!options(argc,argv,&start,&limits)){usage();return 2;}
    const char *op=argv[start++];const int n=argc-start;
    if(!strcmp(op,"pack")&&n==3)return result(p::pack_manifest(argv[start],argv[start+1],argv[start+2],limits),op);
    const bool list=!strcmp(op,"list"),verify=!strcmp(op,"verify"),unpack=!strcmp(op,"unpack");
    if((!list&&!verify&&!unpack)||n!=(unpack?2:1)){usage();return 2;}
    a::AssetPack *pack{};
    auto error=a::asset_pack_open(argv[start],limits,&pack);
    if(error.status==a::ASSET_OK){
        if(list){
            for(uint32_t i=0;i<a::asset_pack_count(pack);++i){
                const auto *e=a::asset_pack_entry(pack,i);
                printf("%llu\t%08x\t%s\n",static_cast<unsigned long long>(e->size),unsigned(e->crc),e->key);
            }
            if(ferror(stdout)||fflush(stdout)!=0)error={a::ASSET_IO,errno};
        }else if(verify){
            error=p::verify(pack);if(error.status==a::ASSET_OK)printf("Verified %u assets\n",a::asset_pack_count(pack));
        }else error=p::unpack(pack,argv[start+1]);
    }
    a::asset_pack_close(pack);return result(error,op);
}
