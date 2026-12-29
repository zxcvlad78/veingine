#include "veingine/assets/dependencies.hpp"
#include "../src/internal.hpp"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

using namespace veingine::assets;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"dependencies:%d %s\n",__LINE__,#x);exit(1);} } while(0)
static AssetError decode(const AssetInput &in,AssetArena *a,void *,void **out){
    if(in.size!=1)return {ASSET_DECODE,0};
    auto *v=static_cast<uint8_t *>(asset_allocate(a,1,1));
    if(!v)return {asset_allocation_status(a),0};
    *v=in.bytes[0];*out=v;return {ASSET_OK,0};
}
static void drain(AssetServer *s){
    for(unsigned i=0;i<1000&&asset_stats(s).pending;++i){asset_wait_completion(s,10);asset_pump(s,8);}
    CHECK(!asset_stats(s).pending);
}
static AssetHandle request(AssetServer *s,AssetTypeId t,const char *name){
    AssetHandle h{};const uint8_t input=1;
    CHECK(asset_request_memory(s,t,name,0,&input,1,&h)==ASSET_OK);
    return h;
}
static void ready(AssetServer *s,AssetHandle h){
    AssetInfo i{};CHECK(asset_info(s,h,&i)==ASSET_OK&&i.state==ASSET_READY&&!i.pending);
}
static bool same(AssetDependencyStats a,uint32_t groups,uint32_t edges){
    return a.groups==groups&&a.edges==edges;
}
struct Foreign {
    AssetServer *s;
    AssetDependencyGroup g;
    AssetHandle h;
    uint64_t revision;
};
static void *foreign_control(void *opaque){
    const auto &v=*static_cast<Foreign *>(opaque);
    AssetDependencyGroup out{};
    CHECK(asset_dependency_group_create(v.s,&out)==ASSET_BUSY&&!out.generation);
    CHECK(asset_dependency_group_add(v.s,v.g,v.h)==ASSET_BUSY);
    CHECK(asset_dependency_group_release(v.s,v.g)==ASSET_BUSY);
    CHECK(asset_dependency_enable(v.s,1,1)==ASSET_BUSY);
    CHECK(asset_dependency_group_revision(v.s,v.g)==v.revision);
    return nullptr;
}
static void lifecycle(){
    const AssetConfig config{nullptr,8,2,4,1,128,4096,65536,256};
    auto *s=asset_server_create(config),*other=asset_server_create(config);
    CHECK(s&&other);
    AssetTypeId type{},type2{},foreign_type{};
    CHECK(asset_register(s,{decode,nullptr,nullptr,nullptr},&type)==ASSET_OK&&
          asset_register(s,{decode,nullptr,nullptr,nullptr},&type2)==ASSET_OK&&
          asset_register(other,{decode,nullptr,nullptr,nullptr},&foreign_type)==ASSET_OK);
    AssetDependencyGroup g1{},g2{},g3{},no{};
    const auto original_stats=asset_stats(s);
    CHECK(asset_dependency_group_create(s,&no)==ASSET_INVALID&&!no.generation);
    CHECK(asset_dependency_enable(s,0,4)==ASSET_INVALID&&asset_dependency_enable(s,3,0)==ASSET_INVALID);
    CHECK(asset_dependency_enable(s,3,4)==ASSET_OK&&asset_dependency_enable(s,3,4)==ASSET_INVALID);
    CHECK(asset_stats(s).metadata_bytes==original_stats.metadata_bytes+
          sizeof(detail::DependencyState)+3*sizeof(detail::DependencyGroupRecord)+
          4*sizeof(detail::DependencyEdge)+8*sizeof(uint32_t));
    CHECK(asset_dependency_group_create(s,&g1)==ASSET_OK&&asset_dependency_group_create(s,&g2)==ASSET_OK&&
          asset_dependency_group_create(s,&g3)==ASSET_OK&&asset_dependency_group_create(s,&no)==ASSET_LIMIT);
    CHECK(!no.generation&&same(asset_dependency_stats(s),3,0));
    CHECK(asset_dependency_group_revision(s,g1)==1&&!asset_dependency_group_revision(other,g1));
    auto h1=request(s,type,"one"),h2=request(s,type,"two"),h3=request(s,type2,"three");
    CHECK(asset_dependency_group_add(s,g1,h1)==ASSET_INVALID&&!asset_dependency_group_contains(s,g1,h1));
    drain(s);ready(s,h1);ready(s,h2);ready(s,h3);
    const auto foreign=request(other,foreign_type,"foreign");drain(other);
    CHECK(asset_dependency_group_add(s,g1,foreign)==ASSET_STALE);
    CHECK(asset_dependency_group_add(s,g1,h1)==ASSET_OK&&asset_dependency_group_add(s,g1,h2)==ASSET_OK&&
          asset_dependency_group_add(s,g2,h1)==ASSET_OK&&asset_dependency_group_add(s,g2,h3)==ASSET_OK);
    const auto first=asset_dependency_group_revision(s,g1),second=asset_dependency_group_revision(s,g2);
    CHECK(first==3&&second==3&&same(asset_dependency_stats(s),3,4));
    CHECK(asset_dependency_group_add(s,g1,h1)==ASSET_OK&&asset_dependency_group_revision(s,g1)==first);
    CHECK(asset_dependency_group_add(s,g3,h1)==ASSET_LIMIT&&asset_dependency_group_revision(s,g3)==1);
    CHECK(asset_dependency_group_contains(s,g1,h2)&&!asset_dependency_group_contains(s,g1,h3)&&
          asset_dependency_group_contains(s,g2,h3)&&!asset_dependency_group_contains(s,g2,foreign));
    auto h4=request(s,type,"unrelated");drain(s);ready(s,h4);
    CHECK(asset_dependency_group_revision(s,g1)==first&&asset_dependency_group_revision(s,g2)==second);
    const uint8_t bytes=2,bad[]{1,2};
    CHECK(asset_reload_memory(s,h1,&bytes,1)==ASSET_OK&&asset_dependency_group_revision(s,g1)==first);
    drain(s);CHECK(asset_dependency_group_revision(s,g1)==first+1&&asset_dependency_group_revision(s,g2)==second+1);
    CHECK(asset_reload_memory(s,h2,bad,sizeof(bad))==ASSET_OK);
    drain(s);CHECK(asset_dependency_group_revision(s,g1)==first+1&&asset_dependency_group_revision(s,g2)==second+1);
    CHECK(asset_reload_memory(s,h2,&bytes,1)==ASSET_OK);
    drain(s);CHECK(asset_dependency_group_revision(s,g1)==first+2&&asset_dependency_group_revision(s,g2)==second+1);
    const void *pin{};
    CHECK(asset_pin_ready(s,h3,type2,&pin)==ASSET_OK&&pin);
    CHECK(asset_release(s,h3)==ASSET_OK&&asset_dependency_group_revision(s,g2)==second+1);
    CHECK(asset_unpin(s,h3)==ASSET_OK&&!asset_dependency_group_revision(s,g2)&&
          !asset_dependency_group_contains(s,g2,h1)&&asset_dependency_group_revision(s,g1)==first+2);
    const auto replacement=request(s,type2,"reused");drain(s);
    CHECK(replacement.slot==h3.slot&&replacement.generation!=h3.generation&&
          !asset_dependency_group_revision(s,g2)&&!asset_dependency_group_contains(s,g2,replacement));
    CHECK(asset_dependency_group_release(s,g2)==ASSET_OK&&same(asset_dependency_stats(s),2,2));
    CHECK(asset_dependency_group_add(s,g3,replacement)==ASSET_OK&&asset_dependency_group_contains(s,g3,replacement));
    AssetDependencyGroup reused{};
    CHECK(asset_dependency_group_create(s,&reused)==ASSET_OK&&reused.slot==g2.slot&&reused.generation!=g2.generation);
    CHECK(!asset_dependency_group_revision(s,g2)&&asset_dependency_group_release(s,g2)==ASSET_STALE);
    CHECK(asset_dependency_group_add(s,reused,h4)==ASSET_OK);
    const auto third=asset_dependency_group_revision(s,g3);
    Foreign f{s,g3,replacement,third};pthread_t thread{};
    CHECK(!pthread_create(&thread,nullptr,foreign_control,&f)&&!pthread_join(thread,nullptr));
    CHECK(asset_dependency_group_release(s,g1)==ASSET_OK&&same(asset_dependency_stats(s),2,2));
    CHECK(asset_reload_memory(s,h1,&bytes,1)==ASSET_OK);drain(s);
    CHECK(asset_dependency_group_revision(s,g3)==third);
    CHECK(asset_release(s,h4)==ASSET_OK&&!asset_dependency_group_revision(s,reused));
    CHECK(asset_dependency_group_release(s,reused)==ASSET_OK&&same(asset_dependency_stats(s),1,1));
    s->dependencies->groups[g3.slot].revision=UINT64_MAX;
    CHECK(asset_reload_memory(s,replacement,&bytes,1)==ASSET_OK);drain(s);
    CHECK(!asset_dependency_group_revision(s,g3)&&asset_dependency_group_add(s,g3,h1)==ASSET_STALE);
    CHECK(asset_dependency_group_release(s,g3)==ASSET_OK&&same(asset_dependency_stats(s),0,0));
    CHECK(asset_release(s,h1)==ASSET_OK&&asset_release(s,h2)==ASSET_OK&&asset_release(s,replacement)==ASSET_OK);
    CHECK(asset_stats(s).entries==0&&asset_stats(s).payload_bytes==0);
    CHECK(asset_server_destroy(s)==ASSET_OK&&asset_server_destroy(other)==ASSET_OK);
}
static void exhaustion(){
    auto *s=asset_server_create({nullptr,2,1,1,1,64,1024,4096,128});
    CHECK(s&&asset_dependency_enable(s,1,UINT32_MAX)==ASSET_LIMIT&&
          !asset_dependency_stats(s).max_groups&&asset_dependency_enable(s,1,1)==ASSET_OK);
    AssetDependencyGroup g{};
    CHECK(asset_dependency_group_create(s,&g)==ASSET_OK);
    // Force the otherwise unreachable generation exhaustion boundary.
    s->dependencies->groups[g.slot].generation=UINT32_MAX;g.generation=UINT32_MAX;
    CHECK(asset_dependency_group_release(s,g)==ASSET_OK&&!asset_dependency_group_revision(s,g));
    AssetDependencyGroup next{};
    CHECK(asset_dependency_group_create(s,&next)==ASSET_LIMIT&&!next.generation);
    CHECK(asset_server_destroy(s)==ASSET_OK);
}
static void sparse_index(){
    constexpr uint32_t count=64;
    const AssetConfig config{nullptr,count,1,8,2,128,4096,65536,128};
    auto *s=asset_server_create(config);AssetTypeId type{};
    CHECK(s&&asset_register(s,{decode,nullptr,nullptr,nullptr},&type)==ASSET_OK&&
          asset_dependency_enable(s,count,count*2)==ASSET_OK);
    AssetHandle h[count]{};AssetDependencyGroup g[count]{};
    for(uint32_t i=0;i<count;++i){
        char key[24];snprintf(key,sizeof(key),"asset-%u",i);
        h[i]=request(s,type,key);drain(s);ready(s,h[i]);
        CHECK(asset_dependency_group_create(s,&g[i])==ASSET_OK);
        CHECK(asset_dependency_group_add(s,g[i],h[i])==ASSET_OK);
    }
    for(uint32_t i=0;i<count;++i)CHECK(asset_dependency_group_add(s,g[i],h[(i+1)%count])==ASSET_OK);
    for(uint32_t i=0;i<count;i+=2){
        CHECK(asset_release(s,h[i])==ASSET_OK&&!asset_dependency_group_revision(s,g[i])&&
              !asset_dependency_group_revision(s,g[(i+count-1)%count]));
        CHECK(asset_dependency_group_release(s,g[i])==ASSET_OK);
        CHECK(asset_dependency_group_release(s,g[(i+count-1)%count])==ASSET_OK);
    }
    CHECK(same(asset_dependency_stats(s),0,0));
    for(uint32_t i=1;i<count;i+=2)CHECK(asset_release(s,h[i])==ASSET_OK);
    // All sparse buckets must be reusable with different live generations.
    for(uint32_t i=0;i<count;++i){
        char key[24];snprintf(key,sizeof(key),"reused-%u",i);
        h[i]=request(s,type,key);drain(s);
        CHECK(asset_dependency_group_create(s,&g[i])==ASSET_OK&&asset_dependency_group_add(s,g[i],h[i])==ASSET_OK);
    }
    for(uint32_t i=0;i<count;++i)CHECK(asset_dependency_group_contains(s,g[i],h[i]));
    // No implicit refs; destroying the owner also tears down borrowed groups.
    CHECK(asset_server_destroy(s)==ASSET_OK);
}
static void fanout(){
    constexpr uint32_t count=10000;
    auto *s=asset_server_create({nullptr,2,1,1,1,64,1024,4096,128});
    AssetTypeId type{};
    CHECK(s&&asset_register(s,{decode,nullptr,nullptr,nullptr},&type)==ASSET_OK&&
          asset_dependency_enable(s,count,count)==ASSET_OK);
    auto h=request(s,type,"shared");drain(s);ready(s,h);
    auto *groups=static_cast<AssetDependencyGroup *>(malloc(size_t(count)*sizeof(AssetDependencyGroup)));
    CHECK(groups);
    for(uint32_t i=0;i<count;++i){
        CHECK(asset_dependency_group_create(s,&groups[i])==ASSET_OK&&
              asset_dependency_group_add(s,groups[i],h)==ASSET_OK&&
              asset_dependency_group_add(s,groups[i],h)==ASSET_OK);
    }
    const uint8_t input=2;
    CHECK(asset_reload_memory(s,h,&input,1)==ASSET_OK);drain(s);
    for(uint32_t i=0;i<count;++i)CHECK(asset_dependency_group_revision(s,groups[i])==3&&
                                     asset_dependency_group_contains(s,groups[i],h));
    for(uint32_t i=0;i<count;i+=2)CHECK(asset_dependency_group_release(s,groups[i])==ASSET_OK);
    for(uint32_t i=1;i<count;i+=2)CHECK(asset_dependency_group_contains(s,groups[i],h)&&
                                      asset_dependency_group_revision(s,groups[i])==3);
    CHECK(asset_release(s,h)==ASSET_OK);
    for(uint32_t i=1;i<count;i+=2)CHECK(!asset_dependency_group_revision(s,groups[i])&&
                                      asset_dependency_group_release(s,groups[i])==ASSET_OK);
    CHECK(same(asset_dependency_stats(s),0,0)&&asset_server_destroy(s)==ASSET_OK);
    free(groups);
}
int main(){lifecycle();exhaustion();sparse_index();fanout();puts("Exact borrowed dependency groups: publication, retirement, overlap, bounds, stale generations and sparse reuse PASS");}
