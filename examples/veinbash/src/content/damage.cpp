#include "content/damage.hpp"
#include "content/lua_read.hpp"
#include "veingine/algorithm/heap_sort.hpp"
namespace veingine::examples::veinbash {
namespace {
using namespace lua_read;
bool valid_key(const char (&key)[128]){
    const auto *end=static_cast<const char *>(memchr(key,0,sizeof(key)));
    return end&&key_valid(key,size_t(end-key));
}
bool factor(double value){return isfinite(value)&&value>=0&&value<=1;}
template<typename T> bool find(const T *rows,uint32_t count,const char *key,uint32_t *out){
    if(!rows||!key||!out)return false;
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(rows[mid].key,key)<0)lo=mid+1;else hi=mid;}
    if(lo==count||strcmp(rows[lo].key,key))return false;
    *out=lo;return true;
}
template<typename T> T *allocate(lua_State *l,assets::AssetArena *arena,uint32_t count){
    require(l,count&&count<=SIZE_MAX/sizeof(T),"damage catalog allocation count");
    auto *p=static_cast<T *>(assets::asset_allocate(arena,size_t(count)*sizeof(T),alignof(T)));
    require(l,p!=nullptr,"damage catalog arena budget");return p;
}
template<typename T> void sort_keys(T *rows,uint32_t count){
    algorithm::heap_sort(rows,count,[](const T &a,const T &b){return strcmp(a.key,b.key)<0;});
}
void read_key(lua_State *l,int table,const char *name,char (&key)[128]){
    string(l,table,name,key,sizeof(key));require(l,valid_key(key),"invalid damage key");
}
}
bool damage_catalog_valid(const DamageCatalog &c){
    if(!c.type_count||!c.profile_count)return !c.types&&!c.type_count&&!c.profiles&&!c.profile_count;
    if(!c.types||!c.profiles)return false;
    for(uint32_t i=0;i<c.type_count;++i){const auto &t=c.types[i];
        if(!valid_key(t.key)||(i&&strcmp(c.types[i-1].key,t.key)>=0)||!factor(t.vitality)||!factor(t.tissue)||!factor(t.joint)||!factor(t.release_tissue)||!factor(t.release_joint))return false;
    }
    for(uint32_t i=0;i<c.profile_count;++i){const auto &p=c.profiles[i];
        if(!valid_key(p.key)||(i&&strcmp(c.profiles[i-1].key,p.key)>=0)||!p.terms||!p.count||p.count>c.type_count||p.count>damage_share_total)return false;
        uint32_t total=0;
        for(uint32_t j=0;j<p.count;++j){const auto &term=p.terms[j];
            if(term.type>=c.type_count||(j&&p.terms[j-1].type>=term.type)||!term.share||term.share>damage_share_total-total)return false;
            total+=term.share;
        }
        if(total!=damage_share_total)return false;
    }
    return true;
}
bool damage_type_find(const DamageCatalog &c,const char *key,uint32_t *out){return find(c.types,c.type_count,key,out);}
bool damage_profile_find(const DamageCatalog &c,const char *key,uint32_t *out){return find(c.profiles,c.profile_count,key,out);}
void damage_catalog_read(lua_State *l,int table,assets::AssetArena *arena,DamageCatalog *out){
    require(l,arena&&out,"damage catalog destination");
    if(table<0&&table>LUA_REGISTRYINDEX)table=lua_gettop(l)+table+1;
    keys(l,table,{"types","profiles"});DamageCatalog c{};
    c.type_count=array(l,table,"types",max_array_size<DamageType>());
    auto *types=allocate<DamageType>(l,arena,c.type_count);c.types=types;
    for(uint32_t i=0;i<c.type_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int row=lua_gettop(l);keys(l,row,{"key","vitality","tissue","joint","release_tissue","release_joint"});
        auto &t=types[i];t={};read_key(l,row,"key",t.key);
        t.vitality=number(l,row,"vitality",0,1);t.tissue=number(l,row,"tissue",0,1);t.joint=number(l,row,"joint",0,1);
        field(l,row,"release_tissue");const bool release_tissue=!lua_isnil(l,-1);lua_pop(l,1);
        field(l,row,"release_joint");const bool release_joint=!lua_isnil(l,-1);lua_pop(l,1);
        if(release_tissue)t.release_tissue=number(l,row,"release_tissue",0,1);
        if(release_joint)t.release_joint=number(l,row,"release_joint",0,1);
        lua_pop(l,1);
    }
    lua_pop(l,1);sort_keys(types,c.type_count);
    for(uint32_t i=1;i<c.type_count;++i)require(l,strcmp(types[i-1].key,types[i].key)<0,"duplicate damage type");
    c.profile_count=array(l,table,"profiles",max_array_size<DamageProfile>());
    auto *profiles=allocate<DamageProfile>(l,arena,c.profile_count);c.profiles=profiles;
    for(uint32_t i=0;i<c.profile_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int row=lua_gettop(l);keys(l,row,{"key","terms"});
        auto &p=profiles[i];p={};read_key(l,row,"key",p.key);
        p.count=array(l,row,"terms",c.type_count<damage_share_total?c.type_count:damage_share_total);
        auto *terms=allocate<DamageTerm>(l,arena,p.count);p.terms=terms;
        for(uint32_t j=0;j<p.count;++j){
            lua_rawgeti(l,-1,int(j+1));const int entry=lua_gettop(l);keys(l,entry,{"type","share"});
            char key[128]{};read_key(l,entry,"type",key);
            require(l,damage_type_find(c,key,&terms[j].type),"unknown damage type");
            terms[j].share=uint32_t(integer(l,entry,"share",1,damage_share_total));lua_pop(l,1);
        }
        algorithm::heap_sort(terms,p.count,[](const DamageTerm &a,const DamageTerm &b){return a.type<b.type;});
        lua_pop(l,2);
    }
    lua_pop(l,1);sort_keys(profiles,c.profile_count);
    require(l,damage_catalog_valid(c),"invalid damage catalog (keys/terms/shares)");*out=c;
}
}
