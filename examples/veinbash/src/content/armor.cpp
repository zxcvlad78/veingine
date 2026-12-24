#include "content/armor.hpp"
#include "content/lua_read.hpp"
#include "veingine/algorithm/heap_sort.hpp"
namespace veingine::examples::veinbash {
namespace {
using namespace lua_read;
bool valid_key(const char (&key)[128]){const auto *end=static_cast<const char *>(memchr(key,0,sizeof(key)));return end&&key_valid(key,size_t(end-key));}
bool fraction(double v){return isfinite(v)&&v>0&&v<=1;}
template<typename T>T *alloc(lua_State *l,assets::AssetArena *a,uint32_t n){
    require(l,n&&n<=SIZE_MAX/sizeof(T),"armor allocation count");
    auto *p=static_cast<T *>(assets::asset_allocate(a,size_t(n)*sizeof(T),alignof(T)));require(l,p,"armor arena exhausted");return p;
}
void key(lua_State *l,int t,const char *name,char (&out)[128]){string(l,t,name,out,sizeof(out));require(l,valid_key(out),"armor key");}
}
bool armor_profile_find(const ArmorConfig &c,const char *key,uint32_t *out){
    if(!key||!out||!c.profiles)return false;
    uint32_t lo=0,hi=c.count;while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(strcmp(c.profiles[m].key,key)<0)lo=m+1;else hi=m;}
    if(lo==c.count||strcmp(c.profiles[lo].key,key))return false;
    *out=lo;return true;
}
bool armor_config_valid(const ArmorConfig &c,const DamageCatalog &damage){
    if(!c.count)return !c.profiles&&!c.budget;
    if(!c.profiles||!c.budget||!damage_catalog_valid(damage)||!damage.type_count)return false;
    for(uint32_t i=0;i<c.count;++i){
        const auto &p=c.profiles[i];
        if(!valid_key(p.key)||!valid_key(p.component)||!valid_key(p.slot)||!valid_key(p.anchor)||(i&&strcmp(c.profiles[i-1].key,p.key)>=0)||
           !p.regions||!p.region_count||!p.responses||!p.response_count||p.response_count>damage.type_count)return false;
        for(uint32_t j=0;j<p.region_count;++j){const auto &r=p.regions[j];
            if(!valid_key(r.field)||!fraction(r.coverage)||(j&&strcmp(p.regions[j-1].field,r.field)>=0))return false;}
        for(uint32_t j=0;j<p.response_count;++j){const auto &r=p.responses[j];
            if(r.type>=damage.type_count||(j&&p.responses[j-1].type>=r.type)||!fraction(r.attenuation)||!isfinite(r.wear)||!(r.wear>0)||r.wear>UINT32_MAX)return false;}
    }
    return true;
}
void armor_config_read(lua_State *l,int t,assets::AssetArena *arena,const DamageCatalog &damage,ArmorConfig *out){
    require(l,arena&&out&&damage.type_count,"armor requires typed damage catalog");
    if(t<0&&t>LUA_REGISTRYINDEX)t=lua_gettop(l)+t+1;
    keys(l,t,{"budget_kib","profiles"});ArmorConfig c{};
    const auto kib=integer(l,t,"budget_kib",1,UINT32_MAX);require(l,kib<=SIZE_MAX/1024,"armor budget overflow");c.budget=size_t(kib)*1024;
    c.count=array(l,t,"profiles",max_array_size<ArmorProfileDef>());auto *profiles=alloc<ArmorProfileDef>(l,arena,c.count);c.profiles=profiles;
    for(uint32_t i=0;i<c.count;++i){
        lua_rawgeti(l,-1,int(i+1));const int row=lua_gettop(l);keys(l,row,{"key","component","slot","anchor","layer","regions","responses"});
        auto &p=profiles[i];p={};key(l,row,"key",p.key);key(l,row,"component",p.component);key(l,row,"slot",p.slot);key(l,row,"anchor",p.anchor);
        p.layer=uint32_t(integer(l,row,"layer",0,UINT32_MAX));
        p.region_count=array(l,row,"regions",max_array_size<ArmorRegionDef>());
        auto *regions=alloc<ArmorRegionDef>(l,arena,p.region_count);p.regions=regions;
        for(uint32_t j=0;j<p.region_count;++j){lua_rawgeti(l,-1,int(j+1));const int r=lua_gettop(l);keys(l,r,{"field","coverage"});
            auto &v=regions[j];key(l,r,"field",v.field);v.coverage=number(l,r,"coverage",0,1);lua_pop(l,1);}
        lua_pop(l,1);algorithm::heap_sort(regions,p.region_count,[](const ArmorRegionDef &a,const ArmorRegionDef &b){return strcmp(a.field,b.field)<0;});
        p.response_count=array(l,row,"responses",damage.type_count);auto *responses=alloc<ArmorResponseDef>(l,arena,p.response_count);p.responses=responses;
        for(uint32_t j=0;j<p.response_count;++j){lua_rawgeti(l,-1,int(j+1));const int r=lua_gettop(l);keys(l,r,{"type","attenuation","wear"});
            char type[128]{};auto &v=responses[j];key(l,r,"type",type);require(l,damage_type_find(damage,type,&v.type),"unknown armor damage type");
            v.attenuation=number(l,r,"attenuation",0,1);v.wear=number(l,r,"wear",0,double(UINT32_MAX));lua_pop(l,1);}
        lua_pop(l,2);algorithm::heap_sort(responses,p.response_count,[](const ArmorResponseDef &a,const ArmorResponseDef &b){return a.type<b.type;});
    }
    lua_pop(l,1);algorithm::heap_sort(profiles,c.count,[](const ArmorProfileDef &a,const ArmorProfileDef &b){return strcmp(a.key,b.key)<0;});
    require(l,armor_config_valid(c,damage),"invalid armor profile/coverage/response");*out=c;
}
}
