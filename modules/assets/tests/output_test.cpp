#include "veingine/assets/server.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/assets/read_pass.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
using namespace veingine::assets;
const char tag{};
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"Asset output: %s\n",label);exit(1);}}
AssetError decode(const AssetInput &in,AssetArena *arena,void *,void **out){
    if(in.size!=sizeof(uint32_t))return {ASSET_DECODE,0};
    auto *v=static_cast<uint32_t *>(asset_allocate(arena,sizeof(uint32_t),alignof(uint32_t)));
    if(!v)return {asset_allocation_status(arena),0};
    memcpy(v,in.bytes,sizeof(*v));*out=v;return {ASSET_OK,0};
}
AssetConfig config(){return {nullptr,8,4,4,1,128,64,8192,128};}
template<class T> struct Unaligned {
    alignas(T) unsigned char storage[sizeof(T)+1];
};
template<class T> T *prepare(Unaligned<T> &out){
    memset(out.storage,0xa5,sizeof(out.storage));
    return reinterpret_cast<T *>(out.storage+1);
}
template<class T> void unchanged(const Unaligned<T> &out){
    for(auto byte:out.storage)check(byte==0xa5,"declared output untouched");
}
void drain(AssetServer *s){
    for(uint32_t i=0;i<2000&&asset_stats(s).pending;++i){asset_wait_completion(s,5);asset_pump(s,4);}
    check(!asset_stats(s).pending,"ready");
}
bool same(AssetStats a,AssetStats b){
    return a.entries==b.entries&&a.pending==b.pending&&a.ready==b.ready&&a.failed==b.failed&&a.requests==b.requests&&
        a.hits==b.hits&&a.publications==b.publications&&a.failures==b.failures&&a.payload_bytes==b.payload_bytes&&
        a.metadata_bytes==b.metadata_bytes;
}
void mount_outputs(){
    Unaligned<AssetError> error_bytes{};auto *bad_error=prepare(error_bytes);
    auto cfg=config();cfg.root="invalid-with-pack";
    PackLimits limits{};
    check(!asset_server_create_packed(cfg,"unused",limits,bad_error),"misaligned pack diagnostic rejected");
    unchanged(error_bytes);
    cfg.root=nullptr;
    alignas(AssetPack*) unsigned char storage[sizeof(AssetPack*)+sizeof(AssetError)]{};
    const AssetPack *zero=nullptr;memcpy(storage,&zero,sizeof(zero));
    unsigned char before[sizeof(storage)];memcpy(before,storage,sizeof(storage));
    check(!asset_server_create_from_pack(cfg,reinterpret_cast<AssetPack**>(storage),reinterpret_cast<AssetError*>(storage))&&
          !memcmp(storage,before,sizeof(storage)),"overlapping owner/diagnostic rejected unchanged");
    Unaligned<AssetPack*> source_bytes{};
    auto **source=prepare(source_bytes);memcpy(source_bytes.storage+1,&zero,sizeof(zero));
    unsigned char source_before[sizeof(source_bytes.storage)];
    memcpy(source_before,source_bytes.storage,sizeof(source_before));
    AssetError diagnostic{ASSET_OK,19};
    check(!asset_server_create_from_pack(cfg,source,&diagnostic)&&diagnostic.status==ASSET_OK&&diagnostic.detail==19&&
        !memcmp(source_before,source_bytes.storage,sizeof(source_before)),"misaligned pack owner rejected unchanged");
    check(!asset_server_create_from_pack(cfg,nullptr,&diagnostic)&&diagnostic.status==ASSET_INVALID,"null source diagnostic");
}
void run(const char *mode){
    if(!mode||!strcmp(mode,"mount")){mount_outputs();if(mode)return;}
    auto *s=asset_server_create(config());check(s,"server");
    const auto loader=AssetLoader{decode,nullptr,nullptr,nullptr,&tag};
    if(!mode||!strcmp(mode,"register")){
        Unaligned<AssetTypeId> bad{};auto *out=prepare(bad);
        check(asset_register(s,loader,out)==ASSET_INVALID,"misaligned registry output rejected");unchanged(bad);
    }
    AssetTypeId type{};check(asset_register(s,loader,&type)==ASSET_OK&&type.index==1,"first actual type");
    if(mode&&!strcmp(mode,"register")){check(asset_server_destroy(s)==ASSET_OK,"close");return;}
    const uint32_t value=42;const auto before=asset_stats(s);
    if(!mode||!strcmp(mode,"request")){
        Unaligned<AssetHandle> bad{};auto *out=prepare(bad);
        check(asset_request_memory(s,type,"value",0,&value,sizeof(value),out)==ASSET_INVALID,"misaligned request rejected");
        unchanged(bad);check(same(before,asset_stats(s)),"request counter/publication untouched");
    }
    AssetHandle h{};check(asset_request_memory(s,type,"value",0,&value,sizeof(value),&h)==ASSET_OK,"actual request");drain(s);
    const auto resident=asset_stats(s);AssetInfo info{};
    check(asset_info(s,h,&info)==ASSET_OK&&info.references==1,"actual reference");
    if(!mode||!strcmp(mode,"request")){
        Unaligned<AssetHandle> bad{};auto *out=prepare(bad);
        check(asset_request_memory(s,type,"value",0,&value,sizeof(value),out)==ASSET_INVALID,"misaligned cached request rejected");
        unchanged(bad);check(same(resident,asset_stats(s))&&asset_info(s,h,&info)==ASSET_OK&&info.references==1,"cached reference unchanged");
    }
    if(!mode||!strcmp(mode,"pin")){
        Unaligned<const void*> bad{};auto *out=prepare(bad);
        check(asset_pin_ready(s,h,type,out)==ASSET_INVALID,"misaligned pin output rejected");
        unchanged(bad);check(asset_info(s,h,&info)==ASSET_OK&&info.references==1,"pin did not acquire");
        const void *payload=nullptr;check(asset_pin_ready(s,h,type,&payload)==ASSET_OK&&*static_cast<const uint32_t*>(payload)==value,"valid pin");
        check(asset_unpin(s,h)==ASSET_OK,"release valid pin");
    }
    if(!mode||!strcmp(mode,"info")){
        Unaligned<AssetInfo> bad{};auto *out=prepare(bad);
        check(asset_info(s,h,out)==ASSET_INVALID,"misaligned info rejected");unchanged(bad);
    }
    if(!mode||!strcmp(mode,"revision")){
        Unaligned<uint64_t> bad{};auto *out=prepare(bad);
        check(!asset_get_ready(s,h,type,&tag,out),"misaligned ready revision rejected");
        check(!asset_get_settled(s,h,type,&tag,out),"misaligned settled revision rejected");unchanged(bad);
        uint64_t revision{};const auto *result=static_cast<const uint32_t*>(asset_get_settled(s,h,type,&tag,&revision));
        check(result&&*result==value&&revision==info.revision,"valid read/revision");
    }
    check(asset_release(s,h)==ASSET_OK&&asset_server_destroy(s)==ASSET_OK,"close");
}
}
int main(int argc,char **argv){
    check(argc<=2,"mode");run(argc==2?argv[1]:nullptr);
    puts("Asset single typed outputs: alignment, ownership alias, unchanged counters, exact valid read/pin PASS");
}
