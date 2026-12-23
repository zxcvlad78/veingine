#include "client/assets/startup.hpp"
#include <stdlib.h>
#include <unistd.h>

namespace {
namespace a=veingine::assets;
namespace v=veingine::examples::veinbash;
struct Decoder {uint32_t calls;};
a::AssetError decode(const a::AssetInput &input,a::AssetArena *arena,void *opaque,void **out){
    auto *d=static_cast<Decoder *>(opaque);__atomic_add_fetch(&d->calls,1,__ATOMIC_RELAXED);
    if(input.size!=1||input.bytes[0]>9)return {a::ASSET_DECODE,0};
    auto *value=static_cast<uint64_t *>(a::asset_allocate(arena,sizeof(uint64_t),alignof(uint64_t)));
    if(!value)return {a::asset_allocation_status(arena),0};
    *value=input.bytes[0]+input.variant;*out=value;return {a::ASSET_OK,0};
}
void check(bool good,const char *label){if(!good){fprintf(stderr,"startup assets: %s\n",label);exit(1);}}
void file(const char *root,const char *name,uint8_t byte){
    char path[512]{};const int n=snprintf(path,sizeof(path),"%s/%s",root,name);check(n>0&&size_t(n)<sizeof(path),"temporary path");
    FILE *f=fopen(path,"wb");check(f&&fwrite(&byte,1,1,f)==1&&fclose(f)==0,"write actual fixture");
}
bool same(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
uint64_t get(a::AssetServer *s,a::AssetHandle h,a::AssetTypeId type){
    const auto *p=static_cast<const uint64_t *>(a::asset_get(s,h,type));check(p,"ready typed payload");return *p;
}
}
int main(){
    char root[]="/tmp/veinbash-startup-XXXXXX";check(mkdtemp(root)!=nullptr,"temporary fixture root");
    file(root,"first",4);file(root,"second",7);file(root,"malformed",99);
    // Actual disk reads/worker, one pending slot, bounded resident capacity.
    a::AssetServer *s=a::asset_server_create({root,4,1,1,1,128,64,65536,256});
    Decoder d{};a::AssetTypeId type{};check(s&&a::asset_register(s,{decode,nullptr,nullptr,&d,nullptr},&type)==a::ASSET_OK,"server");
    a::AssetHandle first{},alias{},second{};
    check(v::request_ready(s,type,"first",&first)&&v::request_ready(s,type,"./first",&alias)&&
          same(first,alias)&&get(s,first,type)==4,"normalized cache identity");
    check(__atomic_load_n(&d.calls,__ATOMIC_RELAXED)==1&&a::asset_stats(s).pending==0,"duplicate decoded once");
    a::AssetInfo info{};check(a::asset_info(s,first,&info)==a::ASSET_OK&&info.references==2,"both leases retained");
    check(v::request_ready(s,type,"second",&second)&&get(s,second,type)==7,"real second file");
    const auto before=a::asset_stats(s);a::AssetHandle x{},y{};
    check(!v::request_ready(s,type,"malformed",&x)&&!x.generation&&a::asset_stats(s).pending==0&&
          a::asset_stats(s).entries==before.entries,"worker decode failure releases its only lease");
    check(!v::request_ready(s,type,"not-found",&x)&&!x.generation&&a::asset_stats(s).pending==0&&
          a::asset_stats(s).entries==before.entries,"missing file rollback");
    check(a::asset_info(s,first,&info)==a::ASSET_OK&&info.references==2&&get(s,first,type)==4,"other leases unchanged on failure");
    check(v::request_ready(s,type,"first",&x,1)&&v::request_ready(s,type,"second",&y,2)&&
          !same(x,first)&&get(s,x,type)==5&&get(s,y,type)==9,"variant identity");
    const auto requests=a::asset_stats(s).requests;
    check(!v::request_ready(s,type,"second",&first)&&same(first,alias)&&a::asset_stats(s).requests==requests,
          "nonempty destination rejected without mutation");
    a::AssetHandle z{};
    check(!v::request_ready(s,type,"first",&z,3)&&!z.generation&&a::asset_stats(s).entries==4&&
          a::asset_stats(s).pending==0,"resident capacity failure does not retry or publish");
    check(!v::request_ready(s,type,"",&z)&&!z.generation,"empty required key rejected");
    check(a::asset_release(s,x)==a::ASSET_OK&&v::request_ready(s,type,"first",&z,3)&&get(s,z,type)==7,
          "server remains usable after failed admission");
    a::asset_server_destroy(s);
    const char *names[]{"first","second","malformed"};for(const char *name : names){char path[512]{};snprintf(path,sizeof(path),"%s/%s",root,name);unlink(path);}
    rmdir(root);puts("startup sequential asset wait passed");return 0;
}
