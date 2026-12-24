#include "content/seeded_hydrology.hpp"
#include "content/map_seed.hpp"
#include "content/seeded_map_random.hpp"
#include "content/lua_read.hpp"
namespace veingine::examples::veinbash {
namespace {
using lua_read::require;
using lua_read::integer;
using lua_read::number;
double clamp01(double x){return fmax(0.,fmin(1.,x));}
double smooth01(double x){const double t=clamp01(x);return t*t*(3.-2.*t);}
double river_noise(const SeededRiver &r,uint32_t seed,uint32_t z,uint32_t stream){
    const uint32_t a=z/r.period,phase=z%r.period;
    const int32_t n0=int32_t(map_random::sample(seed,0,a,stream)>>16)-32768;
    const int32_t n1=int32_t(map_random::sample(seed,0,a+1,stream)>>16)-32768;
    return (double(n0)*(r.period-phase)+double(n1)*phase)/r.period/32768.;
}
double center_at(const SeededRiver &r,uint32_t seed,uint32_t z){
    // Linear interpolation between integer seed samples; taper to a perfectly
    // straight reach through the crossing and its immediate boundary cells.
    const double n=river_noise(r,seed,z,UINT32_C(0x71a1));
    const double taper=r.natural?smooth01((fabs(double(z)-r.crossing)-r.lane/2-1.)/r.transition):
        clamp01((fabs(double(z)-r.crossing)-r.lane/2-2.)/r.fade);
    return double(r.center)+r.meander*n*taper;
}
void cross_section(const SeededRiver &r,uint32_t seed,uint32_t z,double &wet,double &outer){
    outer=r.span/2;wet=outer-r.bank;
    if(r.natural){
        const double t=smooth01((fabs(double(z)-r.crossing)-r.lane/2-1.)/r.transition);
        const double outside=r.natural_half+r.width_variation*river_noise(r,seed,z,UINT32_C(0x71a2));
        wet=(outer-.5)*(1.-t)+outside*t;
        outer=wet+.5*(1.-t)+r.natural_bank*t;
    }
}
void set_number(lua_State *l,int table,const char *name,double value){lua_pushnumber(l,value);lua_setfield(l,table,name);}
}
void seeded_river_read(lua_State *l,int table,uint32_t version,uint32_t cols,uint32_t rows,float size,float relief,float gradient,float path_width,SeededRiver *out){
    lua_read::field(l,table,"river");
    if(version==map_generation_version){require(l,lua_isnil(l,-1),"dry generator does not accept river parameters");lua_pop(l,1);return;}
    const int t=lua_gettop(l);
    lua_read::keys(l,t,{"center_x","crossing_z","span_cells","lane_cells","bank_cells","meander_cells","period_cells","fade_cells","water_level","bed_depth","deck_height","natural_half_cells","natural_bank_cells","width_variation_cells","transition_cells"});
    SeededRiver r{};r.enabled=true;r.natural=map_generation_natural(version);
    r.center=uint32_t(integer(l,t,"center_x",1,cols-1));r.crossing=uint32_t(integer(l,t,"crossing_z",1,rows-1));
    r.span=uint32_t(integer(l,t,"span_cells",4,cols-1));r.lane=uint32_t(integer(l,t,"lane_cells",2,rows-1));
    require(l,!(r.span%2)&&!(r.lane%2),"river bridge span and lane must be even grid extents");
    r.bank=uint32_t(integer(l,t,"bank_cells",1,r.span/2-1));
    r.meander=uint32_t(integer(l,t,"meander_cells",0,cols-1));
    r.period=uint32_t(integer(l,t,"period_cells",1,rows));
    r.fade=uint32_t(integer(l,t,"fade_cells",1,cols-1));
    r.water=float(number(l,t,"water_level",-FLT_MAX,FLT_MAX));
    r.depth=float(number(l,t,"bed_depth",FLT_MIN,FLT_MAX));
    r.deck=float(number(l,t,"deck_height",-FLT_MAX,FLT_MAX));
    if(r.natural){
        r.natural_half=float(number(l,t,"natural_half_cells",.5,double(cols)));
        r.natural_bank=float(number(l,t,"natural_bank_cells",1,double(cols)));
        r.width_variation=float(number(l,t,"width_variation_cells",0,double(r.natural_half)-.5));
        r.transition=uint32_t(integer(l,t,"transition_cells",2,rows));
    }else{
        const char *const natural_fields[]{"natural_half_cells","natural_bank_cells","width_variation_cells","transition_cells"};
        for(const auto key:natural_fields){lua_read::field(l,t,key);require(l,lua_isnil(l,-1),"v2 river does not accept natural profile fields");lua_pop(l,1);}
    }
    const double outer=r.natural?fmax(r.span/2,double(r.natural_half)+r.natural_bank+r.width_variation):r.span/2;
    const uint64_t approach=uint64_t(ceil(outer))+r.meander+r.fade+1;
    const bool elevation=r.natural?r.water<0&&r.deck>r.water&&double(r.deck)-r.water<double(size)*gradient:
        r.water<-relief&&r.deck>=r.water&&double(r.deck)-r.water>double(r.bank)*size*gradient;
    require(l,elevation&&
        double(r.deck)-r.water<FLT_MAX&&double(r.water)-r.depth>=-FLT_MAX&&
        approach<r.center&&approach<cols-r.center&&r.lane/2+2<r.crossing&&r.lane/2+2<rows-r.crossing&&path_width<=double(r.lane)*size,
        "river bank/deck/approach dimensions cannot satisfy physical crossing");
    r.approach=uint32_t(approach);*out=r;lua_pop(l,1);
}
double seeded_river_height(const SeededRiver &r,uint32_t seed,uint32_t x,uint32_t z,double dry){
    if(!r.enabled)return dry;
    const double distance=fabs(double(x)-center_at(r,seed,z));
    double half{},wet{};cross_section(r,seed,z,wet,half);
    if(distance<=wet)return double(r.water)-double(r.depth)*(1.-distance/wet);
    if(distance<half)return double(r.water)+(double(r.deck)-r.water)*(distance-wet)/(half-wet);
    const double fade=r.natural?smooth01((distance-half)/r.fade):clamp01((distance-half)/r.fade);
    return double(r.deck)+(dry-r.deck)*fade;
}
uint16_t seeded_river_moisture(const SeededRiver &r,uint32_t seed,uint32_t x,uint32_t z){
    if(!r.enabled)return 0;
    double wet{},outer{};cross_section(r,seed,z,wet,outer);
    const double d=fabs(double(x)-center_at(r,seed,z));
    return uint16_t(lround((1.-smooth01((d-wet)/(outer-wet+r.fade)))*65535.));
}
bool seeded_river_near_bank(const SeededRiver &r,uint32_t seed,uint32_t x,uint32_t z,float band){
    if(!r.enabled)return false;
    double wet{},outer{};cross_section(r,seed,z,wet,outer);
    const double d=fabs(double(x)-center_at(r,seed,z));
    return d>=wet-1&&d<=outer+band;
}
bool seeded_river_slot_clear(const SeededRiver &r,uint32_t x,uint32_t slot){
    // The full placement slot lies outside every possible bank. This
    // conservative envelope avoids submerged/bridge placement altogether.
    const double outer=r.natural?fmax(r.span/2,double(r.natural_half)+r.natural_bank+r.width_variation):r.span/2;
    return !r.enabled||fabs(double(x)-r.center)>outer+r.meander+double(slot)*.5+1;
}
void seeded_river_emit(lua_State *l,int map,const SeededRiver &r,uint16_t cost){
    set_number(l,map,"water_level",r.water);lua_createtable(l,1,0);const int bridges=lua_gettop(l);
    lua_createtable(l,0,7);const int b=lua_gettop(l);
    set_number(l,b,"x0",r.center-r.span/2);set_number(l,b,"x1",r.center+r.span/2);
    set_number(l,b,"z0",r.crossing-r.lane/2);set_number(l,b,"z1",r.crossing+r.lane/2);
    set_number(l,b,"height",r.deck);set_number(l,b,"cost",cost);lua_pushboolean(l,1);lua_setfield(l,b,"along_x");
    lua_rawseti(l,bridges,1);lua_setfield(l,map,"bridges");
}
}
