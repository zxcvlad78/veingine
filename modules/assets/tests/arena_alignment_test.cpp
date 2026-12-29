#include "veingine/assets/server.hpp"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
namespace {
using namespace veingine::assets;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"arena alignment:%d %s\n",__LINE__,#x);exit(1);} } while(0)
constexpr size_t alignments[]{1,2,4,8,16,32,64,128,256,1024,4096};
constexpr size_t count=sizeof(alignments)/sizeof(*alignments);
struct Spec {size_t size,alignment;};
struct Segments {const uint8_t *parts[count];};
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
void drain(AssetServer *server){
    const auto deadline=clock_ns()+UINT64_C(5000000000);
    while(asset_stats(server).pending&&clock_ns()<deadline)if(!asset_pump(server,4))usleep(20);
    CHECK(!asset_stats(server).pending);
}
AssetInfo info(AssetServer *s,AssetHandle h){AssetInfo out{};CHECK(asset_info(s,h,&out)==ASSET_OK);return out;}
AssetError one(const AssetInput &in,AssetArena *arena,void *,void **out){
    if(in.size!=sizeof(Spec))return {ASSET_DECODE,0};
    Spec spec{};memcpy(&spec,in.bytes,sizeof(spec));
    auto *p=static_cast<uint8_t *>(asset_allocate(arena,spec.size,spec.alignment));
    if(!p)return {asset_allocation_status(arena),0};
    CHECK(!(reinterpret_cast<uintptr_t>(p)&(spec.alignment-1)));
    memset(p,0x6a,spec.size);*out=p;return {ASSET_OK,0};
}
AssetError many(const AssetInput &,AssetArena *arena,void *,void **out){
    auto *p=static_cast<Segments *>(asset_allocate(arena,sizeof(Segments),alignof(Segments)));
    if(!p)return {asset_allocation_status(arena),0};
    for(size_t i=0;i<count;++i){
        const auto n=13+i*3;
        auto *part=static_cast<uint8_t *>(asset_allocate(arena,n,alignments[i]));
        if(!part)return {asset_allocation_status(arena),0};
        CHECK(!(reinterpret_cast<uintptr_t>(part)&(alignments[i]-1)));
        memset(part,uint8_t(i+1),n);p->parts[i]=part;
    }
    *out=p;return {ASSET_OK,0};
}
AssetConfig config(size_t budget,size_t reserve){return {nullptr,4,2,1,1,64,64,budget,8192,reserve};}
void verify(const void *payload,Spec spec){
    CHECK(payload&&!(reinterpret_cast<uintptr_t>(payload)&(spec.alignment-1)));
    for(size_t i=0;i<spec.size;++i)CHECK(static_cast<const uint8_t *>(payload)[i]==0x6a);
}
size_t exact(Spec spec,size_t budget,size_t reserve,bool fail=false){
    auto *s=asset_server_create(config(budget,reserve));AssetTypeId t{};AssetHandle h{};
    CHECK(s&&asset_register(s,{one,nullptr,nullptr,nullptr},&t)==ASSET_OK);
    CHECK(asset_request_memory(s,t,"spec",0,&spec,sizeof(spec),&h)==ASSET_OK);drain(s);
    const auto status=info(s,h);
    const size_t bytes=asset_stats(s).payload_bytes;
    if(fail){CHECK(status.state==ASSET_FAILED&&status.error.status==ASSET_LIMIT&&!asset_get(s,h,t));}
    else{CHECK(status.state==ASSET_READY);verify(asset_get(s,h,t),spec);}
    CHECK(asset_stats(s).payload_peak<=budget);
    CHECK(asset_release(s,h)==ASSET_OK&&!asset_stats(s).payload_bytes&&asset_server_destroy(s)==ASSET_OK);
    return bytes;
}
void contract(){
    for(size_t i=0;i<count;++i){
        const Spec spec{17+i,alignments[i]};
        const auto bytes=exact(spec,65536,0);
        // Same requested payload size when a larger eager block is refused:
        // actual tight reference resident + copied input, no arbitrary header size.
        CHECK(bytes>sizeof("spec")&&exact(spec,bytes+sizeof(spec),8192)==bytes);
        exact(spec,bytes+sizeof(spec)-1,8192,true);
        printf("single alignment=%zu bytes=%zu resident_key_and_payload=%zu\n",spec.alignment,spec.size,bytes);
    }
    auto *s=asset_server_create(config(65536,0));AssetTypeId t{};AssetHandle h{};
    CHECK(s&&asset_register(s,{many,nullptr,nullptr,nullptr},&t)==ASSET_OK);
    CHECK(asset_request_memory(s,t,"segments",0,nullptr,0,&h)==ASSET_OK);drain(s);
    auto *p=static_cast<const Segments *>(asset_get(s,h,t));CHECK(p);
    for(size_t i=0;i<count;++i){
        CHECK(!(reinterpret_cast<uintptr_t>(p->parts[i])&(alignments[i]-1)));
        for(size_t j=0;j<13+i*3;++j)CHECK(p->parts[i][j]==uint8_t(i+1));
    }
    const auto payload=asset_stats(s).payload_bytes;
    CHECK(asset_reload_memory(s,h,nullptr,0)==ASSET_OK);drain(s);
    CHECK(info(s,h).revision==2&&asset_stats(s).payload_bytes&&asset_stats(s).payload_peak<=65536);
    p=static_cast<const Segments *>(asset_get(s,h,t));CHECK(p);
    for(size_t i=0;i<count;++i)for(size_t j=0;j<13+i*3;++j)CHECK(p->parts[i][j]==uint8_t(i+1));
    CHECK(asset_release(s,h)==ASSET_OK&&!asset_stats(s).payload_bytes&&asset_server_destroy(s)==ASSET_OK);
    printf("mixed alignment segments original resident=%zu exact payload reload and reclaim PASS\n",payload);
}
}
int main(){contract();}
