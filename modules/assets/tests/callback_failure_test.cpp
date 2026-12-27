#include "veingine/assets/server.hpp"
#include "../src/internal.hpp"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

namespace {
using namespace veingine::assets;

void check(bool valid,const char *label) {
    if(!valid){fprintf(stderr,"Asset callback failure: %s\n",label);abort();}
}
uint64_t ns() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"monotonic clock");
    return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;
}
template<class Ready> void wait_until(Ready ready,const char *label) {
    const auto deadline=ns()+5000000000ull;
    while(!ready()&&ns()<deadline)usleep(100);
    check(ready(),label);
}
void drain(AssetServer *s) {
    wait_until([&](){asset_pump(s,8);return !asset_stats(s).pending;},"work drains after failure");
}
AssetInfo info(AssetServer *s,AssetHandle h) {
    AssetInfo i{};
    check(asset_info(s,h,&i)==ASSET_OK,"asset info");
    return i;
}
enum Input : uint8_t {
    normal, throw_decode, throw_finalize_before_output, throw_finalize_after_output,
    throw_destroy_on_replace, throw_destroy_on_release
};
struct Resident {Input value;int *external;};
struct Context {
    AssetServer *server{};
    pthread_t owner{};
    uint32_t live{},created{},destroyed{};
    uint32_t decode_entered{};
    bool gate{};
};

