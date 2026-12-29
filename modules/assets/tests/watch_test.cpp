#include "veingine/assets/server.hpp"
#include "veingine/assets/watch.hpp"
#include "veingine/assets/read_pass.hpp"
#include "veingine/assets/pack.hpp"
#include "../src/internal.hpp"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace {
using namespace veingine::assets;
namespace th=veingine::threading;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"asset watch:%d: %s\n",__LINE__,#x);exit(1);}}while(0)
struct State {uint64_t decodes;uint32_t finalizes,destroys;AssetServer *server;AssetHandle live;bool throw_destroy;};
void increment(uint64_t &n){auto v=th::atomic_load_relaxed(n);while(!th::atomic_compare_exchange_relaxed(n,v,v+1)){};}
uint64_t ndec(State &s){return th::atomic_load_relaxed(s.decodes);}
#if defined(__linux__)
uint64_t native_reads{};
#endif
AssetError decode(const AssetInput &in,AssetArena *a,void *user,void **out){
    auto &s=*static_cast<State*>(user);increment(s.decodes);
    uint32_t x{};if(in.size!=sizeof(x))return {ASSET_DECODE,13};memcpy(&x,in.bytes,sizeof(x));
    if(!x)return {ASSET_DECODE,14};
    auto *v=static_cast<uint32_t*>(asset_allocate(a,sizeof(x),alignof(uint32_t)));
    if(!v)return {asset_allocation_status(a),0};
    *v=x;*out=v;return {ASSET_OK,0};
}
AssetError finalize(const void *in,AssetArena *a,void *user,void **out){
    auto &s=*static_cast<State*>(user);++s.finalizes;
    if(s.live.owner)CHECK(asset_watch(s.server,s.live)==ASSET_BUSY&&asset_unwatch(s.server,s.live)==ASSET_BUSY&&asset_watch_poll(s.server,9)==0);
    const auto x=*static_cast<const uint32_t*>(in);
    if(x==99)return {ASSET_FINALIZE,17};
    auto *v=static_cast<uint32_t*>(asset_allocate(a,sizeof(x),alignof(uint32_t)));
    if(!v)return {asset_allocation_status(a),0};
    *v=x;*out=v;return {ASSET_OK,42};
}
void destroy(void *,void *user){auto &s=*static_cast<State*>(user);++s.destroys;if(s.throw_destroy)throw 1;}
uint64_t ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;}
void drain(AssetServer *s){const auto end=ns()+UINT64_C(5000000000);while(asset_stats(s).pending&&ns()<end)if(!asset_pump(s,8))usleep(50);CHECK(!asset_stats(s).pending);}
AssetInfo info(AssetServer *s,AssetHandle h){AssetInfo a{};CHECK(asset_info(s,h,&a)==ASSET_OK);return a;}
const uint32_t *exact(AssetServer *s,AssetHandle h,AssetTypeId t,uint32_t value,uint64_t rev){const auto *v=static_cast<const uint32_t*>(asset_get(s,h,t));CHECK(v&&*v==value&&info(s,h).revision==rev);return v;}
void file(const char *path,uint32_t n){FILE *f=fopen(path,"wb");CHECK(f&&fwrite(&n,sizeof(n),1,f)==1&&!fclose(f));}
void replace(const char *path,const char *tmp,uint32_t n){struct stat before{};CHECK(!stat(path,&before));file(tmp,n);
#if defined(__APPLE__)
    const timespec times[]{before.st_atimespec,before.st_mtimespec};
#else
    const timespec times[]{before.st_atim,before.st_mtim};
#endif
    CHECK(!utimensat(AT_FDCWD,tmp,times,0)&&!rename(tmp,path));}
