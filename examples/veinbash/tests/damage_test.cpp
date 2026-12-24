#include "simulation/damage.hpp"
#include "content/lua_read.hpp"
#include "asset_wait.hpp"
#include "veingine/script/native.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace s=veingine::script;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Damage: %s\n",label);exit(1);}}
struct Parse {a::AssetArena *arena;v::DamageCatalog *catalog;bool assigned;};
static int parse(lua_State *l){
    auto &p=*static_cast<Parse *>(s::script_native_context(l));
    v::lua_read::require(l,!p.assigned,"one authored damage catalog required");
    v::damage_catalog_read(l,1,p.arena,p.catalog);p.assigned=true;return 0;
}
static a::AssetError decode(const a::AssetInput &in,a::AssetArena *arena,void *,void **out){
    auto *c=static_cast<v::DamageCatalog *>(a::asset_allocate(arena,sizeof(v::DamageCatalog),alignof(v::DamageCatalog)));
    if(!c)return {a::asset_allocation_status(arena),0};
    *c={};Parse p{arena,c,false};char error[256]{};
    auto *vm=s::script_create({1024*1024,64*1024,10000},error,sizeof(error));
    const bool ok=vm&&s::script_register(vm,nullptr,"catalog",parse,&p,error,sizeof(error))==s::SCRIPT_OK&&
        s::script_load(vm,in.path,reinterpret_cast<const char *>(in.bytes),in.size,error,sizeof(error))==s::SCRIPT_OK&&p.assigned;
    s::script_destroy(vm);if(!ok)return {a::ASSET_DECODE,0};
    *out=c;return {a::ASSET_OK,0};
}
struct Cover {uint32_t edge;double incident{},transmitted{};uint32_t calls{};};
static bool attenuation(void *opaque,uint32_t type,double incident,double *transmitted){
    auto &cover=*static_cast<Cover *>(opaque);
    // Test-only deterministic staged protection. Production armor must read
    // exact equipped item identity, coverage, material and wear in its owner.
    *transmitted=type==cover.edge?incident*.25:incident;
    cover.incident+=incident;cover.transmitted+=*transmitted;++cover.calls;return true;
}
static bool approx(double a,double b){return fabs(a-b)<=1e-12*fmax(1,fabs(b));}
static bool same(v::DamageImpact a,v::DamageImpact b){return a.vitality==b.vitality&&a.tissue==b.tissue&&a.joint==b.joint&&a.release_tissue==b.release_tissue&&a.release_joint==b.release_joint;}
int main(int argc,char **argv){
    check(argc==2,"asset root");
    auto *server=a::asset_server_create({argv[1],16,8,2,1,1024,1024*1024,2*1024*1024,4096});a::AssetTypeId type{};
    check(server&&a::asset_register(server,{decode,nullptr,nullptr,nullptr},&type)==a::ASSET_OK,"fixture arena loader");
    const char prefix[]=R"LUA(
local d={types={
 {key='mod.impact',vitality=.75,tissue=.5,joint=0},
 {key='mod.edge',vitality=.5,tissue=.75,joint=1,release_tissue=.5,release_joint=1},
 {key='mod.heat',vitality=.25,tissue=1,joint=0}},
 profiles={
 {key='mixed',terms={{type='mod.impact',share=800000},{type='mod.edge',share=200000}}},
 {key='only_edge',terms={{type='mod.edge',share=1000000}}},
 {key='only_impact',terms={{type='mod.impact',share=1000000}}},
 {key='only_heat',terms={{type='mod.heat',share=1000000}}}}}
)LUA";
    const char *variants[]={"catalog(d)","d.types[1],d.types[2]=d.types[2],d.types[1]; d.profiles[1].terms[1],d.profiles[1].terms[2]=d.profiles[1].terms[2],d.profiles[1].terms[1]; catalog(d)",
        "d.types[1].key=d.types[2].key; catalog(d)","d.types[1].joint=-1; catalog(d)","d.types[1].joint=0/0; catalog(d)","d.types[1].tissue=1/0; catalog(d)","d.types[1].vitality=1.1; catalog(d)",
        "d.profiles[1].terms[1].type='missing'; catalog(d)","d.profiles[1].terms[1].type=d.profiles[1].terms[2].type; catalog(d)","d.profiles[1].terms[1].share=799999; catalog(d)","d.profiles[1].terms[1].share=800001; catalog(d)",
        "d.profiles[1].terms[1].share=.8; catalog(d)","d.profiles[1].terms[1].share=0; catalog(d)","d.profiles[1].terms={}; catalog(d)","d.profiles[1].terms[3]={type='mod.heat',share=1}; catalog(d)",
        "d.profiles[1].key=d.profiles[2].key; catalog(d)","d.types[1].extra=0; catalog(d)","d.types[1].key='invalid key'; catalog(d)","d.types={}; catalog(d)","d.profiles={}; catalog(d)","d.profiles[1].terms[1].unknown=1; catalog(d)","catalog(d); catalog(d)","d.types[1].release_tissue=-.1; catalog(d)","d.types[1].release_joint=0/0; catalog(d)"};
    v::DamageImpact baseline{};
    for(uint32_t i=0;i<sizeof(variants)/sizeof(*variants);++i){
        char source[4096]{};const int n=snprintf(source,sizeof(source),"%s%s",prefix,variants[i]);check(n>0&&size_t(n)<sizeof(source),"fixture source");
        a::AssetHandle h{};a::AssetInfo info{};
        check(a::asset_request_memory(server,type,"damage_fixture.lua",i,source,size_t(n),&h)==a::ASSET_OK&&veinbash_test::wait_asset(server,h,&info,5000),"protected catalog decode completed");
        const auto *c=static_cast<const v::DamageCatalog *>(a::asset_get(server,h,type));
        if(i<2){
            check(c&&v::damage_catalog_valid(*c)&&c->type_count==3&&c->profile_count==4,"valid authored catalog");
            uint32_t mixed{},edge{},impact{},heat{},edge_type{};
            check(v::damage_profile_find(*c,"mixed",&mixed)&&v::damage_profile_find(*c,"only_edge",&edge)&&v::damage_profile_find(*c,"only_impact",&impact)&&v::damage_profile_find(*c,"only_heat",&heat)&&v::damage_type_find(*c,"mod.edge",&edge_type),"cold stable key lookup");
            uint32_t sentinel=123;check(!v::damage_type_find(*c,"missing",&sentinel)&&sentinel==123,"unknown type leaves destination unchanged");
            v::DamageImpact hit{};
            check(v::damage_resolve(*c,impact,100,&hit)&&same(hit,{75,50,0}),"impact type zero joint damage");
            check(v::damage_resolve(*c,edge,100,&hit)&&same(hit,{50,75,100,37.5,100}),"edge independent joint damage");
            check(v::damage_resolve(*c,heat,100,&hit)&&same(hit,{25,100,0}),"heat tissue injury without implicit sever");
            check(v::damage_resolve(*c,mixed,100,&hit)&&approx(hit.vitality,70)&&approx(hit.tissue,55)&&approx(hit.joint,20)&&approx(hit.release_tissue,7.5)&&approx(hit.release_joint,20),"mixed shares partition single incident magnitude");
            if(!i)baseline=hit;else check(same(hit,baseline),"authored permutation produces exact canonical outcome");
            Cover cover{edge_type};check(v::damage_resolve(*c,mixed,100,&hit,attenuation,&cover)&&cover.calls==2&&approx(cover.incident,100)&&approx(cover.transmitted,85)&&approx(hit.vitality,62.5)&&approx(hit.tissue,43.75)&&approx(hit.joint,5)&&approx(hit.release_tissue,1.875)&&approx(hit.release_joint,5),"staged post-protection response uses actual per-type residual");
            const v::DamageImpact prior=hit;
            Cover zero{edge_type};check(v::damage_resolve(*c,mixed,0,&hit,attenuation,&zero)&&!zero.calls&&same(hit,{}),"zero incident creates no protection staging");
            check(v::damage_resolve(*c,mixed,100,&hit,[](void *,uint32_t,double,double *out){*out=0;return true;})&&same(hit,{}),"fully absorbed damage creates no biological outcome");
            hit=prior;
            check(!v::damage_resolve(*c,mixed,100,&hit,[](void *,uint32_t,double incident,double *out){*out=incident+1;return true;})&&same(hit,prior),"protection amplification rejects atomically");
            check(!v::damage_resolve(*c,mixed,100,&hit,[](void *,uint32_t,double,double *out){*out=NAN;return true;})&&same(hit,prior),"nonfinite transmission rejects atomically");
            check(!v::damage_resolve(*c,mixed,100,&hit,[](void *,uint32_t,double,double *){return false;})&&same(hit,prior),"failed stage leaves result unchanged");
            check(!v::damage_resolve(*c,mixed,NAN,&hit)&&!v::damage_resolve(*c,mixed,-1,&hit)&&!v::damage_resolve(*c,UINT32_MAX,100,&hit)&&same(hit,prior),"invalid magnitude or profile rejects atomically");
            const double sizes[]={0,DBL_TRUE_MIN,DBL_MIN,1,DBL_MAX};
            for(double magnitude:sizes)check(v::damage_resolve(*c,mixed,magnitude,&hit)&&isfinite(hit.vitality)&&isfinite(hit.tissue)&&isfinite(hit.joint)&&hit.vitality>=0&&hit.vitality<=magnitude&&hit.tissue>=0&&hit.tissue<=magnitude&&hit.joint>=0&&hit.joint<=magnitude&&hit.release_tissue<=hit.tissue&&hit.release_joint<=hit.joint,"extreme magnitude stays finite and bounded");
        }else check(info.state==a::ASSET_FAILED&&!c,"malformed catalog never publishes asset");
        check(a::asset_release(server,h)==a::ASSET_OK,"fixture lease released");
    }
    v::DamageCatalog legacy{};v::DamageImpact untouched{1,2,3};
    check(v::damage_catalog_valid(legacy)&&!v::damage_resolve(legacy,0,1,&untouched)&&same(untouched,{1,2,3}),"legacy scalar mode cannot fabricate typed profile");
    a::asset_server_destroy(server);puts("Authored typed damage catalog and bounded post-protection response verified.");return 0;
}
