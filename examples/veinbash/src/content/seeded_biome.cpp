#include "content/seeded_biome.hpp"
#include "content/content.hpp"
#include "content/lua_read.hpp"
#include "content/seeded_map_random.hpp"
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using lua_read::require;
using lua_read::integer;
using lua_read::field;
using lua_read::array;
using lua_read::keys;
constexpr uint32_t unit=65535;
struct Habitat {uint16_t min,max,fade;};
uint32_t range_weight(Habitat r,uint32_t v){
    if(v>=r.min&&v<=r.max)return unit;
    const uint32_t d=v<r.min?r.min-v:v-r.max;
    return d>=r.fade?0:uint32_t(uint64_t(r.fade-d)*unit/r.fade);
}
uint32_t multiply(uint32_t a,uint32_t b){return uint32_t(uint64_t(a)*b/unit);}
uint32_t clamp_unit(int64_t v){return v<0?0:v>unit?unit:uint32_t(v);}
uint32_t entry(lua_State *l,int table,uint32_t index,uint32_t max){
    lua_rawgeti(l,table,int(index+1));const double value=lua_tonumber(l,-1);
    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(value)&&value>=0&&value<=max&&floor(value)==value,"biome array value");
    lua_pop(l,1);return uint32_t(value);
}
Habitat habitat(lua_State *l,int table,const char *name){
    require(l,array(l,table,name,3)==3,"biome habitat range needs min,max,fade");
    const int t=lua_gettop(l);const uint32_t lo=entry(l,t,0,unit),hi=entry(l,t,1,unit),fade=entry(l,t,2,unit);
    require(l,lo<=hi,"biome habitat inverted");lua_pop(l,1);
    return {uint16_t(lo),uint16_t(hi),uint16_t(fade)};
}
uint32_t read_weights(lua_State *l,int table,const char *name,uint16_t *dst,uint32_t count){
    require(l,array(l,table,name,count)==count,"biome template weights must match template array");
    const int t=lua_gettop(l);uint64_t total=0;
    for(uint32_t i=0;i<count;++i){dst[i]=uint16_t(entry(l,t,i,unit));total+=dst[i];}
    require(l,total<=UINT32_MAX,"biome template weight overflow");lua_pop(l,1);return uint32_t(total);
}
uint32_t selection(uint32_t random,uint32_t total){return uint32_t(uint64_t(random)*total>>32);}
}
struct BiomeProfile {
    Habitat moisture,temperature,elevation;
    uint8_t layers[4],vegetation_density,cover_density;
    uint16_t weight;
    uint32_t vegetation_total,cover_total;
};
SeededBiome seeded_biome_build(lua_State *l,int table,const ContentLimits &limits,uint32_t seed,
                               uint32_t cols,uint32_t rows,uint32_t vegetation_count,uint32_t cover_count,
                               BiomeClimateSample climate,const void *context){
    keys(l,table,{"moisture_cells","temperature_cells","temperature_lapse","shore_moisture_bonus","surface_strength","profiles"});
    const uint32_t extent=cols>rows?cols:rows;
    const uint32_t moisture_period=uint32_t(integer(l,table,"moisture_cells",1,extent));
    const uint32_t temperature_period=uint32_t(integer(l,table,"temperature_cells",1,extent));
    const uint32_t lapse=uint32_t(integer(l,table,"temperature_lapse",0,unit));
    const uint32_t shore_bonus=uint32_t(integer(l,table,"shore_moisture_bonus",0,unit));
    const uint8_t strength=uint8_t(integer(l,table,"surface_strength",1,255));
    const uint32_t count=array(l,table,"profiles",limits.max_entries<UINT16_MAX?limits.max_entries:UINT16_MAX);
    const int profiles_table=lua_gettop(l);
    const uint64_t cells=uint64_t(cols)*rows,weights_per_profile=uint64_t(vegetation_count)+cover_count;
    require(l,count&&cells&&cells<=UINT32_MAX&&weights_per_profile&&weights_per_profile<=UINT32_MAX&&
        weights_per_profile<=SIZE_MAX/sizeof(uint16_t)/count&&cells<=SIZE_MAX/sizeof(BiomeCell)&&
        cells<=uint64_t(limits.instruction_budget)/(uint64_t(count)*2+1),"biome generation budget");
    require(l,lua_checkstack(l,16)!=0,"biome Lua stack budget");
    const uint64_t weight_bytes=weights_per_profile*count*sizeof(uint16_t);
    const uint64_t profile_bytes=uint64_t(count)*sizeof(BiomeProfile);
    const uint64_t cell_bytes=cells*sizeof(BiomeCell);
    require(l,profile_bytes+weight_bytes+cell_bytes+cells*8+uint64_t(count)*sizeof(uint32_t)<=limits.lua_memory_bytes&&
              cells*4<=limits.max_host_bytes,"biome field storage budget");
    auto *profiles=static_cast<BiomeProfile *>(lua_newuserdata(l,size_t(profile_bytes)));
    auto *weights=static_cast<uint16_t *>(lua_newuserdata(l,size_t(weight_bytes)));
    auto *field_cells=static_cast<BiomeCell *>(lua_newuserdata(l,size_t(cell_bytes)));
    for(uint32_t p=0;p<count;++p){
        lua_rawgeti(l,profiles_table,int(p+1));const int t=lua_gettop(l);
        keys(l,t,{"moisture","temperature","elevation","layers","weight","vegetation_percent","groundcover_percent","vegetation_weights","groundcover_weights"});
        auto &q=profiles[p];q={};
        q.weight=uint16_t(integer(l,t,"weight",1,unit));
        q.moisture=habitat(l,t,"moisture");q.temperature=habitat(l,t,"temperature");q.elevation=habitat(l,t,"elevation");
        require(l,array(l,t,"layers",4)==4,"biome layer count");const int a=lua_gettop(l);uint32_t sum=0;
        for(uint32_t k=0;k<4;++k){q.layers[k]=uint8_t(entry(l,a,k,255));sum+=q.layers[k];}
        require(l,sum==255,"biome layer weights must sum to 255");lua_pop(l,1);
        q.vegetation_density=uint8_t(integer(l,t,"vegetation_percent",0,100));
        q.cover_density=uint8_t(integer(l,t,"groundcover_percent",0,100));
        auto *w=weights+size_t(p)*size_t(weights_per_profile);
        q.vegetation_total=read_weights(l,t,"vegetation_weights",w,vegetation_count);
        q.cover_total=read_weights(l,t,"groundcover_weights",w+vegetation_count,cover_count);
        require(l,(!q.vegetation_density||q.vegetation_total)&&(!q.cover_density||q.cover_total),"biome density lacks weighted templates");
        lua_pop(l,1);
    }
    // One small temporary suitability vector reused for every cell.
    auto *suitability=static_cast<uint32_t *>(lua_newuserdata(l,size_t(count)*sizeof(uint32_t)));
    for(uint32_t z=0;z<rows;++z)for(uint32_t x=0;x<cols;++x){
        const auto c=climate(context,x,z);
        const uint32_t moisture=clamp_unit(int64_t(map_random::noise(seed,x,z,moisture_period,0x42494f01u))+multiply(c.shore,shore_bonus));
        const uint32_t temperature=clamp_unit(int64_t(map_random::noise(seed,x,z,temperature_period,0x42494f02u))-multiply(c.elevation,lapse));
        uint32_t total=0;uint64_t layers[4]{};
        for(uint32_t p=0;p<count;++p){
            const auto &q=profiles[p];
            const uint32_t w=multiply(q.weight,multiply(multiply(range_weight(q.moisture,moisture),range_weight(q.temperature,temperature)),range_weight(q.elevation,c.elevation)));
            suitability[p]=w;total+=w;for(uint32_t k=0;k<4;++k)layers[k]+=uint64_t(w)*q.layers[k];
        }
        require(l,total,"biome profiles do not cover generated climate");
        const uint32_t pick=selection(map_random::sample(seed,x,z,0x42494f03u),total);
        uint32_t p=0,cumulative=suitability[0];while(p+1<count&&pick>=cumulative)cumulative+=suitability[++p];
        auto &cell=field_cells[x+z*cols];cell.profile=uint16_t(p);
        uint32_t sum=0,remainder[4]{};
        for(uint32_t k=0;k<4;++k){cell.surface[k]=uint8_t(layers[k]/total);sum+=cell.surface[k];remainder[k]=uint32_t(layers[k]%total);}
        for(;sum<255;++sum){uint32_t best=0;for(uint32_t k=1;k<4;++k)if(remainder[k]>remainder[best])best=k;
            ++cell.surface[best];remainder[best]=0;}
    }
    lua_pop(l,1); // temporary suitability only; Lua owns backing arrays until generator returns.
    return {profiles,weights,field_cells,cols,rows,count,vegetation_count,cover_count,strength};
}
void seeded_biome_emit_surface(lua_State *l,int map,const SeededBiome &b){
    const size_t count=size_t(b.columns)*b.rows;
    auto *bytes=static_cast<uint8_t *>(lua_newuserdata(l,count*4));
    for(size_t i=0;i<count;++i)memcpy(bytes+i*4,b.cells[i].surface,4);
    lua_pushlstring(l,reinterpret_cast<const char *>(bytes),count*4);lua_setfield(l,map,"biome_surface");lua_pop(l,1);
    lua_pushinteger(l,b.surface_strength);lua_setfield(l,map,"biome_strength");
}
bool seeded_biome_choose(const SeededBiome &b,uint32_t seed,uint32_t x,uint32_t z,bool ground,uint32_t *index){
    if(!index||x>=b.columns||z>=b.rows)return false;
    const uint32_t p=b.cells[x+z*b.columns].profile;const auto &q=b.profiles[p];
    const uint32_t density=ground?q.cover_density:q.vegetation_density,total=ground?q.cover_total:q.vegetation_total;
    if(!total||map_random::sample(seed,x,z,ground?0x42494f05u:0x42494f04u)%100>=density)return false;
    const uint32_t count=ground?b.cover_count:b.vegetation_count;
    const auto *w=b.weights+size_t(p)*(size_t(b.vegetation_count)+b.cover_count)+(ground?b.vegetation_count:0);
    uint32_t cumulative=0;const uint32_t pick=selection(map_random::sample(seed,x,z,ground?0x42494f07u:0x42494f06u),total);
    for(uint32_t i=0;i<count;++i){cumulative+=w[i];if(pick<cumulative){*index=i;return true;}}
    return false;
}
}