AssetConfig config(const char *root,uint32_t watches){AssetConfig c{root,8,2,2,2,128,64,65536,128};c.max_watches=watches;return c;}
AssetHandle req(AssetServer *s,AssetTypeId t,const char *key){AssetHandle h{};CHECK(asset_request(s,t,key,0,&h)==ASSET_OK);return h;}
void poll(AssetServer *s,uint32_t checks,uint32_t expected){CHECK(asset_watch_poll(s,checks)==expected);drain(s);}
struct Foreign{AssetServer *s;AssetHandle h;AssetStatus on,off;uint32_t poll;};
void *foreign(void *p){auto &f=*static_cast<Foreign*>(p);f.on=asset_watch(f.s,f.h);f.off=asset_unwatch(f.s,f.h);f.poll=asset_watch_poll(f.s,10);return nullptr;}
void contract(const char *root,const char *a_path,const char *b_path,const char *c_path,const char *tmp){
    file(a_path,10);file(b_path,20);file(c_path,30);
    State state{};auto *s=asset_server_create(config(root,2));CHECK(s);state.server=s;
    AssetTypeId t{};CHECK(asset_register(s,{decode,finalize,destroy,&state},&t)==ASSET_OK);
    auto a=req(s,t,"a");auto b=req(s,t,"b");state.live=a;
    CHECK(asset_watch(s,a)==ASSET_OK&&asset_watch(s,a)==ASSET_OK&&asset_watch(s,b)==ASSET_OK&&asset_watch_stats(s).watched==2);
    drain(s);auto *a10=exact(s,a,t,10,1);auto *b20=exact(s,b,t,20,1);auto first=asset_stats(s);
    CHECK(ndec(state)==2&&state.finalizes==2&&state.destroys==0&&info(s,a).error.detail==42);
#if defined(__linux__)
    const uint64_t reads_before=th::atomic_load_relaxed(native_reads);
    CHECK(reads_before>=2);
#endif
    CHECK(asset_watch_poll(s,0)==0&&asset_watch_poll(s,1)==1&&asset_watch_poll(s,1)==1&&asset_watch_poll(s,9)==0);
    CHECK(info(s,a).pending&&info(s,b).pending);drain(s);
    auto same=asset_stats(s);CHECK(ndec(state)==2&&state.finalizes==2&&state.destroys==0&&same.publications==first.publications&&same.payload_bytes==first.payload_bytes&&same.payload_peak==first.payload_peak&&asset_watch_stats(s).unchanged==2);
    CHECK(exact(s,a,t,10,1)==a10&&exact(s,b,t,20,1)==b20&&info(s,a).error.detail==42);
#if defined(__linux__)
    CHECK(th::atomic_load_relaxed(native_reads)==reads_before);
#endif
    Foreign f{s,a,ASSET_OK,ASSET_OK,99};pthread_t thread{};CHECK(!pthread_create(&thread,nullptr,foreign,&f)&&!pthread_join(thread,nullptr));CHECK(f.on==ASSET_BUSY&&f.off==ASSET_BUSY&&!f.poll);
    // Same-size atomic replacement with restored mtime still changes identity.
    replace(a_path,tmp,11);const void *lease{};CHECK(asset_pin_ready(s,a,t,&lease)==ASSET_OK&&lease==a10);
    poll(s,2,1);CHECK(exact(s,a,t,10,1)==a10&&ndec(state)==2&&asset_reload(s,a)==ASSET_BUSY);
    CHECK(asset_unpin(s,a)==ASSET_OK);poll(s,2,2);exact(s,a,t,11,2);CHECK(ndec(state)==3&&state.destroys==1);
    // Failed decode and failed finalize leave the old value and baseline.
    const auto *a11=exact(s,a,t,11,2);file(a_path,0);poll(s,2,2);CHECK(info(s,a).error.status==ASSET_DECODE&&info(s,a).error.detail==14&&exact(s,a,t,11,2)==a11);
    poll(s,2,2);CHECK(ndec(state)==5&&info(s,a).error.status==ASSET_DECODE);
    file(a_path,99);poll(s,2,2);CHECK(info(s,a).error.status==ASSET_FINALIZE&&exact(s,a,t,11,2)==a11);
    CHECK(!unlink(a_path));poll(s,2,2);CHECK(info(s,a).error.status==ASSET_IO&&exact(s,a,t,11,2)==a11);
    file(a_path,12);poll(s,2,2);exact(s,a,t,12,3);CHECK(info(s,a).error.status==ASSET_OK&&ndec(state)==7);
    // Explicit reload is forceful and refreshes the comparison baseline.
    CHECK(asset_reload(s,a)==ASSET_OK);drain(s);exact(s,a,t,12,4);const auto before=ndec(state);poll(s,2,2);CHECK(ndec(state)==before);
    auto c=req(s,t,"c");CHECK(asset_watch(s,c)==ASSET_LIMIT);drain(s);exact(s,c,t,30,1);
    CHECK(asset_unwatch(s,b)==ASSET_OK&&asset_unwatch(s,b)==ASSET_OK&&asset_watch(s,c)==ASSET_OK);
    // A watch attached after publication cannot assume current metadata belongs to old payload.
    file(c_path,31);poll(s,2,2);exact(s,c,t,31,2);CHECK(asset_watch_stats(s).watched==2);
    // Keep an admitted conditional job valid even if the watch set changes.
    CHECK(asset_watch_poll(s,2)==2&&asset_unwatch(s,c)==ASSET_OK&&asset_watch(s,c)==ASSET_OK);drain(s);exact(s,c,t,31,2);
    CHECK(asset_watch_poll(s,2)==2&&asset_release(s,c)==ASSET_OK&&asset_watch(s,c)==ASSET_STALE&&asset_watch_stats(s).watched==1);
    auto revived=req(s,t,"c");CHECK(revived.slot==c.slot&&revived.generation!=c.generation&&asset_watch(s,revived)==ASSET_OK);drain(s);exact(s,revived,t,31,2);
    CHECK(asset_release(s,revived)==ASSET_OK&&asset_watch_stats(s).watched==1);
    CHECK(asset_release(s,b)==ASSET_OK);
    // Failed initial disk loads can be watched and recover on subsequent host checks.
    CHECK(!unlink(b_path));auto missing=req(s,t,"b");CHECK(asset_watch(s,missing)==ASSET_OK);drain(s);CHECK(info(s,missing).state==ASSET_FAILED);file(b_path,21);poll(s,2,2);exact(s,missing,t,21,1);
    CHECK(asset_release(s,missing)==ASSET_OK);
    AssetHandle mem{};uint32_t val=77;CHECK(asset_request_memory(s,t,"a",0,&val,sizeof(val),&mem)==ASSET_OK&&asset_watch(s,mem)==ASSET_INVALID);drain(s);CHECK(asset_release(s,mem)==ASSET_OK);
    // Shutdown neither publishes nor schedules more work; live values remain usable.
    CHECK(asset_watch_poll(s,1)==1&&asset_server_quiesce(s)==ASSET_OK&&asset_watch_poll(s,9)==0);
    CHECK(info(s,a).state==ASSET_READY&&info(s,a).error.status==ASSET_CANCELLED&&asset_watch(s,a)==ASSET_BUSY);
    CHECK(asset_unwatch(s,a)==ASSET_OK&&asset_release(s,a)==ASSET_OK&&asset_watch_stats(s).watched==0&&!asset_stats(s).payload_bytes&&!asset_stats(s).entries&&asset_server_destroy(s)==ASSET_OK);
    puts("Watch: actual disk, unchanged/changed/retry, exact native identity, late admission, foreign/callback, pinned/queue/revive/quiesce PASS");
}
// Real resource variants exercise the dense index under nonsequential
// enrollment, collision chains, swap-removal and exact slot reuse. The
// oracle uses a separate Boolean set, not the tested hash mapping.
void cleanup_exception(const char *root,const char *path){
    State state{};auto *s=asset_server_create(config(root,1));CHECK(s);state.server=s;
    const char tag{};AssetTypeId type{};CHECK(asset_register(s,{decode,finalize,destroy,&state,&tag},&type)==ASSET_OK);
    file(path,41);auto h=req(s,type,"a");CHECK(asset_watch(s,h)==ASSET_OK);drain(s);
    uint64_t revision{};CHECK(asset_get_settled(s,h,type,&tag,&revision)==exact(s,h,type,41,1)&&revision==1);
    state.throw_destroy=true;file(path,42);poll(s,1,1);
    const auto *v=exact(s,h,type,42,2);
    CHECK(info(s,h).error.status==ASSET_CALLBACK_EXCEPTION&&info(s,h).error.detail==ASSET_CALLBACK_DESTROY&&state.destroys==1&&asset_stats(s).destroy_exceptions==1);
    revision=77;CHECK(!asset_get_settled(s,h,type,&tag,&revision)&&revision==77);
    CHECK(asset_get_ready(s,h,type,&tag,&revision)==v&&revision==2);
    const auto decodes=ndec(state);poll(s,1,1);
    CHECK(ndec(state)==decodes&&exact(s,h,type,42,2)==v&&state.destroys==1&&info(s,h).error.detail==ASSET_CALLBACK_DESTROY);
    state.throw_destroy=false;CHECK(asset_release(s,h)==ASSET_OK&&asset_server_destroy(s)==ASSET_OK&&state.destroys==2);
    puts("Watch: successful publication with destroy-callback diagnostic does not retry destructor or decode unchanged data PASS");
}
void index_stress(const char *root){
    constexpr uint32_t count=4096,queue=64;
    auto cfg=config(root,count);cfg.max_assets=count;cfg.max_pending=queue;
    cfg.max_payload_bytes=size_t(count+queue)*(cfg.arena_block_bytes+cfg.max_source_bytes);
    auto *s=asset_server_create(cfg);CHECK(s);State state{};AssetTypeId t{};
    CHECK(asset_register(s,{decode,nullptr,nullptr,&state},&t)==ASSET_OK);
    auto *handles=static_cast<AssetHandle*>(calloc(count,sizeof(AssetHandle)));
    auto *present=static_cast<bool*>(calloc(count,sizeof(bool)));CHECK(handles&&present);
    for(uint32_t i=0;i<count;++i){CHECK(asset_request(s,t,"a",i,&handles[i])==ASSET_OK);if((i+1)%queue==0)drain(s);}
    auto verify=[&](uint32_t expected){
        const auto &w=*s->watch;CHECK(w.count==expected&&asset_watch_stats(s).watched==expected);
        uint32_t seen=0;bool mapped[count]{};
        for(uint32_t i=0;i<w.capacity;++i){const auto row=w.index[i];if(!row)continue;CHECK(row<=w.count&&!mapped[row-1]);mapped[row-1]=true;const auto slot=w.rows[row-1].slot;CHECK(slot<count&&present[slot]);++seen;}
        CHECK(seen==expected);
        for(uint32_t i=0;i<w.count;++i){const auto slot=w.rows[i].slot;CHECK(slot<count&&present[slot]);present[slot]=false;}
        for(uint32_t i=0;i<count;++i)CHECK(!present[i]);
        for(uint32_t i=0;i<w.count;++i)present[w.rows[i].slot]=true;
    };
    uint32_t expected=0,random=1;
    for(uint32_t i=0;i<count;++i){const uint32_t slot=(i*7919)&(count-1);CHECK(asset_watch(s,handles[slot])==ASSET_OK);present[slot]=true;++expected;}
    verify(expected);
    for(uint32_t i=0;i<65536;++i){random=random*1664525u+1013904223u;const uint32_t slot=(random>>12)&(count-1);
        if(present[slot]){CHECK(asset_unwatch(s,handles[slot])==ASSET_OK);present[slot]=false;--expected;}
        else{CHECK(asset_watch(s,handles[slot])==ASSET_OK);present[slot]=true;++expected;}
        if(i%512==0)verify(expected);
    }
    verify(expected);
    // All watches were attached after publication; first pass captures real
    // baselines. Subsequent full pass must not decode or publish again.
    const auto decoded=ndec(state);for(uint32_t i=0;i<expected;i+=queue){const auto n=expected-i<queue?expected-i:queue;poll(s,n,n);}
    CHECK(ndec(state)==decoded+expected);const auto unchanged=ndec(state);
    for(uint32_t i=0;i<expected;i+=queue){const auto n=expected-i<queue?expected-i:queue;poll(s,n,n);}
    CHECK(ndec(state)==unchanged&&asset_watch_stats(s).unchanged==expected);
    for(uint32_t i=0;i<count;++i){const uint32_t slot=(i*3253)&(count-1);CHECK(asset_release(s,handles[slot])==ASSET_OK);}
    CHECK(!asset_watch_stats(s).watched&&!asset_stats(s).entries&&!asset_stats(s).payload_bytes&&asset_server_destroy(s)==ASSET_OK);
    free(present);free(handles);printf("Watch index: %u actual variants, 65536 mixed operations, %u full checks and release PASS\n",count,expected);
}
void packed(const char *root){
    char archive[128];CHECK(snprintf(archive,sizeof(archive),"%s/test.vngpck",root)>0);
    const char *keys[]{"a"};const PackLimits limits{8,64,128,64,65536};
    CHECK(asset_pack_write(root,archive,keys,1,limits).status==ASSET_OK);
    auto cfg=config(nullptr,2);AssetError error{};
    CHECK(!asset_server_create_packed(cfg,archive,limits,&error)&&error.status==ASSET_INVALID);
    cfg.max_watches=0;auto *s=asset_server_create_packed(cfg,archive,limits,&error);CHECK(s&&error.status==ASSET_OK);
    State state{};AssetTypeId t{};CHECK(asset_register(s,{decode,nullptr,nullptr,&state},&t)==ASSET_OK);
    auto h=req(s,t,"a");drain(s);CHECK(asset_watch(s,h)==ASSET_INVALID&&asset_unwatch(s,h)==ASSET_INVALID&&asset_watch_poll(s,10)==0);
    CHECK(asset_release(s,h)==ASSET_OK&&asset_server_destroy(s)==ASSET_OK&&!unlink(archive));
}
void memory(const char *root,const char *a_path){
    auto cfg=config(root,0);cfg.max_assets=100000;cfg.max_pending=16;cfg.worker_count=1;
    auto *plain=asset_server_create(cfg);CHECK(plain);const auto base=asset_stats(plain).metadata_bytes;
    AssetTypeId t{};State state{};CHECK(asset_register(plain,{decode,nullptr,nullptr,&state},&t)==ASSET_OK);auto h=req(plain,t,"a");CHECK(asset_watch(plain,h)==ASSET_INVALID&&asset_watch_poll(plain,99)==0);drain(plain);CHECK(asset_release(plain,h)==ASSET_OK&&asset_server_destroy(plain)==ASSET_OK);
    cfg.max_watches=8;auto *watched=asset_server_create(cfg);CHECK(watched);
    const auto extra=asset_stats(watched).metadata_bytes-base;
    CHECK(extra==sizeof(detail::WatchState)+size_t(detail::index_capacity(cfg.max_watches))*sizeof(uint32_t)+size_t(cfg.max_watches)*sizeof(detail::WatchRecord)+size_t(cfg.max_pending)*sizeof(detail::WatchWork));
    CHECK(asset_server_destroy(watched)==ASSET_OK);cfg.root=nullptr;CHECK(!asset_server_create(cfg));cfg.root=root;cfg.max_watches=cfg.max_assets+1;CHECK(!asset_server_create(cfg));
    printf("Watch storage: 100k slots, disabled metadata=%zu; opt-in 8 watches/16 jobs adds %zuB (slot=%zu metadata=%zu work=%zu)\n",base,extra,sizeof(Slot),sizeof(Metadata),sizeof(Work));
    CHECK(!unlink(a_path));
}
}
#if defined(__linux__)
// Only the test target wraps native file reads; prove unchanged checks do
// not read source bytes rather than merely skipping the decode callback.
extern "C" ssize_t __real_read(int,void *,size_t);
extern "C" ssize_t __wrap_read(int fd,void *out,size_t bytes){
    increment(native_reads);return __real_read(fd,out,bytes);
}
#endif
int main(){char root[]="/tmp/veingine-watch-XXXXXX";CHECK(mkdtemp(root));char a[128],b[128],c[128],tmp[128];CHECK(snprintf(a,sizeof(a),"%s/a",root)>0&&snprintf(b,sizeof(b),"%s/b",root)>0&&snprintf(c,sizeof(c),"%s/c",root)>0&&snprintf(tmp,sizeof(tmp),"%s/tmp",root)>0);contract(root,a,b,c,tmp);cleanup_exception(root,a);index_stress(root);packed(root);memory(root,a);CHECK(!unlink(b)&&!unlink(c)&&!rmdir(root));}
