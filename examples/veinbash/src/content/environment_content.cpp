#include "simulation/environment.hpp"
#include "content/lua_read.hpp"
#include "veingine/script/native.hpp"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
namespace veingine::examples::veinbash {
namespace {
using lua_read::require;
using lua_read::field;
using lua_read::number;
using lua_read::integer;
constexpr size_t source_limit=1024*1024;
constexpr uint64_t ns_per_second=1000000000;
struct Parse {assets::AssetArena *arena;EnvironmentConfig *out;bool assigned;};
uint64_t seconds(lua_State *l,int t,const char *key){return integer(l,t,key,1,UINT64_MAX/ns_per_second)*ns_per_second;}
WeatherTiming timing(lua_State *l,int t){
    return {uint32_t(integer(l,t,"weight",0,UINT32_MAX)),
            seconds(l,t,"duration_min"),seconds(l,t,"duration_max")};
}
uint32_t array(lua_State *l,int t,const char *key,uint32_t cap,int type){
    field(l,t,key);require(l,lua_istable(l,-1),key);const int at=lua_gettop(l);
    const size_t n=lua_objlen(l,at);require(l,n<=cap,key);
    return lua_read::dense_array(l,at,n,type);
}
void vector(lua_State *l,int t,const char *key,float *out,unsigned n,float lo,float hi){
    require(l,array(l,t,key,n,LUA_TNUMBER)==n,key);
    for(unsigned i=0;i<n;++i){lua_rawgeti(l,-1,int(i+1));const double x=lua_tonumber(l,-1);
        require(l,isfinite(x)&&x>=lo&&x<=hi,key);out[i]=float(x);lua_pop(l,1);}
    lua_pop(l,1);
}
EnvironmentTone tone(lua_State *l,int t){
    EnvironmentTone tone{};
    const char *names[]{"direct","ambient","sky","ground","fog_color","clear"};
    float *rgb[]{tone.direct,tone.ambient,tone.sky,tone.ground,tone.fog_color,tone.clear};
    for(unsigned i=0;i<6;++i)vector(l,t,names[i],rgb[i],3,0,8);
    tone.fog_density=float(number(l,t,"fog_density",0,16));
    tone.sight=float(number(l,t,"sight",0,2));return tone;
}
template<typename T>T *allocate(lua_State *l,Parse &p,uint32_t n){
    require(l,n>0&&n<=SIZE_MAX/sizeof(T),"environment array size");
    auto *v=static_cast<T *>(assets::asset_allocate(p.arena,size_t(n)*sizeof(T),alignof(T)));
    require(l,v!=nullptr,"environment array budget");return v;
}
int parse(lua_State *l){
    auto &p=*static_cast<Parse *>(script::script_native_context(l));
    require(l,!p.assigned&&lua_istable(l,1)&&lua_gettop(l)==1,"one environment definition required");
    auto &c=*p.out;
    c.day_duration_ns=seconds(l,1,"day_seconds");c.transition_ns=seconds(l,1,"transition_seconds");
    c.initial_phase=number(l,1,"initial_phase",0,1);
    c.seed=integer(l,1,"seed",0,UINT64_C(9007199254740991));
    c.sight_steps=uint32_t(integer(l,1,"sight_steps",1,1024));
    vector(l,1,"wind_direction",c.wind_direction,2,-1,1);
    c.day_count=array(l,1,"day",INT_MAX-1,LUA_TTABLE);
    auto *days=allocate<DayKey>(l,p,c.day_count);c.day_keys=days;
    for(uint32_t i=0;i<c.day_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);
        auto &d=days[i];d={};d.phase=number(l,t,"phase",0,1);
        d.azimuth=float(number(l,t,"azimuth",-6.28318530718,6.28318530718));
        d.elevation=float(number(l,t,"elevation",0,1.57079632679));d.night=float(number(l,t,"night",0,1));
        d.tone=tone(l,t);lua_pop(l,1);
    }
    lua_pop(l,1);
    c.weather_count=array(l,1,"weather",INT_MAX-1,LUA_TTABLE);
    auto *profiles=allocate<WeatherProfile>(l,p,c.weather_count);c.weather=profiles;
    for(uint32_t i=0;i<c.weather_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);auto &w=profiles[i];w={};
        field(l,t,"name");require(l,lua_type(l,-1)==LUA_TSTRING,"weather name");
        size_t n{};const char *name=lua_tolstring(l,-1,&n);
        require(l,lua_type(l,-1)==LUA_TSTRING&&name&&n>0&&n<sizeof(w.name)&&!memchr(name,0,n),"weather name");
        memcpy(w.name,name,n);lua_pop(l,1);
        const auto schedule=timing(l,t);w.weight=schedule.weight;
        w.duration_min_ns=schedule.duration_min_ns;w.duration_max_ns=schedule.duration_max_ns;
        w.wind=float(number(l,t,"wind",0,1));w.rain=float(number(l,t,"rain",0,1));
        w.tone=tone(l,t);lua_pop(l,1);
    }
    lua_pop(l,1);
    c.initial_weather=uint32_t(integer(l,1,"initial_weather",1,c.weather_count)-1);
    field(l,1,"map_climates");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"map_climates");const int at=lua_gettop(l);
        const size_t count=lua_objlen(l,at);require(l,count<=INT_MAX-1,"map_climates capacity");
        c.climate_count=lua_read::dense_array(l,at,count,LUA_TTABLE);
        if(c.climate_count){
            auto *climates=allocate<MapClimate>(l,p,c.climate_count);c.climates=climates;
            for(uint32_t i=0;i<c.climate_count;++i){
                lua_rawgeti(l,at,int(i+1));const int t=lua_gettop(l);
                const char *const keys[]{"generation_version","weather"};
                lua_read::keys(l,t,keys);
                auto &climate=climates[i];climate={};
                climate.generation_version=uint32_t(integer(l,t,"generation_version",1,UINT32_MAX));
                climate.weather_count=array(l,t,"weather",c.weather_count,LUA_TTABLE);
                require(l,climate.weather_count==c.weather_count,"climate must reference each weather profile");
                auto *timings=allocate<WeatherTiming>(l,p,climate.weather_count);climate.timings=timings;
                for(uint32_t j=0;j<climate.weather_count;++j){
                    lua_rawgeti(l,-1,int(j+1));const int w=lua_gettop(l);
                    const char *const fields[]{"weight","duration_min","duration_max"};
                    lua_read::keys(l,w,fields);
                    timings[j]=timing(l,w);
                    lua_pop(l,1);
                }
                lua_pop(l,2);
            }
        }
    }
    lua_pop(l,1);
    field(l,1,"rain_fx");require(l,lua_istable(l,-1),"rain_fx");const int rt=lua_gettop(l);auto &r=c.rain_fx;
    r.cells_per_axis=uint32_t(integer(l,rt,"cells_per_axis",1,UINT32_MAX));
    r.drops_per_cell=uint32_t(integer(l,rt,"drops_per_cell",1,UINT32_MAX));
    r.cell_metres=float(number(l,rt,"cell_metres",.001,10000));
    r.height_metres=float(number(l,rt,"height_metres",.001,10000));
    r.base_y_offset=float(number(l,rt,"base_y_offset",-10000,10000));
    r.fall_speed=float(number(l,rt,"fall_speed",.001,10000));r.wind_speed=float(number(l,rt,"wind_speed",0,10000));
    r.length=float(number(l,rt,"length",.001,1000));r.width=float(number(l,rt,"width",.001,1000));
    r.opacity=float(number(l,rt,"opacity",0,1));vector(l,rt,"colour",r.colour,3,0,16);lua_pop(l,1);
    require(l,environment_config_valid(c),"invalid environment timeline or weather profile");
    p.assigned=true;return 0;
}
assets::AssetError decode(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out){
    if(!in.bytes||!in.size||in.size>source_limit||!arena||!out)return {assets::ASSET_DECODE,0};
    auto *c=static_cast<EnvironmentConfig *>(assets::asset_allocate(arena,sizeof(EnvironmentConfig),alignof(EnvironmentConfig)));
    if(!c)return {assets::asset_allocation_status(arena),0};
    *c={};Parse p{arena,c,false};char error[256]{};
    auto *vm=script::script_create({8*1024*1024,source_limit,1000000},error,sizeof(error));
    const bool ok=vm&&script::script_register(vm,nullptr,"environment_config",parse,&p,error,sizeof(error))==script::SCRIPT_OK&&
        script::script_load(vm,in.path,reinterpret_cast<const char *>(in.bytes),in.size,error,sizeof(error))==script::SCRIPT_OK&&p.assigned;
    script::script_destroy(vm);
    if(!ok){fprintf(stderr,"Environment config: %s\n",error);return {assets::ASSET_DECODE,0};}
    *out=c;return {assets::ASSET_OK,0};
}
}
assets::AssetLoader environment_config_loader(){return {decode,nullptr,nullptr,nullptr};}
}