AssetError decode(const AssetInput &input,AssetArena *arena,void *opaque,void **out) {
    auto &c=*static_cast<Context *>(opaque);
    check(!pthread_equal(pthread_self(),c.owner),"decode worker owns no external resources");
    if(input.size!=1||input.bytes[0]>throw_destroy_on_release)return {ASSET_DECODE,0};
    auto *value=static_cast<Input *>(asset_allocate(arena,sizeof(Input),alignof(Input)));
    if(!value)return {asset_allocation_status(arena),0};
    *value=Input(input.bytes[0]);*out=value;
    __atomic_add_fetch(&c.decode_entered,1,__ATOMIC_RELEASE);
    while(__atomic_load_n(&c.gate,__ATOMIC_ACQUIRE))usleep(100);
    if(*value==throw_decode)throw 17;
    return {ASSET_OK,0};
}
void check_owner_callback(Context &c) {
    check(pthread_equal(pthread_self(),c.owner)&&!asset_server_can_mutate(c.server),
          "owner callback excludes mutations");
    check(asset_server_destroy(c.server)==ASSET_BUSY,"reentrant destroy refused");
    check(asset_pump(c.server,1)==0,"reentrant pump refused");
}
AssetError finalize(const void *in,AssetArena *arena,void *opaque,void **out) {
    auto &c=*static_cast<Context *>(opaque);
    check_owner_callback(c);
    auto *r=static_cast<Resident *>(asset_allocate(arena,sizeof(Resident),alignof(Resident)));
    if(!r)return {asset_allocation_status(arena),0};
    r->value=*static_cast<const Input *>(in);r->external=nullptr;
    if(r->value==throw_finalize_before_output)throw 18;
    r->external=static_cast<int *>(malloc(sizeof(int)));
    if(!r->external)return {ASSET_MEMORY,0};
    *r->external=int(r->value);++c.created;++c.live;*out=r;
    // Fully initialized arena object is cleanup-safe before the exception.
    if(r->value==throw_finalize_after_output)throw 19;
    return {ASSET_OK,0};
}
void destroy(void *value,void *opaque) {
    auto &c=*static_cast<Context *>(opaque);
    check_owner_callback(c);
    auto *r=static_cast<Resident *>(value);
    check(r->external&&*r->external==int(r->value)&&c.live,"exact external resource ownership");
    free(r->external);r->external=nullptr;--c.live;++c.destroyed;
    if(r->value==throw_finalize_after_output||r->value==throw_destroy_on_replace||
       r->value==throw_destroy_on_release)throw 20;
}
AssetConfig config(uint32_t max_assets=8) {
    return {nullptr,max_assets,1,max_assets>1?2u:1u,1,128,64,8192,4096};
}
AssetTypeId setup(Context &c,uint32_t max_assets=8) {
    c.owner=pthread_self();c.server=asset_server_create(config(max_assets));AssetTypeId t{};
    check(c.server&&asset_register(c.server,{decode,finalize,destroy,&c},&t)==ASSET_OK,"fixture setup");
    return t;
}
AssetHandle request(Context &c,AssetTypeId t,const char *key,Input input) {
    AssetHandle h{};
    check(asset_request_memory(c.server,t,key,0,&input,sizeof(input),&h)==ASSET_OK,"request accepted");
    return h;
}
void reload(Context &c,AssetHandle h,Input input) {
    check(asset_reload_memory(c.server,h,&input,sizeof(input))==ASSET_OK,"reload accepted");
    drain(c.server);
}
const Resident *get(Context &c,AssetHandle h,AssetTypeId t,Input expected) {
    const auto *r=static_cast<const Resident *>(asset_get(c.server,h,t));
    check(r&&r->value==expected&&r->external&&*r->external==int(expected),"ready native + external value");
    return r;
}
void expect_error(Context &c,AssetHandle h,AssetState state,uint64_t revision,AssetCallbackPhase phase) {
    const auto i=info(c.server,h);
    check(!i.pending&&i.state==state&&i.revision==revision&&
          i.error.status==ASSET_CALLBACK_EXCEPTION&&i.error.detail==phase,
          "exact callback phase and revision");
}
void lifecycle() {
    Context c{};const auto t=setup(c);
    // Worker throws after creating staging data. Only the key can remain
    // before pump decides the result; neither source nor arena is leaked.
    constexpr char key[]="decode-failure";
    const auto failed=request(c,t,key,throw_decode);
    wait_until([&](){return asset_stats(c.server).payload_bytes==sizeof(key);},"worker reclaims scratch before pump");
    check(asset_stats(c.server).pending==1,"one completion not consumed yet");
    drain(c.server);expect_error(c,failed,ASSET_FAILED,0,ASSET_CALLBACK_DECODE);
    check(!asset_get(c.server,failed,t)&&!c.live,"no failed publication");
    const auto other=request(c,t,"other",normal);
    drain(c.server);get(c,other,t,normal);
    // Same typed handle can recover from a failed first load.
    reload(c,failed,normal);const auto *old=get(c,failed,t,normal);
    const auto base=asset_stats(c.server);
    check(base.ready==2&&!base.failed&&base.failures==1&&c.live==2,"failed initial load recovers");
    reload(c,failed,throw_decode);expect_error(c,failed,ASSET_READY,1,ASSET_CALLBACK_DECODE);
    check(get(c,failed,t,normal)==old&&asset_stats(c.server).payload_bytes==base.payload_bytes,"failed decode keeps old revision");
    reload(c,failed,throw_finalize_before_output);expect_error(c,failed,ASSET_READY,1,ASSET_CALLBACK_FINALIZE);
    check(get(c,failed,t,normal)==old&&c.live==2&&asset_stats(c.server).payload_bytes==base.payload_bytes,"failed finalize before output");
    reload(c,failed,throw_finalize_after_output);expect_error(c,failed,ASSET_READY,1,ASSET_CALLBACK_FINALIZE);
    check(get(c,failed,t,normal)==old&&c.live==2&&asset_stats(c.server).payload_bytes==base.payload_bytes&&
          asset_stats(c.server).destroy_exceptions==1,"failed finalize cleanup attempted once; original phase retained");
    check(asset_server_can_mutate(c.server)&&!asset_stats(c.server).pending,"owner restored");
    reload(c,failed,throw_destroy_on_replace);
    check(info(c.server,failed).revision==2,"successful retry publishes");
    get(c,failed,t,throw_destroy_on_replace);
    reload(c,failed,throw_destroy_on_release);
    expect_error(c,failed,ASSET_READY,3,ASSET_CALLBACK_DESTROY);
    get(c,failed,t,throw_destroy_on_release);
    check(asset_stats(c.server).destroy_exceptions==2&&asset_stats(c.server).failures==4&&c.live==2,
          "old cleanup failure reported without rolling back published value");
    check(asset_release(c.server,failed)==ASSET_OK&&!asset_get(c.server,failed,t),"final release committed even when cleanup throws");
    check(asset_release(c.server,failed)==ASSET_STALE,"never retry consumed destructor");
    check(asset_stats(c.server).destroy_exceptions==3&&asset_server_can_mutate(c.server)&&c.live==1,
          "release reports cleanup counter and permits further mutation");
    const auto shutdown_bad=request(c,t,"shutdown",throw_destroy_on_release);
    drain(c.server);get(c,shutdown_bad,t,throw_destroy_on_release);get(c,other,t,normal);
    const auto shutdown_next=request(c,t,"shutdown-next",normal);
    drain(c.server);get(c,shutdown_next,t,normal);
    check(c.live==3&&asset_server_destroy(c.server)==ASSET_CALLBACK_EXCEPTION,
          "teardown reports exception but destroys server");
    check(!c.live&&c.created==c.destroyed,"all external resources released once including later shutdown entries");
}
void fresh_finalize_failure() {
    Context c{};const auto t=setup(c);
    const auto before=request(c,t,"before",throw_finalize_before_output);
    const auto after=request(c,t,"after",throw_finalize_after_output);
    drain(c.server);
    expect_error(c,before,ASSET_FAILED,0,ASSET_CALLBACK_FINALIZE);
    expect_error(c,after,ASSET_FAILED,0,ASSET_CALLBACK_FINALIZE);
    const auto failed=asset_stats(c.server);
    check(!failed.ready&&failed.failed==2&&failed.failures==2&&failed.destroy_exceptions==1&&
          failed.payload_bytes==sizeof("before")+sizeof("after")&&!c.live&&c.created==c.destroyed,
          "failed initial finalization retains only keys");
    reload(c,after,normal);
    get(c,after,t,normal);
    check(info(c.server,after).revision==1&&asset_stats(c.server).failed==1,"failed finalize can be retried");
    check(asset_release(c.server,before)==ASSET_OK&&asset_release(c.server,after)==ASSET_OK&&
          !asset_stats(c.server).payload_bytes&&!c.live,"initial finalize failure reclamation");
    check(asset_server_destroy(c.server)==ASSET_OK,"prior cleanup exception not a new teardown failure");
}
void *open_gate(void *opaque) {
    auto &c=*static_cast<Context *>(opaque);
    // Foreign-thread mutation is not permitted even while the owner waits.
    check(asset_server_destroy(c.server)==ASSET_BUSY,"foreign destroy refused");
    // Test-only observation of the actual mutex-protected shutdown state:
    // release the callback only after the owner has stopped accepting jobs.
    wait_until([&](){
        pthread_mutex_lock(&c.server->mutex);
        const bool stopping=c.server->stopping;
        pthread_mutex_unlock(&c.server->mutex);
        return stopping;
    },"owner entered shutdown before decoder returns");
    __atomic_store_n(&c.gate,false,__ATOMIC_RELEASE);
    return nullptr;
}
void shutdown_running_decode() {
    Context c{};const auto t=setup(c,1);
    __atomic_store_n(&c.gate,true,__ATOMIC_RELEASE);
    request(c,t,"shutdown-running",throw_decode);
    wait_until([&](){return __atomic_load_n(&c.decode_entered,__ATOMIC_ACQUIRE)==1;},"decode entered before shutdown");
    pthread_t opener{};
    check(pthread_create(&opener,nullptr,open_gate,&c)==0,"gate release thread");
    // Worker may still be unwinding its decode when join begins. Shutdown
    // must join it and discard staging instead of terminating the process.
    check(asset_server_destroy(c.server)==ASSET_OK,"teardown joins throwing worker");
    check(pthread_join(opener,nullptr)==0&&!c.live&&!c.created&&!c.destroyed,"no owner finalizer on shutdown");
}
void cancelled_decode() {
    Context c{};const auto t=setup(c,1);
    __atomic_store_n(&c.gate,true,__ATOMIC_RELEASE);
    const auto pending=request(c,t,"cancel",throw_decode);
    wait_until([&](){return __atomic_load_n(&c.decode_entered,__ATOMIC_ACQUIRE)==1;},"decode entered before cancellation");
    check(asset_release(c.server,pending)==ASSET_OK&&!asset_get(c.server,pending,t),"cancel running throwing decoder");
    __atomic_store_n(&c.gate,false,__ATOMIC_RELEASE);
    drain(c.server);
    const auto cleared=asset_stats(c.server);
    check(!cleared.entries&&!cleared.pending&&!cleared.payload_bytes&&!cleared.publications&&!cleared.failures,
          "cancelled exception cannot publish or retain bytes");
    const auto next=request(c,t,"next",normal);
    drain(c.server);get(c,next,t,normal);
    check(next.slot==pending.slot&&next.generation!=pending.generation,"reclaimed slot generation");
    check(asset_release(c.server,next)==ASSET_OK&&!asset_stats(c.server).payload_bytes,"normal release after cancellation");
    check(asset_server_destroy(c.server)==ASSET_OK&&!c.live&&c.created==c.destroyed,"clean teardown after cancellation");
}
}
int main() {
    lifecycle();fresh_finalize_failure();cancelled_decode();shutdown_running_decode();
    puts("Asset callbacks: contained exceptions, exact phase, old revision, cancellation and one-time cleanup PASS");
}
