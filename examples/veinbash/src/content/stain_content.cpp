#include "content/stain_content.hpp"
#include "content/lua_read.hpp"
#include "veingine/algorithm/heap_sort.hpp"
namespace veingine::examples::veinbash {
namespace {
using namespace lua_read;
template<typename T>T *allocate(lua_State *l,assets::AssetArena *arena,uint32_t count){
    require(l,count&&count<=SIZE_MAX/sizeof(T),"stain catalog allocation");
    auto *p=static_cast<T *>(assets::asset_allocate(arena,size_t(count)*sizeof(T),alignof(T)));
    require(l,p!=nullptr,"stain asset arena budget");return p;
}
bool valid_key(const char (&key)[128]){const auto *end=static_cast<const char *>(memchr(key,0,sizeof(key)));return end&&key_valid(key,size_t(end-key));}
bool find(const StainKeyDef *rows,uint32_t count,const char *id,uint32_t *out){
    if(!rows||!id||!out)return false;
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(rows[mid].key,id)<0)lo=mid+1;else hi=mid;}
    if(lo==count||strcmp(rows[lo].key,id))return false;
    *out=lo;return true;
}
StainKeyDef *read_keys(lua_State *l,int table,const char *field,assets::AssetArena *arena,uint32_t *count){
    *count=array(l,table,field,max_array_size<StainKeyDef>());auto *rows=allocate<StainKeyDef>(l,arena,*count);
    for(uint32_t i=0;i<*count;++i){lua_rawgeti(l,-1,int(i+1));rows[i]={};string_at(l,-1,rows[i].key,sizeof(rows[i].key),field);require(l,valid_key(rows[i].key),"invalid stain key");lua_pop(l,1);}
    lua_pop(l,1);algorithm::heap_sort(rows,*count,[](const auto &a,const auto &b){return strcmp(a.key,b.key)<0;});return rows;
}
uint32_t read_id(lua_State *l,int row,const char *field,const StainKeyDef *keys,uint32_t count){
    char id[128]{};string(l,row,field,id,sizeof(id));uint32_t out{};require(l,find(keys,count,id,&out),"unknown stain catalog key");return out;
}
bool valid_keys(const StainKeyDef *keys,uint32_t count){
    if(!keys||!count)return false;
    for(uint32_t i=0;i<count;++i)if(!valid_key(keys[i].key)||(i&&strcmp(keys[i-1].key,keys[i].key)>=0))return false;
    return true;
}
}
bool stain_fluid_find(const StainContent &c,const char *id,uint32_t *out){return find(c.fluids,c.fluid_count,id,out);}
bool stain_content_valid(const StainContent &c){
    if(!c.fluid_count)return !c.fluids&&!c.surfaces&&!c.surface_count&&!c.ground&&!c.deck&&!c.water&&!c.subcells&&!c.max_marks&&!c.budget&&!c.rules&&!c.rule_count;
    if(!valid_keys(c.fluids,c.fluid_count)||!valid_keys(c.surfaces,c.surface_count)||c.ground>=c.surface_count||c.deck>=c.surface_count||c.water>=c.surface_count||!c.subcells||!c.max_marks||!c.budget||c.budget>size_t(256)*1024*1024||!c.rules||!c.rule_count)return false;
    for(uint32_t i=0;i<c.rule_count;++i){const auto &r=c.rules[i];if(r.fluid>=c.fluid_count||r.surface>=c.surface_count||!r.capacity_ul||
        (i&&(c.rules[i-1].fluid>r.fluid||(c.rules[i-1].fluid==r.fluid&&c.rules[i-1].surface>=r.surface))))return false;}
    return uint64_t(c.subcells)*c.subcells<=UINT32_MAX;
}
bool stain_surface_find(const StainContent &c,const char *id,uint32_t *out){return find(c.surfaces,c.surface_count,id,out);}
void stain_content_read(lua_State *l,int table,assets::AssetArena *arena,StainContent *out){
    require(l,arena&&out,"stain content destination");if(table<0&&table>LUA_REGISTRYINDEX)table=lua_gettop(l)+table+1;
    keys(l,table,{"fluids","surfaces","ground","deck","water","subcells","max_marks","budget_kib","rules"});StainContent c{};
    c.fluids=read_keys(l,table,"fluids",arena,&c.fluid_count);c.surfaces=read_keys(l,table,"surfaces",arena,&c.surface_count);
    c.ground=read_id(l,table,"ground",c.surfaces,c.surface_count);c.deck=read_id(l,table,"deck",c.surfaces,c.surface_count);c.water=read_id(l,table,"water",c.surfaces,c.surface_count);
    c.subcells=uint32_t(integer(l,table,"subcells",1,UINT16_MAX));c.max_marks=uint32_t(integer(l,table,"max_marks",1,UINT32_MAX/2));
    c.budget=size_t(integer(l,table,"budget_kib",1,256*1024))*1024;
    c.rule_count=array(l,table,"rules",max_array_size<surface::StainRule>());auto *rules=allocate<surface::StainRule>(l,arena,c.rule_count);c.rules=rules;
    constexpr uint64_t lua_integer_max=UINT64_C(9007199254740991);
    for(uint32_t i=0;i<c.rule_count;++i){lua_rawgeti(l,-1,int(i+1));const int row=lua_gettop(l);keys(l,row,{"fluid","surface","capacity_ul","dry_ns_per_ul","wash_rain_ns_per_ul"});
        rules[i]={read_id(l,row,"fluid",c.fluids,c.fluid_count),read_id(l,row,"surface",c.surfaces,c.surface_count),uint32_t(integer(l,row,"capacity_ul",1,UINT32_MAX)),
            integer(l,row,"dry_ns_per_ul",0,lua_integer_max),integer(l,row,"wash_rain_ns_per_ul",0,lua_integer_max)};lua_pop(l,1);}
    lua_pop(l,1);algorithm::heap_sort(rules,c.rule_count,[](const auto &a,const auto &b){return a.fluid<b.fluid||(a.fluid==b.fluid&&a.surface<b.surface);});
    require(l,stain_content_valid(c),"invalid stain catalog");*out=c;
}
}
