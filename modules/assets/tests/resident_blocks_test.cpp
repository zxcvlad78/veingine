#include "veingine/assets/server.hpp"
#include "veingine/assets/read_pass.hpp"
#include "../src/internal.hpp"
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace {
using namespace veingine::assets;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"resident blocks:%d: %s\n",__LINE__,#x);exit(1);} } while(0)
struct Payload {uint64_t id;const uint8_t *detail;size_t bytes;};
struct State {uint32_t destroys;uint64_t sum;};
const char type_tag{};
uint64_t ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
void drain(AssetServer *s){
    const auto deadline=ns()+UINT64_C(10000000000);
    while(asset_stats(s).pending&&ns()<deadline)if(!asset_pump(s,256))usleep(20);
    CHECK(!asset_stats(s).pending);
}
AssetInfo info(AssetServer *s,AssetHandle h){AssetInfo out{};CHECK(asset_info(s,h,&out)==ASSET_OK);return out;}
AssetError make_payload(AssetArena *arena,uint64_t id,void **out){
    auto *p=static_cast<Payload *>(asset_allocate(arena,sizeof(Payload),alignof(Payload)));
    if(!p)return {asset_allocation_status(arena),0};
    // Force several arena blocks with different alignments. The resident
    // ownership must retain all of them, including the first object.
    constexpr size_t bytes=191;
    auto *detail=static_cast<uint8_t *>(asset_allocate(arena,bytes,64));
    if(!detail)return {asset_allocation_status(arena),0};
    auto *tail=static_cast<uint8_t *>(asset_allocate(arena,257,32));
    if(!tail)return {asset_allocation_status(arena),0};
    memset(detail,uint8_t(id),bytes);memset(tail,uint8_t(id^0xff),257);
    *p={id,detail,bytes};*out=p;
    // A loader may decline an optional allocation yet successfully return
    // its valid native object. Allocation status has no resident consumer.
    CHECK(!asset_allocate(arena,1,3)&&asset_allocation_status(arena)==ASSET_INVALID);
    return {ASSET_OK,0};
}
AssetError decode(const AssetInput &in,AssetArena *arena,void *,void **out){
    if(in.size!=sizeof(uint64_t))return {ASSET_DECODE,13};
    uint64_t id{};memcpy(&id,in.bytes,sizeof(id));
    const auto status=make_payload(arena,id,out);
    return status.status==ASSET_OK&&id==1?AssetError{ASSET_OK,INT_MIN}:status;
}
AssetError finalize(const void *payload,AssetArena *arena,void *,void **out){
    const auto *p=static_cast<const Payload *>(payload);
    CHECK(p&&p->detail[0]==uint8_t(p->id)&&p->detail[p->bytes-1]==uint8_t(p->id));
    const auto status=make_payload(arena,p->id,out);
    // Valid partially finalized object on declared failure; server must
    // call its destroy exactly once while its blocks remain alive.
    if(status.status!=ASSET_OK)return status;
    if(p->id==99)return {ASSET_FINALIZE,17};
    return {ASSET_OK,p->id==2?INT_MAX:0};
}
void destroy(void *data,void *opaque){
    const auto &p=*static_cast<const Payload *>(data);auto &s=*static_cast<State *>(opaque);
    for(size_t i=0;i<p.bytes;++i)CHECK(p.detail[i]==uint8_t(p.id));
    ++s.destroys;s.sum+=p.id;
}
AssetConfig config(uint32_t count,uint32_t pending){return {nullptr,count,4,pending,1,128,64,size_t(count)*4096+4096,128};}
AssetHandle load(AssetServer *s,AssetTypeId t,const char *key,uint64_t id){
    AssetHandle h{};CHECK(asset_request_memory(s,t,key,0,&id,sizeof(id),&h)==ASSET_OK);return h;
}
const Payload *get(AssetServer *s,AssetHandle h,AssetTypeId t,uint64_t id,uint64_t revision){
    uint64_t actual_revision{};
    const auto *p=static_cast<const Payload *>(asset_get_ready(s,h,t,&type_tag,&actual_revision));
    CHECK(p&&p->id==id&&actual_revision==revision&&p->bytes==191);
    for(size_t i=0;i<p->bytes;++i)CHECK(p->detail[i]==uint8_t(id));
    return p;
}
void contract(){
    State state{};auto *s=asset_server_create(config(16,4));CHECK(s);
    AssetTypeId raw{},native{};
    CHECK(asset_register(s,{decode,nullptr,destroy,&state,&type_tag},&raw)==ASSET_OK&&
          asset_register(s,{decode,finalize,destroy,&state,&type_tag},&native)==ASSET_OK);
    auto a=load(s,raw,"direct",1),b=load(s,native,"finalized",2);drain(s);
    const auto *old_a=get(s,a,raw,1,1),*old_b=get(s,b,native,2,1);
    CHECK(info(s,a).error.status==ASSET_OK&&info(s,a).error.detail==INT_MIN&&
          info(s,b).error.status==ASSET_OK&&info(s,b).error.detail==INT_MAX);
    const auto first=asset_stats(s);CHECK(first.ready==2&&first.payload_bytes&&first.pending==0&&state.destroys==0);
    // Exact read rejection and revision exhaustion remain owner-local.
    const char wrong_tag{};uint64_t unchanged=77;
    CHECK(!asset_get_ready(s,a,raw,&wrong_tag,&unchanged)&&unchanged==77);
    CHECK(!asset_get_ready(s,a,native,&type_tag,&unchanged)&&unchanged==77);
    CHECK(!asset_get_settled(s,a,raw,&wrong_tag,&unchanged)&&unchanged==77);
    CHECK(!asset_get_settled(s,a,native,&type_tag,&unchanged)&&unchanged==77);
    CHECK(!asset_get_settled(s,{},raw,&type_tag,&unchanged)&&unchanged==77);
    CHECK(asset_get_settled(s,a,{},&type_tag,&unchanged)==old_a&&unchanged==1);
    CHECK(asset_get_settled(s,b,native,&type_tag,&unchanged)==old_b&&unchanged==1);
    unchanged=77;
    State foreign_state{};auto *foreign=asset_server_create(config(4,2));CHECK(foreign);
    AssetTypeId foreign_type{};
    CHECK(asset_register(foreign,{decode,nullptr,destroy,&foreign_state,&type_tag},&foreign_type)==ASSET_OK);
    auto foreign_h=load(foreign,foreign_type,"direct",1);drain(foreign);
    CHECK(!asset_get_settled(s,foreign_h,raw,&type_tag,&unchanged)&&unchanged==77);
    CHECK(!asset_get_settled(s,a,foreign_type,&type_tag,&unchanged)&&unchanged==77);
    CHECK(asset_release(foreign,foreign_h)==ASSET_OK&&asset_server_destroy(foreign)==ASSET_OK);
    uint8_t bad=0;uint64_t value=99;
    s->slots[a.slot].revision=UINT64_MAX;
    CHECK(asset_reload_memory(s,a,&value,sizeof(value))==ASSET_LIMIT&&info(s,a).revision==UINT64_MAX&&
          !info(s,a).pending&&asset_stats(s).publications==first.publications);
    CHECK(get(s,a,raw,1,UINT64_MAX)==old_a);
    s->slots[a.slot].revision=1;
    CHECK(asset_reload_memory(s,a,&bad,sizeof(bad))==ASSET_OK&&asset_reload_memory(s,b,&value,sizeof(value))==ASSET_OK);
    CHECK(get(s,a,raw,1,1)==old_a&&get(s,b,native,2,1)==old_b);
    CHECK(!asset_get_settled(s,a,raw,&type_tag,&unchanged)&&unchanged==77);
    CHECK(!asset_get_settled(s,b,native,&type_tag,&unchanged)&&unchanged==77);
    drain(s);CHECK(info(s,a).error.status==ASSET_DECODE&&info(s,a).error.detail==13&&
                   info(s,b).error.status==ASSET_FINALIZE&&info(s,b).error.detail==17);
    CHECK(get(s,a,raw,1,1)==old_a&&get(s,b,native,2,1)==old_b&&
          asset_stats(s).payload_bytes==first.payload_bytes&&state.destroys==1&&state.sum==99);
    CHECK(!asset_get_settled(s,a,raw,&type_tag,&unchanged)&&unchanged==77);
    CHECK(!asset_get_settled(s,b,native,&type_tag,&unchanged)&&unchanged==77);
    value=3;CHECK(asset_reload_memory(s,a,&value,sizeof(value))==ASSET_OK);
    value=4;CHECK(asset_reload_memory(s,b,&value,sizeof(value))==ASSET_OK);drain(s);
    CHECK(asset_get_settled(s,a,{},&type_tag,&unchanged)==get(s,a,raw,3,2)&&unchanged==2);
    CHECK(asset_get_settled(s,b,native,&type_tag,&unchanged)==get(s,b,native,4,2)&&unchanged==2);
    unchanged=77;
    CHECK(info(s,a).error.status==ASSET_OK&&info(s,a).error.detail==0&&
          info(s,b).error.status==ASSET_OK&&info(s,b).error.detail==0);
    CHECK(asset_stats(s).payload_bytes==first.payload_bytes&&state.destroys==3&&state.sum==102);
    const void *pinned{};CHECK(asset_pin_ready(s,a,raw,&pinned)==ASSET_OK&&asset_reload_memory(s,a,&value,sizeof(value))==ASSET_BUSY);
    CHECK(asset_release(s,a)==ASSET_OK&&asset_unpin(s,a)==ASSET_OK&&state.destroys==4&&state.sum==105);
    AssetInfo stale{};CHECK(asset_info(s,a,&stale)==ASSET_STALE);
    auto reused=load(s,raw,"reused",5);drain(s);CHECK(reused.slot==a.slot&&reused.generation!=a.generation);
    CHECK(!asset_get_settled(s,a,raw,&type_tag,&unchanged)&&unchanged==77);
    CHECK(asset_get_settled(s,reused,raw,&type_tag,&unchanged)==get(s,reused,raw,5,1)&&unchanged==1);
    CHECK(asset_release(s,reused)==ASSET_OK&&asset_release(s,b)==ASSET_OK&&
          state.destroys==6&&state.sum==114&&!asset_stats(s).entries&&!asset_stats(s).payload_bytes);
    // Destruction with both ready and pending resources must reclaim all
    // engine-owned blocks; only published objects call external destroy.
    auto c=load(s,native,"ready at destroy",6);drain(s);get(s,c,native,6,1);
    auto pending=load(s,raw,"pending at destroy",7);CHECK(pending.generation);
    CHECK(asset_server_destroy(s)==ASSET_OK&&state.destroys==7&&state.sum==120);
    puts("resident arena: direct/finalize, multi-block optional failure, failed reload preservation, exact release/reuse and teardown PASS");
}
AssetError tiny(const AssetInput &in,AssetArena *arena,void *,void **out){
    if(in.size!=sizeof(uint64_t))return {ASSET_DECODE,0};
    auto *p=static_cast<uint64_t *>(asset_allocate(arena,sizeof(uint64_t),alignof(uint64_t)));
    if(!p)return {asset_allocation_status(arena),0};
    memcpy(p,in.bytes,sizeof(*p));*out=p;return {ASSET_OK,0};
}
int compare(const void *a,const void *b){
    const auto x=*static_cast<const uint64_t *>(a),y=*static_cast<const uint64_t *>(b);return (x>y)-(x<y);
}
void benchmark(uint32_t count){
    const auto begin=ns();auto *s=asset_server_create(config(count,256));CHECK(s);const auto created=ns();
    AssetTypeId type{};CHECK(asset_register(s,{tiny,nullptr,nullptr,nullptr,&type_tag},&type)==ASSET_OK);
    auto *handles=static_cast<AssetHandle *>(malloc(size_t(count)*sizeof(AssetHandle)));CHECK(handles);
    for(uint32_t i=0;i<count;++i){
        char key[64];snprintf(key,sizeof(key),"bench/%u",i);
        while(asset_stats(s).pending>=256){if(!asset_pump(s,256))usleep(20);}
        handles[i]=load(s,type,key,i);
    }
    drain(s);const auto loaded=ns();const auto stats=asset_stats(s);
    constexpr uint32_t rounds=9,visits=1000000;uint64_t samples[rounds]{},sum=0;
    for(uint32_t r=0;r<rounds;++r){
        const auto start=ns();uint32_t index=r;
        uint64_t checksum=0;
        for(uint32_t i=0;i<visits;++i){
            uint64_t revision{};
            const auto *p=static_cast<const uint64_t *>(asset_get_ready(s,handles[index],type,&type_tag,&revision));
            CHECK(p&&revision==1);checksum+=*p;index+=7919;if(index>=count)index-=count;
        }
        samples[r]=ns()-start;CHECK(checksum==uint64_t(visits/count)*count*(count-1)/2);sum+=checksum;
    }
    qsort(samples,rounds,sizeof(uint64_t),compare);
    CHECK(asset_stats(s).metadata_bytes==stats.metadata_bytes&&asset_stats(s).payload_bytes==stats.payload_bytes);
    auto start=ns();uint32_t index=0;
    for(uint32_t i=0;i<count;++i){
        CHECK(asset_release(s,handles[index])==ASSET_OK);index+=7919;if(index>=count)index-=count;
    }
    const auto released=ns();
    CHECK(!asset_stats(s).entries&&!asset_stats(s).payload_bytes&&asset_server_destroy(s)==ASSET_OK);
    printf("resident count=%u slot=%zu meta_slot=%zu metadata=%zu payload=%zu create_ms=%.3f load_ms=%.3f lookup_p50_ns=%.3f lookup_p95_ns=%.3f release_ms=%.3f digest=%llu\n",
           count,sizeof(Slot),sizeof(Metadata),stats.metadata_bytes,stats.payload_bytes,double(created-begin)/1e6,
           double(loaded-created)/1e6,double(samples[rounds/2])/visits,double(samples[rounds-1])/visits,
           double(released-start)/1e6,static_cast<unsigned long long>(sum));
    free(handles);
}
}
int main(int argc,char **argv){
    contract();
    if(argc==2&&!strcmp(argv[1],"--bench")){benchmark(10000);benchmark(100000);}
    else CHECK(argc==1);
}
