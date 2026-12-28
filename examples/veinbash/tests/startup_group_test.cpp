#include "client/assets/startup.hpp"
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

namespace {
namespace a=veingine::assets;
namespace v=veingine::examples::veinbash;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"startup group:%d %s\n",__LINE__,#x);exit(1);} } while(0)
enum Fixture : uint8_t { decode_failure=90,decode_exception,finalize_exception,slow };
struct Context {pthread_t owner;uint32_t decoded,entered,finalized,destroyed;bool gate;};
struct Value {uint64_t number;uint8_t kind;};
uint64_t ns(){timespec ts{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&ts));return uint64_t(ts.tv_sec)*1000000000+uint64_t(ts.tv_nsec);}
a::AssetError decode(const a::AssetInput &input,a::AssetArena *arena,void *opaque,void **out){
    auto &ctx=*static_cast<Context*>(opaque);__atomic_add_fetch(&ctx.decoded,1,__ATOMIC_RELAXED);
    if(input.size!=1)return {a::ASSET_DECODE,1};
    if(input.bytes[0]==decode_failure)return {a::ASSET_DECODE,2};
    if(input.bytes[0]==decode_exception)throw 1;
    if(input.bytes[0]==slow)usleep(60000);
    if(ctx.gate){
        __atomic_add_fetch(&ctx.entered,1,__ATOMIC_ACQ_REL);
        const auto end=ns()+UINT64_C(1000000000);
        while(__atomic_load_n(&ctx.entered,__ATOMIC_ACQUIRE)<2&&ns()<end)usleep(50);
        if(__atomic_load_n(&ctx.entered,__ATOMIC_ACQUIRE)<2)return {a::ASSET_DECODE,3};
    }
    auto *p=static_cast<Value*>(a::asset_allocate(arena,sizeof(Value),alignof(Value)));
    if(!p)return {a::asset_allocation_status(arena),0};
    *p={input.bytes[0]+input.variant,input.bytes[0]};*out=p;return {a::ASSET_OK,0};
}
a::AssetError finalize(const void *in,a::AssetArena *arena,void *opaque,void **out){
    auto &ctx=*static_cast<Context*>(opaque);CHECK(pthread_equal(ctx.owner,pthread_self()));++ctx.finalized;
    const auto &v=*static_cast<const Value*>(in);
    auto *p=static_cast<Value*>(a::asset_allocate(arena,sizeof(Value),alignof(Value)));
    if(!p)return {a::asset_allocation_status(arena),0};
    *p={v.number*2,v.kind};*out=p;
    if(v.kind==finalize_exception)throw 2;
    return {a::ASSET_OK,0};
}
void destroy(void *,void *opaque){auto &ctx=*static_cast<Context*>(opaque);CHECK(pthread_equal(ctx.owner,pthread_self()));++ctx.destroyed;}
void file(const char *root,const char *name,uint8_t byte){
    char path[512];const int n=snprintf(path,sizeof(path),"%s/%s",root,name);CHECK(n>0&&size_t(n)<sizeof(path));
    FILE *f=fopen(path,"wb");CHECK(f&&fwrite(&byte,1,1,f)==1&&fclose(f)==0);
}
bool equal(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
void empty(const v::StartupAssetRequest *rows,uint32_t count){
    for(uint32_t i=0;i<count;++i)CHECK(!rows[i].handle.owner&&!rows[i].handle.slot&&!rows[i].handle.generation);
}
uint64_t get(a::AssetServer *s,a::AssetHandle h,a::AssetTypeId type){const auto *p=static_cast<const Value*>(a::asset_get(s,h,type));CHECK(p);return p->number;}
a::AssetServer *server(const char *root,Context &ctx,uint32_t entries,uint32_t pending,uint32_t workers,a::AssetTypeId *type){
    ctx.owner=pthread_self();auto *s=a::asset_server_create({root,entries,2,pending,workers,128,64,65536,256});
    CHECK(s&&a::asset_pending_capacity(s)==pending&&a::asset_worker_count(s)==workers&&a::asset_register(s,{decode,finalize,destroy,&ctx,nullptr},type)==a::ASSET_OK);
    return s;
}
void release(a::AssetServer *s,v::StartupAssetRequest *rows,uint32_t count){
    for(uint32_t i=0;i<count;++i)if(rows[i].handle.generation){CHECK(a::asset_release(s,rows[i].handle)==a::ASSET_OK);rows[i].handle={};}
}
struct WrongOwner {a::AssetServer *s;v::StartupAssetRequest *row;bool result;};
void *foreign(void *p){auto &f=*static_cast<WrongOwner*>(p);f.result=v::request_ready_group(f.s,f.row,1);return nullptr;}
void group_success(const char *root){
    Context ctx{};ctx.gate=true;a::AssetTypeId type{};auto *s=server(root,ctx,32,2,2,&type);
    // Both workers have to enter decode before either may complete. This
    // fails for serial request/wait, while owner finalizes each actual result.
    v::StartupAssetRequest rows[]{{type,"first"},{type,"second"}};
    CHECK(v::request_ready_group(s,rows,2)&&__atomic_load_n(&ctx.entered,__ATOMIC_ACQUIRE)==2&&ctx.finalized==2);
    CHECK(get(s,rows[0].handle,type)==8&&get(s,rows[1].handle,type)==14);
    ctx.gate=false;
    a::AssetTypeId other{};CHECK(a::asset_register(s,{decode,finalize,destroy,&ctx,nullptr},&other)==a::ASSET_OK);
    v::StartupAssetRequest more[]{{type,"./first"},{type,nullptr},{type,"first"},{type,"second",2},{other,"first"},{type,"second",2}};
    CHECK(v::request_ready_group(s,more,6));
    CHECK(equal(rows[0].handle,more[0].handle)&&equal(more[0].handle,more[2].handle)&&!more[1].handle.generation);
    CHECK(equal(more[3].handle,more[5].handle)&&!equal(more[0].handle,more[4].handle));
    CHECK(get(s,more[3].handle,type)==18&&get(s,more[4].handle,other)==8);
    a::AssetInfo info{};CHECK(a::asset_info(s,rows[0].handle,&info)==a::ASSET_OK&&info.references==3);
    const auto before=a::asset_stats(s);v::StartupAssetRequest bad[]{{type,"first"},{type,""}};
    CHECK(!v::request_ready_group(s,bad,2)&&a::asset_stats(s).requests==before.requests);empty(bad,2);
    CHECK(!v::request_ready_group(s,more,6)&&a::asset_stats(s).requests==before.requests);
    v::StartupAssetRequest foreign_row{type,"second",8};WrongOwner f{s,&foreign_row,true};pthread_t thread{};
    CHECK(!pthread_create(&thread,nullptr,foreign,&f)&&!pthread_join(thread,nullptr)&&!f.result);
    CHECK(a::asset_stats(s).requests==before.requests);empty(&foreign_row,1);
    CHECK(v::request_ready_group(s,nullptr,0)&&a::asset_pending_capacity(nullptr)==0&&a::asset_worker_count(nullptr)==0);
    release(s,more,6);release(s,rows,2);
    CHECK(!a::asset_stats(s).entries&&!a::asset_stats(s).payload_bytes&&ctx.destroyed==4);
    // Explicit smaller and oversized admission windows are safely clamped
    // without replacing the native queue's capacity/worker configuration.
    v::StartupAssetRequest limited[]{{type,"first",7},{type,"second",7},{type,"first",8}};
    CHECK(v::request_ready_group(s,limited,3,v::startup_timeout_ms,1));release(s,limited,3);
    CHECK(v::request_ready_group(s,limited,3,v::startup_timeout_ms,UINT32_MAX));release(s,limited,3);
    CHECK(!a::asset_stats(s).entries&&!a::asset_stats(s).payload_bytes&&ctx.destroyed==10);
    CHECK(a::asset_server_destroy(s)==a::ASSET_OK);
}
void group_failures(const char *root){
    Context ctx{};a::AssetTypeId type{};auto *s=server(root,ctx,32,3,2,&type);
    a::AssetHandle held{};CHECK(v::request_ready(s,type,"first",&held));const auto before=a::asset_stats(s);
    const char *faults[]{"bad","throw","finalize","not-found"};
    for(const char *fault:faults)for(uint32_t index=0;index<7;++index){
        v::StartupAssetRequest rows[7]{};
        for(uint32_t i=0;i<7;++i)rows[i]={type,i==index?fault:"first",i,{}};
        CHECK(!v::request_ready_group(s,rows,7));empty(rows,7);
        const auto now=a::asset_stats(s);CHECK(now.entries==before.entries&&now.payload_bytes==before.payload_bytes&&!now.pending);
        a::AssetInfo info{};CHECK(a::asset_info(s,held,&info)==a::ASSET_OK&&info.references==1&&get(s,held,type)==8);
    }
    // A group cannot consume an unrelated pending operation.
    a::AssetHandle pending{};CHECK(a::asset_request(s,type,"second",0,&pending)==a::ASSET_OK);
    v::StartupAssetRequest row{type,"first",9};const auto pending_before=a::asset_stats(s);
    CHECK(!v::request_ready_group(s,&row,1)&&a::asset_stats(s).requests==pending_before.requests&&a::asset_stats(s).pending==1);
    CHECK(v::asset_ready(s,pending)&&a::asset_release(s,pending)==a::ASSET_OK);
    CHECK(a::asset_release(s,held)==a::ASSET_OK&&!a::asset_stats(s).payload_bytes&&a::asset_server_destroy(s)==a::ASSET_OK);
}
void group_limits(const char *root){
    Context ctx{};a::AssetTypeId type{};auto *s=server(root,ctx,4,2,1,&type);
    a::AssetHandle held{};CHECK(v::request_ready(s,type,"first",&held));const auto before=a::asset_stats(s);
    v::StartupAssetRequest rows[]{{type,"second",1},{type,"second",2},{type,"second",3},{type,"second",4},{type,"second",5}};
    CHECK(!v::request_ready_group(s,rows,5));empty(rows,5);
    CHECK(a::asset_stats(s).requests==before.requests+4&&a::asset_stats(s).entries==1&&!a::asset_stats(s).pending);
    CHECK(a::asset_release(s,held)==a::ASSET_OK&&!a::asset_stats(s).payload_bytes&&a::asset_server_destroy(s)==a::ASSET_OK);
    // Same helper naturally works with the actual one-slot native queue.
    ctx={};s=server(root,ctx,4,1,1,&type);
    v::StartupAssetRequest single[]{{type,"first"},{type,"second"},{type,"first",1}};
    CHECK(v::request_ready_group(s,single,3)&&get(s,single[2].handle,type)==10);
    release(s,single,3);CHECK(a::asset_server_destroy(s)==a::ASSET_OK);
    // Native payload budget exhaustion, not just resident-slot capacity.
    // The total resident set cannot fit; whichever stage declines a job,
    // a failed group must restore the retained preexisting resource.
    ctx={};ctx.owner=pthread_self();s=a::asset_server_create({root,32,1,3,2,128,64,256,256});
    CHECK(s&&a::asset_register(s,{decode,finalize,destroy,&ctx,nullptr},&type)==a::ASSET_OK);
    held={};CHECK(v::request_ready(s,type,"first",&held));const auto budget_before=a::asset_stats(s);
    v::StartupAssetRequest budget_rows[8]{};
    for(uint32_t i=0;i<8;++i)budget_rows[i]={type,"second",i};
    CHECK(!v::request_ready_group(s,budget_rows,8));empty(budget_rows,8);
    const auto budget_after=a::asset_stats(s);
    CHECK(budget_after.requests>budget_before.requests&&budget_after.requests<=budget_before.requests+8);
    CHECK(budget_after.entries==1&&!budget_after.pending&&budget_after.payload_bytes==budget_before.payload_bytes&&get(s,held,type)==8);
    CHECK(a::asset_release(s,held)==a::ASSET_OK&&!a::asset_stats(s).payload_bytes&&a::asset_server_destroy(s)==a::ASSET_OK);
}
void group_timeout(const char *root){
    Context ctx{};a::AssetTypeId type{};auto *s=server(root,ctx,8,2,2,&type);
    a::AssetHandle held{};CHECK(v::request_ready(s,type,"first",&held));
    v::StartupAssetRequest rows[]{{type,"first"},{type,"slow"},{type,"second"}};
    const auto before=a::asset_stats(s);const auto start=ns();CHECK(!v::request_ready_group(s,rows,3,10));empty(rows,3);
    CHECK(ns()-start<UINT64_C(1000000000));CHECK(a::asset_stats(s).requests==before.requests+2);
    a::AssetInfo info{};CHECK(a::asset_info(s,held,&info)==a::ASSET_OK&&info.references==1);
    CHECK(a::asset_server_quiesce(s)==a::ASSET_OK&&!a::asset_stats(s).pending&&a::asset_stats(s).entries==1);
    v::StartupAssetRequest rejected{type,"second"};
    const auto stopped=a::asset_stats(s);CHECK(!v::request_ready_group(s,&rejected,1));empty(&rejected,1);
    CHECK(a::asset_stats(s).requests==stopped.requests&&a::asset_stats(s).entries==stopped.entries);
    CHECK(get(s,held,type)==8&&a::asset_release(s,held)==a::ASSET_OK&&!a::asset_stats(s).payload_bytes&&a::asset_server_destroy(s)==a::ASSET_OK);
}
}
int main(){
    CHECK(SDL_Init(0));char root[]="/tmp/veinbash-startup-group-XXXXXX";CHECK(mkdtemp(root));
    file(root,"first",4);file(root,"second",7);file(root,"bad",decode_failure);file(root,"throw",decode_exception);
    file(root,"finalize",finalize_exception);file(root,"slow",slow);
    group_success(root);group_failures(root);group_limits(root);group_timeout(root);
    const char *names[]{"first","second","bad","throw","finalize","slow"};
    for(const char *name:names){char path[512];snprintf(path,sizeof(path),"%s/%s",root,name);CHECK(!unlink(path));}
    CHECK(!rmdir(root));SDL_Quit();
    puts("Startup group: actual parallel decode+owner finalize, 28 indexed failures, exact cache references, native queue capacity, timeout and rollback PASS");
}
