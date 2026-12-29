#include "veingine/assets/server.hpp"
#include "../src/internal.hpp"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace {
using namespace veingine::assets;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"pin batch:%d: %s\n",__LINE__,#x);exit(1);} } while(0)
const char tag{},other_tag{};
struct State { AssetServer *server; AssetHandle live; uint32_t destroyed; bool callback_checked; };
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
AssetError decode(const AssetInput &in,AssetArena *arena,void *,void **out){
    if(in.size!=sizeof(uint32_t))return {ASSET_DECODE,0};
    auto *v=static_cast<uint32_t *>(asset_allocate(arena,sizeof(uint32_t),alignof(uint32_t)));
    if(!v)return {asset_allocation_status(arena),0};
    memcpy(v,in.bytes,sizeof(*v));*out=v;return {ASSET_OK,0};
}
void destroy(void *,void *opaque){
    auto &state=*static_cast<State *>(opaque);++state.destroyed;
    if(state.live.owner){
        AssetPinned row{state.live,&tag};
        CHECK(asset_pin_ready_many(state.server,&state.live,1,&tag,&row)==ASSET_BUSY);
        CHECK(row.value==&tag&&asset_unpin_many(state.server,&row,1)==ASSET_BUSY);
        CHECK(asset_server_quiesce(state.server)==ASSET_BUSY&&asset_server_destroy(state.server)==ASSET_BUSY);
        state.callback_checked=true;
    }
}
AssetConfig config(uint32_t count){
    return {nullptr,count,4, count<256?count:256,1,128,64,size_t(count)*512,128};
}
void drain(AssetServer *s){
    const auto deadline=clock_ns()+UINT64_C(10000000000);
    while(asset_stats(s).pending&&clock_ns()<deadline){
        if(!asset_pump(s,256))usleep(20);
    }
    CHECK(!asset_stats(s).pending);
}
uint32_t refs(AssetServer *s,AssetHandle h){
    AssetInfo i{};CHECK(asset_info(s,h,&i)==ASSET_OK);return i.references;
}
AssetHandle load(AssetServer *s,AssetTypeId type,const char *name,uint32_t value){
    AssetHandle h{};CHECK(asset_request_memory(s,type,name,0,&value,sizeof(value),&h)==ASSET_OK);return h;
}
struct Foreign {AssetServer *server;AssetHandle handle;AssetPinned result;AssetStatus pin,unpin;};
void *foreign(void *opaque){
    auto &f=*static_cast<Foreign *>(opaque);
    f.pin=asset_pin_ready_many(f.server,&f.handle,1,&tag,&f.result);
    f.unpin=asset_unpin_many(f.server,&f.result,1);return nullptr;
}
void shutdown_lease(){
    State state{};auto *s=asset_server_create(config(4));CHECK(s);state.server=s;
    AssetTypeId type{};CHECK(asset_register(s,{decode,nullptr,destroy,&state,&tag},&type)==ASSET_OK);
    const auto h=load(s,type,"shutdown",42);drain(s);
    const void *value=nullptr;CHECK(asset_pin_ready(s,h,type,&value)==ASSET_OK);
    CHECK(asset_release(s,h)==ASSET_OK);
    const auto status=asset_server_destroy(s);
    if(status!=ASSET_BUSY){
        fprintf(stderr,"live lease destroy returned %u, expected ASSET_BUSY=%u\n",unsigned(status),unsigned(ASSET_BUSY));
        exit(1); // The legacy implementation may have consumed the server.
    }
    CHECK(!state.destroyed&&*static_cast<const uint32_t *>(value)==42&&refs(s,h)==1&&s->pinned_slots==1);
    // Refusal must not stop workers or publish/destroy resident values.
    const auto unrelated=load(s,type,"unrelated",17);drain(s);
    const AssetHandle handles[]{h,unrelated,h};
    AssetPinned rows[3]{};
    CHECK(asset_pin_ready_many(s,handles,3,&tag,rows)==ASSET_OK&&s->pinned_slots==2);
    CHECK(asset_server_destroy(s)==ASSET_BUSY&&!state.destroyed);
    CHECK(asset_server_quiesce(s)==ASSET_OK&&asset_server_quiesce(s)==ASSET_OK&&s->started==0);
    CHECK(asset_server_destroy(s)==ASSET_BUSY&&*static_cast<const uint32_t *>(value)==42);
    AssetTypeId rejected_type{};AssetHandle rejected{};
    const uint32_t new_value=9;const void *unused=&tag;
    CHECK(asset_register(s,{decode,nullptr,destroy,&state,&tag},&rejected_type)==ASSET_BUSY&&!rejected_type.index);
    CHECK(asset_request_memory(s,type,"stopped",0,&new_value,sizeof(new_value),&rejected)==ASSET_BUSY&&!rejected.owner);
    CHECK(asset_retain(s,unrelated)==ASSET_BUSY&&asset_reload_memory(s,unrelated,&new_value,sizeof(new_value))==ASSET_BUSY);
    CHECK(asset_pin_ready(s,unrelated,type,&unused)==ASSET_BUSY&&unused==&tag);
    AssetPinned denied{h,&tag};
    CHECK(asset_pin_ready_many(s,&unrelated,1,&tag,&denied)==ASSET_BUSY&&denied.value==&tag&&asset_pump(s,4)==0);
    CHECK(asset_unpin_many(s,rows,3)==ASSET_OK&&s->pinned_slots==1);
    CHECK(asset_unpin(s,h)==ASSET_OK&&state.destroyed==1&&s->pinned_slots==0);
    CHECK(asset_release(s,unrelated)==ASSET_OK&&state.destroyed==2);
    CHECK(asset_server_destroy(s)==ASSET_OK);
}
void shutdown_pending(){
    State state{};auto *s=asset_server_create(config(4));CHECK(s);state.server=s;
    AssetTypeId type{};CHECK(asset_register(s,{decode,nullptr,destroy,&state,&tag},&type)==ASSET_OK);
    const auto h=load(s,type,"old",17);drain(s);
    const auto before=asset_stats(s);
    AssetInfo old{};CHECK(asset_info(s,h,&old)==ASSET_OK&&old.state==ASSET_READY);
    const uint32_t new_value=19;CHECK(asset_reload_memory(s,h,&new_value,sizeof(new_value))==ASSET_OK);
    const auto loading=load(s,type,"loading",21);
    CHECK(asset_server_quiesce(s)==ASSET_OK&&asset_stats(s).pending==0);
    AssetInfo info{};
    CHECK(asset_info(s,h,&info)==ASSET_OK&&info.state==ASSET_READY&&!info.pending&&
          info.revision==old.revision&&info.error.status==ASSET_CANCELLED&&
          *static_cast<const uint32_t *>(asset_get(s,h,type))==17);
    CHECK(asset_info(s,loading,&info)==ASSET_OK&&info.state==ASSET_FAILED&&!info.pending&&
          info.error.status==ASSET_CANCELLED&&!asset_get(s,loading,type));
    CHECK(asset_stats(s).publications==before.publications&&!state.destroyed);
    CHECK(asset_release(s,h)==ASSET_OK&&state.destroyed==1); // old resident destructor now, not at server destruction
    CHECK(asset_release(s,loading)==ASSET_OK&&!asset_stats(s).entries&&!asset_stats(s).payload_bytes);
    CHECK(asset_server_destroy(s)==ASSET_OK);
}
void contract(){
    State state{};auto *s=asset_server_create(config(16));CHECK(s);state.server=s;
    AssetTypeId a{},b{},c{};
    CHECK(asset_register(s,{decode,nullptr,destroy,&state,&tag},&a)==ASSET_OK);
    CHECK(asset_register(s,{decode,nullptr,destroy,&state,&other_tag},&b)==ASSET_OK);
    CHECK(asset_register(s,{decode,nullptr,destroy,&state,&tag},&c)==ASSET_OK);
    const auto h=load(s,a,"a",7),wrong=load(s,b,"b",8),compatible=load(s,c,"c",9);drain(s);
    state.live=h;
    AssetHandle failed{};
    const uint8_t invalid=0;
    CHECK(asset_request_memory(s,a,"failed",0,&invalid,sizeof(invalid),&failed)==ASSET_OK);
    drain(s);
    const auto pending=load(s,a,"pending",10);
    AssetPinned rows[3]{{h,&tag},{h,&tag},{h,&tag}};
    unsigned char before[sizeof(rows)];memcpy(before,rows,sizeof(rows));
    auto reject=[&](AssetHandle last,AssetStatus status){
        const AssetHandle handles[]{h,h,last};
        CHECK(asset_pin_ready_many(s,handles,3,&tag,rows)==status);
        CHECK(!memcmp(rows,before,sizeof(rows))&&refs(s,h)==1&&state.destroyed==0&&!s->pinned_slots);
    };
    reject(pending,ASSET_BUSY);reject(wrong,ASSET_INVALID);reject(failed,ASSET_INVALID);
    auto stale=h;++stale.generation;reject(stale,ASSET_STALE);
    auto foreign_handle=h;++foreign_handle.owner;reject(foreign_handle,ASSET_STALE);
    // White-box counter boundary: two duplicate occurrences would overflow.
    s->slots[h.slot].references=UINT32_MAX-1;
    const AssetHandle twice[]{h,h};
    CHECK(asset_pin_ready_many(s,twice,2,&tag,rows)==ASSET_LIMIT);
    CHECK(refs(s,h)==UINT32_MAX-1&&!s->slots[h.slot].pins&&!s->pinned_slots&&!memcmp(rows,before,sizeof(rows)));
    s->slots[h.slot].references=1;
    // Backing byte arrays are valid and live; the typed views deliberately
    // violate only natural alignment. Reject before reading/writing rows.
    alignas(AssetHandle) uint8_t input_bytes[sizeof(AssetHandle)+1]{};
    memcpy(input_bytes+1,&h,sizeof(h));
    alignas(AssetPinned) uint8_t output_bytes[sizeof(AssetPinned)+1];
    memset(output_bytes,0xa5,sizeof(output_bytes));
    const auto *unaligned_input=reinterpret_cast<const AssetHandle *>(input_bytes+1);
    auto *unaligned_output=reinterpret_cast<AssetPinned *>(output_bytes+1);
    CHECK(asset_pin_ready_many(s,unaligned_input,1,&tag,rows)==ASSET_INVALID);
    CHECK(asset_pin_ready_many(s,&h,1,&tag,unaligned_output)==ASSET_INVALID);
    for(const auto b:output_bytes)CHECK(b==0xa5);
    CHECK(!memcmp(rows,before,sizeof(rows))&&refs(s,h)==1&&!s->pinned_slots);
    AssetPinned one{};
    CHECK(asset_pin_ready_many(s,&h,1,&tag,&one)==ASSET_OK);
    memcpy(output_bytes+1,&one,sizeof(one));
    CHECK(asset_unpin_many(s,unaligned_output,1)==ASSET_INVALID&&refs(s,h)==2&&s->pinned_slots==1);
    CHECK(asset_unpin_many(s,&one,1)==ASSET_OK&&refs(s,h)==1&&!s->pinned_slots);
    CHECK(asset_pin_ready_many(s,&h,1,nullptr,rows)==ASSET_INVALID);
    CHECK(asset_pin_ready_many(s,&rows[0].handle,1,&tag,rows)==ASSET_INVALID);
    CHECK(!memcmp(rows,before,sizeof(rows)));
    CHECK(asset_pin_ready_many(s,nullptr,0,nullptr,nullptr)==ASSET_OK&&asset_unpin_many(s,nullptr,0)==ASSET_OK);
    Foreign f{s,h,{h,&tag},ASSET_OK,ASSET_OK};pthread_t thread{};
    CHECK(!pthread_create(&thread,nullptr,foreign,&f)&&!pthread_join(thread,nullptr));
    CHECK(f.pin==ASSET_BUSY&&f.unpin==ASSET_BUSY&&f.result.value==&tag&&refs(s,h)==1);
    const AssetHandle handles[]{h,compatible,h};
    CHECK(asset_pin_ready_many(s,handles,3,&tag,rows)==ASSET_OK);
    CHECK(refs(s,h)==3&&refs(s,compatible)==2&&rows[0].value==rows[2].value&&s->pinned_slots==2);
    CHECK(*static_cast<const uint32_t *>(rows[0].value)==7&&*static_cast<const uint32_t *>(rows[1].value)==9);
    drain(s); // unrelated publication cannot change a leased value
    const uint32_t replacement=11;
    CHECK(asset_reload_memory(s,h,&replacement,sizeof(replacement))==ASSET_BUSY);
    CHECK(asset_release(s,h)==ASSET_OK&&asset_release(s,h)==ASSET_INVALID);
    CHECK(asset_release(s,compatible)==ASSET_OK);
    CHECK(asset_unpin(s,compatible)==ASSET_OK&&state.destroyed==1&&state.callback_checked&&s->pinned_slots==1);
    CHECK(asset_unpin_many(s,rows,3)==ASSET_STALE&&state.destroyed==2&&!s->pinned_slots);
    AssetInfo i{};CHECK(asset_info(s,h,&i)==ASSET_STALE);
    CHECK(asset_release(s,wrong)==ASSET_OK&&asset_release(s,pending)==ASSET_OK&&asset_release(s,failed)==ASSET_OK);
    CHECK(state.destroyed==4&&!asset_stats(s).entries&&!asset_stats(s).payload_bytes);
    state.live={};CHECK(asset_server_destroy(s)==ASSET_OK);
}
void benchmark(uint32_t count){
    State state{};auto *s=asset_server_create(config(count));CHECK(s);state.server=s;
    AssetTypeId type{};CHECK(asset_register(s,{decode,nullptr,destroy,&state,&tag},&type)==ASSET_OK);
    auto *handles=static_cast<AssetHandle *>(malloc(size_t(count)*sizeof(AssetHandle)));
    auto *rows=static_cast<AssetPinned *>(malloc(size_t(count)*sizeof(AssetPinned)));CHECK(handles&&rows);
    for(uint32_t i=0;i<count;++i){
        char key[64];snprintf(key,sizeof(key),"payload/%u",i);
        while(asset_stats(s).pending>=256){if(!asset_pump(s,256))usleep(20);}
        handles[i]=load(s,type,key,i);
    }
    drain(s);const auto stats=asset_stats(s);CHECK(stats.ready==count);
    for(uint32_t round=0;round<12;++round){
        const bool batch=round%2;const auto start=clock_ns();
        if(batch)CHECK(asset_pin_ready_many(s,handles,count,&tag,rows)==ASSET_OK);
        else for(uint32_t i=0;i<count;++i){
            AssetInfo info{};CHECK(asset_info(s,handles[i],&info)==ASSET_OK&&asset_type_matches(s,info.type,&tag));
            const void *value=nullptr;CHECK(asset_pin_ready(s,handles[i],info.type,&value)==ASSET_OK);
            rows[i]={handles[i],value};
        }
        const auto pinned=clock_ns();
        uint64_t digest=0;
        for(uint32_t i=0;i<count;++i){CHECK(refs(s,handles[i])==2);digest+=*static_cast<const uint32_t *>(rows[i].value);}
        CHECK(digest==uint64_t(count)*(count-1)/2);
        const auto release_start=clock_ns();
        if(batch)CHECK(asset_unpin_many(s,rows,count)==ASSET_OK);
        else for(uint32_t i=count;i;--i)CHECK(asset_unpin(s,rows[i-1].handle)==ASSET_OK);
        const auto released=clock_ns();
        CHECK(asset_stats(s).payload_bytes==stats.payload_bytes);
        printf("%u %s pin %.3f ms release %.3f ms digest %llu\n",count,batch?"batch":"single",
               double(pinned-start)/1e6,double(released-release_start)/1e6,static_cast<unsigned long long>(digest));
    }
    for(uint32_t i=0;i<count;++i)CHECK(refs(s,handles[i])==1&&asset_release(s,handles[i])==ASSET_OK);
    CHECK(state.destroyed==count&&!asset_stats(s).entries&&!asset_stats(s).payload_bytes);
    printf("rows %zu metadata %zu payload %zu final %zu\n",size_t(count)*sizeof(*rows),stats.metadata_bytes,stats.payload_bytes,asset_stats(s).payload_bytes);
    free(rows);free(handles);CHECK(asset_server_destroy(s)==ASSET_OK);
}
}
int main(int argc,char **argv){
    shutdown_lease();
    shutdown_pending();
    contract();
    if(argc==2&&strcmp(argv[1],"--bench")==0){benchmark(10000);benchmark(100000);}
    puts("Asset dependency batch: checked pinned teardown, terminal join, exact typed pins, rollback, duplicate counts, foreign and callback refusal.");
}
