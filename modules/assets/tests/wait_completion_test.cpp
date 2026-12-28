#include "veingine/assets/server.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/atomic.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
namespace a=veingine::assets;
namespace t=veingine::threading;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"Asset completion wait:%d: %s\n",__LINE__,#x);exit(1);}}while(0)
struct Gate { t::AtomicWord32 entered{},open{}; };
uint64_t ns(){timespec ts{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&ts));return uint64_t(ts.tv_sec)*1000000000+uint64_t(ts.tv_nsec);}
a::AssetError decode(const a::AssetInput &src,a::AssetArena *arena,void *user,void **out){
 auto &g=*static_cast<Gate*>(user);t::atomic_store_release(g.entered,1);
 while(!t::atomic_load_acquire(g.open))usleep(100);
 if(src.size!=1||src.bytes[0]==0)return {a::ASSET_DECODE,7};
 auto *p=static_cast<uint8_t*>(a::asset_allocate(arena,1,1));
 if(!p)return {a::asset_allocation_status(arena),0};
 *p=src.bytes[0];*out=p;return {a::ASSET_OK,0};
}
void *release_gate(void *user){usleep(10000);t::atomic_store_release(static_cast<Gate*>(user)->open,1);return nullptr;}
struct Foreign {a::AssetServer *server;a::AssetStatus result;};
void *foreign_wait(void *user){auto &f=*static_cast<Foreign*>(user);f.result=a::asset_wait_completion(f.server,100);return nullptr;}
void await_entered(Gate &g){const auto end=ns()+UINT64_C(1000000000);while(!t::atomic_load_acquire(g.entered)&&ns()<end)usleep(100);CHECK(t::atomic_load_acquire(g.entered));}
void await_completion(a::AssetServer *s){const auto end=ns()+UINT64_C(2000000000);for(;;){auto result=a::asset_wait_completion(s,100);if(result==a::ASSET_OK)return;CHECK(result==a::ASSET_BUSY&&ns()<end);}}
int main(){
 Gate gate{};auto *s=a::asset_server_create({nullptr,8,1,8,2,64,16,4096,128});CHECK(s);
 CHECK(a::asset_wait_completion(nullptr,0)==a::ASSET_INVALID&&a::asset_wait_completion(s,UINT32_MAX)==a::ASSET_INVALID);
 CHECK(a::asset_wait_completion(s,100)==a::ASSET_BUSY);
 a::AssetTypeId type{};CHECK(a::asset_register(s,{decode,nullptr,nullptr,&gate},&type)==a::ASSET_OK);
 a::AssetHandle h{};uint8_t input=42;CHECK(a::asset_request_memory(s,type,"wait",0,&input,1,&h)==a::ASSET_OK);
 await_entered(gate);CHECK(a::asset_wait_completion(s,0)==a::ASSET_BUSY);
 const auto start=ns();CHECK(a::asset_wait_completion(s,20)==a::ASSET_BUSY);CHECK(ns()-start>=UINT64_C(15000000));
 Foreign other{s,a::ASSET_OK};t::Thread f{};CHECK(!t::thread_start(&f,foreign_wait,&other)&&!t::thread_join(&f)&&other.result==a::ASSET_BUSY);
 t::Thread helper{};CHECK(!t::thread_start(&helper,release_gate,&gate));await_completion(s);CHECK(!t::thread_join(&helper));
 a::AssetInfo info{};CHECK(a::asset_info(s,h,&info)==a::ASSET_OK&&info.pending&&info.state==a::ASSET_LOADING&&!a::asset_get(s,h,type));
 CHECK(a::asset_wait_completion(s,0)==a::ASSET_OK&&a::asset_pump(s,1)==1);
 CHECK(*static_cast<const uint8_t*>(a::asset_get(s,h,type))==input);
 CHECK(a::asset_wait_completion(s,100)==a::ASSET_BUSY);
 // Failed reload also notifies, with old resident retained until publication.
 input=0;CHECK(a::asset_reload_memory(s,h,&input,1)==a::ASSET_OK);await_completion(s);
 CHECK(a::asset_info(s,h,&info)==a::ASSET_OK&&info.pending&&info.revision==1);
 CHECK(a::asset_pump(s,1)==1&&a::asset_info(s,h,&info)==a::ASSET_OK&&!info.pending&&info.state==a::ASSET_READY&&info.revision==1&&info.error.status==a::ASSET_DECODE);
 CHECK(*static_cast<const uint8_t*>(a::asset_get(s,h,type))==42&&a::asset_release(s,h)==a::ASSET_OK);
 // Repeat completion-before/after-wait races using the real worker queue.
 for(uint32_t i=0;i<256;++i){input=uint8_t(i%255+1);h={};CHECK(a::asset_request_memory(s,type,"repeated",i,&input,1,&h)==a::ASSET_OK);
  if(i%2)usleep(100);
  await_completion(s);CHECK(a::asset_pump(s,1)==1&&*static_cast<const uint8_t*>(a::asset_get(s,h,type))==input&&a::asset_release(s,h)==a::ASSET_OK);
 }
 CHECK(a::asset_server_quiesce(s)==a::ASSET_OK&&a::asset_wait_completion(s,100)==a::ASSET_BUSY);
 CHECK(!a::asset_stats(s).payload_bytes&&a::asset_server_destroy(s)==a::ASSET_OK);
 puts("AssetServer native wait: timeout, foreign owner, no publication, failed reload preservation and 256 completion races PASS");
}
