#include "content/seeded_map.hpp"
#include "content/map_seed.hpp"
#include "content/seeded_map_random.hpp"
#include "content/seeded_hydrology.hpp"
#include "content/seeded_biome.hpp"
#include "content/lua_read.hpp"
#include <math.h>
#include <limits.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
using lua_read::require;
using lua_read::field;
using lua_read::integer;
using lua_read::number;
using lua_read::keys;
struct Site {uint32_t x,z;float wx,wz;};
struct Slot {uint32_t x,z,site,distance;bool used;};
struct Generator {
    uint32_t seed,version,columns,rows,clear,period,spacing,max_distance,terrace,terrace_fade;
    float size,relief,gradient,path_width;
    uint16_t cost,path_cost;
    uint32_t cover,variation,tree_clear,road_reserve,dry_margin;
    Site *sites;uint32_t site_count;
    SeededRiver river{};
};
using map_random::sample;
uint32_t difference(uint32_t a,uint32_t b){return a>b?a-b:b-a;}
uint32_t max2(uint32_t a,uint32_t b){return a>b?a:b;}
uint32_t min2(uint32_t a,uint32_t b){return a<b?a:b;}
uint32_t noise(const Generator &g,uint32_t x,uint32_t z,uint32_t stream){
    return map_random::noise(g.seed,x,z,g.period,stream);
}
float world_coordinate(uint32_t cell,uint32_t count,float size){return float((double(cell)+.5-double(count)*.5)*size);}
double generated_height(const Generator &g,uint32_t x,uint32_t z){
        uint32_t fade=g.period,nearest=UINT32_MAX;
        for(uint32_t s=0;s<g.site_count;++s){
            const auto &site=g.sites[s];const uint32_t d=max2(difference(x,site.x),difference(z,site.z));
            fade=min2(fade,d>g.clear?d-g.clear:0);nearest=min2(nearest,d);
        }
        const int32_t h=int32_t(noise(g,x,z,1))-32768;
        const double metres=map_generation_natural(g.version)?double(h+32768)*double(g.relief)/65535.*double(fade)/g.period:
            double(h)*double(g.relief)/32768.*double(fade)/g.period;
        double height=seeded_river_height(g.river,g.seed,x,z,metres);
        if(map_generation_natural(g.version)){
            const double t=fmax(0.,fmin(1.,(double(nearest)-g.terrace)/g.terrace_fade));
            height=metres+(height-metres)*t*t*(3.-2.*t);
        }
    return height;
}
BiomeClimate biome_climate(const void *opaque,uint32_t x,uint32_t z){
    const auto &g=*static_cast<const Generator *>(opaque);
    const float h[]{float(generated_height(g,x,z)),float(generated_height(g,x+1,z)),
                    float(generated_height(g,x,z+1)),float(generated_height(g,x+1,z+1))};
    const double mean=(double(h[0])+h[1]+h[2]+h[3])*.25;
    const auto elevation=g.relief>0?uint16_t(lround(fmax(0.,fmin(1.,mean/g.relief))*65535.)):uint16_t(0);
    return {elevation,seeded_river_moisture(g.river,g.seed,x,z)};
}
bool generated_dry_cell(const Generator &g,uint32_t x,uint32_t z){
    if(x>=g.columns||z>=g.rows)return false;
    const float h[]{float(generated_height(g,x,z)),float(generated_height(g,x+1,z)),
                    float(generated_height(g,x,z+1)),float(generated_height(g,x+1,z+1))};
    const uint16_t cost=1;
    const TerrainDefinition cell{1,1,g.size,&cost,h,g.gradient,g.river.enabled,g.river.water};
    return terrain_cell_walkable(cell,0)&&!terrain_cell_flooded(cell,0);
}
bool generated_dry_slot(const Generator &g,uint32_t x,uint32_t z){
    const uint32_t half=g.dry_margin;
    if(x<half||z<half||uint64_t(x)+half>g.columns||uint64_t(z)+half>g.rows)return false;
    for(uint32_t row=z-half;row<z+half;++row)
        for(uint32_t col=x-half;col<x+half;++col)if(!generated_dry_cell(g,col,row))return false;
    return true;
}
struct Road {double ax,az,bx,bz;};
uint32_t road_count(const Generator &g){return g.river.enabled?g.site_count+1:g.site_count-1;}
Road road(const Generator &g,uint32_t index){
    if(!g.river.enabled){const auto &a=g.sites[index],&b=g.sites[index+1];return {a.wx,a.wz,b.wx,b.wz};}
    const auto &r=g.river;
    const auto world=[&](uint32_t position,uint32_t extent){return (double(position)-double(extent)*.5)*g.size;};
    const double left=world(r.center-r.approach,g.columns),right=world(r.center+r.approach,g.columns),z=world(r.crossing,g.rows);
    if(index==g.site_count)return {left,z,right,z};
    const auto &site=g.sites[index];return {site.wx,site.wz,site.x<r.center?left:right,z};
}
bool road_clear(const Generator &g,uint32_t x,uint32_t z,uint32_t spacing){
    const double px=world_coordinate(x,g.columns,g.size)-g.size*.5,pz=world_coordinate(z,g.rows,g.size)-g.size*.5;
    const double margin=(double(g.path_width)+double(spacing)*g.size*sqrt(2.))*0.5;
    for(uint32_t i=0;i<road_count(g);++i){
        const auto p=road(g,i);
        const double dx=p.bx-p.ax,dz=p.bz-p.az;
        const double ox=px-p.ax,oz=pz-p.az;
        const double length=dx*dx+dz*dz;
        const double t=length?fmax(0.,fmin(1.,(ox*dx+oz*dz)/length)):0;
        const double rx=ox-t*dx,rz=oz-t*dz;
        if(rx*rx+rz*rz<margin*margin)return false;
    }
    return true;
}
void set_number(lua_State *l,int table,const char *name,double value){lua_pushnumber(l,value);lua_setfield(l,table,name);}
void emit_object(lua_State *l,int table,int templates,uint32_t index,const Generator &g,Slot &slot,uint32_t row){
    lua_rawgeti(l,templates,int(index+1));const int t=lua_gettop(l);
    lua_createtable(l,0,6);const int object=lua_gettop(l);
    // Keep template fields unmodified; final ordinary map parser validates
    // names, native prefab composition, harvest and actual shape.
    lua_pushnil(l);
    while(lua_next(l,t)){
        lua_pushvalue(l,-2);lua_pushvalue(l,-2);lua_rawset(l,object);lua_pop(l,1);
    }
    set_number(l,object,"x",world_coordinate(slot.x,g.columns,g.size)-g.size*.5);
    set_number(l,object,"z",world_coordinate(slot.z,g.rows,g.size)-g.size*.5);
    lua_rawseti(l,table,int(row));lua_pop(l,1);slot.used=true;
}
int generate(lua_State *l){
    const auto &limits=*static_cast<const ContentLimits *>(lua_touserdata(l,lua_upvalueindex(1)));
    require(l,!lua_toboolean(l,lua_upvalueindex(2)),"one generated map per scenario");
    lua_pushboolean(l,1);lua_replace(l,lua_upvalueindex(2));
    require(l,lua_gettop(l)==1&&lua_istable(l,1),"seeded_map requires one author table");
    const char *const allowed[]{"seed","columns","rows","cell_size","max_gradient","relief","noise_cells",
        "clearing_cells","slot_cells","resource_radius_cells","terrain_cost","path_width","path_cost",
        "vegetation_percent","starts","resource_templates","vegetation_templates","version","river","groundcover","terrace_cells","terrace_fade_cells","biome_variation_percent","tree_clear_cells","road_reserve_cells","shore_tree_margin_cells","biomes"};
    keys(l,1,allowed);
    Generator g{};
    field(l,1,"version");g.version=lua_isnil(l,-1)?map_generation_version:uint32_t(integer(l,1,"version",map_generation_version,map_generation_biome_version));lua_pop(l,1);
    g.seed=uint32_t(integer(l,1,"seed",0,UINT32_MAX));
    g.columns=uint32_t(integer(l,1,"columns",1,INT_MAX));
    g.rows=uint32_t(integer(l,1,"rows",1,INT_MAX));
    g.size=float(number(l,1,"cell_size",FLT_MIN,FLT_MAX));
    g.gradient=float(number(l,1,"max_gradient",FLT_MIN,FLT_MAX));
    g.relief=float(number(l,1,"relief",0,FLT_MAX));
    g.period=uint32_t(integer(l,1,"noise_cells",1,max2(g.columns,g.rows)));
    g.clear=uint32_t(integer(l,1,"clearing_cells",1,min2(g.columns,g.rows)));
    if(map_generation_natural(g.version)){
        g.terrace=uint32_t(integer(l,1,"terrace_cells",1,g.clear));
        g.terrace_fade=uint32_t(integer(l,1,"terrace_fade_cells",1,g.clear));
        if(g.version<map_generation_biome_version)g.variation=uint32_t(integer(l,1,"biome_variation_percent",0,100));
        else{field(l,1,"biome_variation_percent");require(l,lua_isnil(l,-1),"V5 uses authored biome profiles");lua_pop(l,1);}
    }else{
        const char *const fields[]{"terrace_cells","terrace_fade_cells","biome_variation_percent","tree_clear_cells","road_reserve_cells","shore_tree_margin_cells"};
        for(const auto key:fields){field(l,1,key);require(l,lua_isnil(l,-1),"legacy map generator does not accept terrace parameters");lua_pop(l,1);}
    }
    g.spacing=uint32_t(integer(l,1,"slot_cells",3,min2(g.columns,g.rows)));
    g.tree_clear=g.clear;g.road_reserve=g.spacing;
    if(g.version>=map_generation_cluster_version){
        g.tree_clear=uint32_t(integer(l,1,"tree_clear_cells",1,g.clear));
        g.road_reserve=uint32_t(integer(l,1,"road_reserve_cells",1,g.spacing));
        g.dry_margin=uint32_t(integer(l,1,"shore_tree_margin_cells",(g.spacing+1)/2,min2(g.columns,g.rows)/2));
    }else{
        const char *const fields[]{"tree_clear_cells","road_reserve_cells","shore_tree_margin_cells"};
        for(const auto key:fields){field(l,1,key);require(l,lua_isnil(l,-1),"legacy map generator does not accept cluster reservation");lua_pop(l,1);}
    }
    g.max_distance=uint32_t(integer(l,1,"resource_radius_cells",g.clear,max2(g.columns,g.rows)));
    g.cost=uint16_t(integer(l,1,"terrain_cost",1,UINT16_MAX));
    g.path_cost=uint16_t(integer(l,1,"path_cost",1,g.cost));
    g.path_width=float(number(l,1,"path_width",FLT_MIN,FLT_MAX));
    if(g.version<map_generation_biome_version)g.cover=uint32_t(integer(l,1,"vegetation_percent",0,100));
    else{field(l,1,"vegetation_percent");require(l,lua_isnil(l,-1),"V5 uses authored vegetation density");lua_pop(l,1);}
    uint32_t count{},vertices{};
    const TerrainDefinition extent{g.columns,g.rows,g.size,nullptr};
    require(l,terrain_dimensions(g.columns,g.rows,g.size,&count,nullptr,nullptr)&&terrain_vertex_count(extent,&vertices)&&
        count<=uint32_t(INT_MAX)&&vertices<=uint32_t(INT_MAX)&&
        uint64_t(count)*sizeof(uint16_t)+uint64_t(vertices)*sizeof(float)<=limits.max_host_bytes,
        "seeded map extent/storage budget exceeded");
    seeded_river_read(l,1,g.version,g.columns,g.rows,g.size,g.relief,g.gradient,g.path_width,&g.river);
    g.site_count=lua_read::array(l,1,"starts",limits.max_entries);const int starts=lua_gettop(l);
    require(l,g.site_count&&uint64_t(vertices)*(g.site_count+1)<=uint64_t(limits.instruction_budget),
        "seeded map generation work budget exceeded");
    g.sites=static_cast<Site *>(lua_newuserdata(l,size_t(g.site_count)*sizeof(Site)));
    for(uint32_t i=0;i<g.site_count;++i){
        lua_rawgeti(l,starts,int(i+1));const int s=lua_gettop(l);require(l,lua_istable(l,s),"seeded start table");
        const double wx=number(l,s,"x"),wz=number(l,s,"z");
        const double x=wx/g.size+double(g.columns)*.5,z=wz/g.size+double(g.rows)*.5;
        require(l,x>=g.clear&&z>=g.clear&&x<double(g.columns)-g.clear&&z<double(g.rows)-g.clear,
            "seeded start lacks authored clearing margin");
        g.sites[i]={uint32_t(x),uint32_t(z),float(wx),float(wz)};
        for(uint32_t j=0;j<i;++j)
            require(l,max2(difference(g.sites[i].x,g.sites[j].x),difference(g.sites[i].z,g.sites[j].z))>uint64_t(g.clear)*2,
                "seeded start clearings overlap");
        lua_pop(l,1);
    }
    if(g.river.enabled){
        bool left=false,right=false;
        for(uint32_t i=0;i<g.site_count;++i){
            const auto &site=g.sites[i];
            require(l,difference(site.x,g.river.center)>g.river.span/2+g.river.meander+g.spacing/2,
                "generated river intersects a reserved starting region");
            if(map_generation_natural(g.version))
                require(l,seeded_river_slot_clear(g.river,site.x,2*(g.terrace+g.terrace_fade)),"settlement terrace overlaps natural floodplain");
            left|=site.x<g.river.center;right|=site.x>g.river.center;
        }
        require(l,left&&right,"river scenario needs authored starts on both banks");
    }
    const uint32_t resources=lua_read::array(l,1,"resource_templates",limits.max_entries);const int rs=lua_gettop(l);
    const uint32_t vegetation=lua_read::array(l,1,"vegetation_templates",limits.max_entries);const int vs=lua_gettop(l);
    require(l,resources&&(!g.cover||vegetation),"seeded map requires resource templates and enabled vegetation templates");
    for(uint32_t i=0;i<resources;++i){lua_rawgeti(l,rs,int(i+1));require(l,lua_istable(l,-1),"resource template table");
        field(l,lua_gettop(l),"harvest");require(l,lua_istable(l,-1),"resource template must have harvest");lua_pop(l,2);}
    for(uint32_t i=0;i<vegetation;++i){lua_rawgeti(l,vs,int(i+1));require(l,lua_istable(l,-1),"vegetation template table");
        if(g.version==map_generation_biome_version){field(l,lua_gettop(l),"harvest");require(l,lua_istable(l,-1),"biome vegetation must be finite harvest");lua_pop(l,1);}
        lua_pop(l,1);}
    uint32_t cover_step=0,cover_percent=0,cover_clear=0,cover_count=0,shore_percent=0,cluster_variation=0;float shore_band=0;int cover_templates=0;
    field(l,1,"groundcover");
    if(map_generation_natural(g.version)){
        const int c=lua_gettop(l);keys(l,c,{"step_cells","clear_cells","density_percent","templates","shore_density_percent","shore_band_cells","cluster_variation_percent"});
        cover_step=uint32_t(integer(l,c,"step_cells",1,min2(g.columns,g.rows)));
        cover_clear=uint32_t(integer(l,c,"clear_cells",1,g.clear));
        if(g.version<map_generation_biome_version)cover_percent=uint32_t(integer(l,c,"density_percent",0,100));
        else{field(l,c,"density_percent");require(l,lua_isnil(l,-1),"V5 uses authored groundcover density");lua_pop(l,1);}
        if(g.version==map_generation_cluster_version){
            shore_percent=uint32_t(integer(l,c,"shore_density_percent",0,100));
            shore_band=float(number(l,c,"shore_band_cells",0,double(g.spacing)*2));
            cluster_variation=uint32_t(integer(l,c,"cluster_variation_percent",0,100));
        }else{
            const char *const fields[]{"shore_density_percent","shore_band_cells","cluster_variation_percent"};
            for(const auto key:fields){field(l,c,key);require(l,lua_isnil(l,-1),"legacy groundcover does not accept cluster fields");lua_pop(l,1);}
        }
        cover_count=lua_read::array(l,c,"templates",limits.max_entries);cover_templates=lua_gettop(l);
        require(l,(!cover_percent&&!shore_percent)||cover_count,"enabled groundcover needs templates");
        for(uint32_t i=0;i<cover_count;++i){lua_rawgeti(l,cover_templates,int(i+1));require(l,lua_istable(l,-1),"groundcover template table");
            if(g.version==map_generation_biome_version){field(l,lua_gettop(l),"harvest");require(l,lua_istable(l,-1),"biome groundcover must be finite harvest");lua_pop(l,1);}
            lua_pop(l,1);}
    }else{require(l,lua_isnil(l,-1),"legacy map generator does not accept groundcover");lua_pop(l,1);}
    const uint64_t nslots=uint64_t(g.columns/g.spacing)*(g.rows/g.spacing);
    const uint64_t work_per_slot=uint64_t(g.site_count)*(resources+2)+3;
    require(l,nslots<=uint32_t(INT_MAX)&&nslots<=SIZE_MAX/sizeof(Slot)&&
        uint64_t(resources)*g.site_count<=nslots&&nslots<=limits.max_entries&&
        nslots<=uint64_t(limits.instruction_budget)/work_per_slot,
        "seeded placement budget or requested resources exceeds available slots");
    if(g.version>=map_generation_cluster_version){
        const uint64_t area=uint64_t(g.dry_margin)*2;
        require(l,area<=UINT32_MAX&&double(nslots)*area*area*4*(g.site_count+1)<=double(limits.instruction_budget)*8,
                "cluster physical placement work budget");
    }
    auto *slots=static_cast<Slot *>(lua_newuserdata(l,size_t(nslots)*sizeof(Slot)));
    uint32_t used=0;
    for(uint32_t z=0;z+g.spacing<=g.rows;z+=g.spacing)
        for(uint32_t x=0;x+g.spacing<=g.columns;x+=g.spacing){
            Slot s{x+g.spacing/2,z+g.spacing/2,0,UINT32_MAX,false};
            for(uint32_t i=0;i<g.site_count;++i){
                const uint32_t dist=max2(difference(s.x,g.sites[i].x),difference(s.z,g.sites[i].z));
                if(dist<s.distance){s.distance=dist;s.site=i;}
            }
            if(s.distance>uint64_t(g.tree_clear)+(g.spacing+1)/2&&road_clear(g,s.x,s.z,g.road_reserve)&&
                (g.version>=map_generation_cluster_version?generated_dry_slot(g,s.x,s.z):seeded_river_slot_clear(g.river,s.x,g.spacing)))slots[used++]=s;
        }
    SeededBiome biome{};field(l,1,"biomes");
    if(g.version==map_generation_biome_version){
        require(l,uint64_t(count)*(g.site_count+1)*4<=uint64_t(limits.instruction_budget)*8,"biome climate work budget");
        biome=seeded_biome_build(l,lua_gettop(l),limits,g.seed,g.columns,g.rows,vegetation,cover_count,biome_climate,&g);
    }else{require(l,lua_isnil(l,-1),"legacy map generator does not accept biomes");lua_pop(l,1);}
    lua_createtable(l,0,10);const int map=lua_gettop(l);
    if(biome.cells)seeded_biome_emit_surface(l,map,biome);
    set_number(l,map,"columns",g.columns);set_number(l,map,"rows",g.rows);
    set_number(l,map,"cell_size",g.size);set_number(l,map,"max_gradient",g.gradient);
    lua_pushvalue(l,starts);lua_setfield(l,map,"starts");
    lua_createtable(l,0,3); // versioned generation metadata, validated by the content loader
    set_number(l,lua_gettop(l),"version",g.version);set_number(l,lua_gettop(l),"seed",g.seed);
    set_number(l,lua_gettop(l),"slot_cells",g.spacing);lua_setfield(l,map,"generation");
    lua_createtable(l,int(count),0);const int costs=lua_gettop(l);
    for(uint32_t i=0;i<count;++i){lua_pushinteger(l,g.cost);lua_rawseti(l,costs,int(i+1));}
    lua_setfield(l,map,"costs");
    lua_createtable(l,int(vertices),0);const int heights=lua_gettop(l);
    uint32_t v=0;
    for(uint32_t z=0;z<=g.rows;++z)for(uint32_t x=0;x<=g.columns;++x){
        lua_pushnumber(l,generated_height(g,x,z));lua_rawseti(l,heights,int(++v));
    }
    lua_setfield(l,map,"heights");
    if(g.river.enabled)seeded_river_emit(l,map,g.river,g.path_cost);
    lua_createtable(l,int(road_count(g)),0);const int paths=lua_gettop(l);
    for(uint32_t i=0;i<road_count(g);++i){
        lua_createtable(l,0,6);const int p=lua_gettop(l);
        const auto r=road(g,i);
        set_number(l,p,"x0",r.ax);set_number(l,p,"z0",r.az);
        set_number(l,p,"x1",r.bx);set_number(l,p,"z1",r.bz);
        set_number(l,p,"width",g.path_width);set_number(l,p,"cost",g.path_cost);
        lua_rawseti(l,paths,int(i+1));
    }
    lua_setfield(l,map,"paths");
    lua_createtable(l,int(used),0);const int objects=lua_gettop(l);
    uint32_t placed=0;
    for(uint32_t s=0;s<g.site_count;++s)
        for(uint32_t r=0;r<resources;++r){
            uint32_t best=UINT32_MAX,dist=UINT32_MAX,rank=UINT32_MAX;
            for(uint32_t i=0;i<used;++i){
                const auto &p=slots[i];if(p.used||p.site!=s||p.distance>g.max_distance)continue;
                const uint32_t key=sample(g.seed,p.x,p.z,r+2);
                if(best==UINT32_MAX||p.distance<dist||(p.distance==dist&&key<rank)){
                    best=i;dist=p.distance;rank=key;
                }
            }
            require(l,best!=UINT32_MAX,"seeded start lacks accessible resource slots in authored radius");
            emit_object(l,objects,rs,r,g,slots[best],++placed);
        }
    for(uint32_t i=0;i<used&&vegetation;++i){
        auto &slot=slots[i];
        if(slot.used)continue;
        if(biome.cells){
            uint32_t t{};if(seeded_biome_choose(biome,g.seed,slot.x,slot.z,false,&t))emit_object(l,objects,vs,t,g,slot,++placed);
            continue;
        }
        if(sample(g.seed,slot.x,slot.z,UINT32_C(0x1234))%100>=g.cover)continue;
        // A coarse field creates wooded patches rather than a uniform species
        // draw; individual positions stay in separate physical slots.
        uint32_t biome=noise(g,slot.x,slot.z,UINT32_C(0x5678));
        if(map_generation_natural(g.version))
            biome=(biome*(100-g.variation)+(sample(g.seed,slot.x,slot.z,UINT32_C(0x5679))>>16)*g.variation)/100;
        const uint32_t t=uint32_t(uint64_t(biome)*vegetation/65536);
        emit_object(l,objects,vs,t,g,slot,++placed);
    }
    if(map_generation_natural(g.version)){
        field(l,map,"generation");set_number(l,lua_gettop(l),"groundcover_first",placed);lua_pop(l,1);
        // Temporary generator exclusion raster. The final ordinary objects
        // retain actual finite quantities; no runtime decorative map overlay.
        auto *covered=static_cast<uint8_t *>(lua_newuserdata(l,count));memset(covered,0,count);
        const uint32_t margin=(g.spacing+1)/2;
        for(uint32_t i=0;i<used;++i)if(slots[i].used){
            const auto &p=slots[i];
            for(uint32_t z=p.z>margin?p.z-margin:0;z<=min2(g.rows-1,p.z+margin);++z)
                for(uint32_t x=p.x>margin?p.x-margin:0;x<=min2(g.columns-1,p.x+margin);++x)covered[x+z*g.columns]=1;
        }
        const uint64_t candidates=uint64_t(g.columns/cover_step)*(g.rows/cover_step);
        const uint64_t work=g.version>=map_generation_cluster_version?(uint64_t(g.site_count)+1)*8+1:uint64_t(g.site_count)*2+1;
        require(l,candidates<=uint64_t(limits.instruction_budget)/work,"groundcover placement budget");
        for(uint32_t z=0;cover_count&&z+cover_step<=g.rows;z+=cover_step)
            for(uint32_t x=0;x+cover_step<=g.columns;x+=cover_step){
                Slot q{x+cover_step/2,z+cover_step/2,0,UINT32_MAX,false};
                if(covered[q.x+q.z*g.columns]||!road_clear(g,q.x,q.z,cover_step))continue;
                uint32_t density=cover_percent;
                if(g.version>=map_generation_cluster_version){
                    if(!biome.cells){
                        if(seeded_river_near_bank(g.river,g.seed,q.x,q.z,shore_band))density=shore_percent;
                        const int32_t variation=(int32_t(noise(g,q.x,q.z,UINT32_C(0x9193)))-32768)*int32_t(cluster_variation)/32768;
                        density=uint32_t(fmax(0.,fmin(100.,double(density)+variation)));
                    }
                    // The resource has no physical footprint, but the actual
                    // source cell must be dry and slope-traversable.
                    if(!generated_dry_cell(g,q.x,q.z))continue;
                }else if(!seeded_river_slot_clear(g.river,q.x,cover_step))continue;
                uint32_t t{};
                if(biome.cells){
                    if(!seeded_biome_choose(biome,g.seed,q.x,q.z,true,&t))continue;
                }else{
                    if(sample(g.seed,q.x,q.z,UINT32_C(0x9191))%100>=density)continue;
                    t=sample(g.seed,q.x,q.z,UINT32_C(0x9292))%cover_count;
                }
                for(uint32_t i=0;i<g.site_count;++i)q.distance=min2(q.distance,max2(difference(q.x,g.sites[i].x),difference(q.z,g.sites[i].z)));
                if(q.distance<=uint64_t(cover_clear)+cover_step/2)continue;
                require(l,placed<limits.max_entries,"groundcover exceeds map entry budget");
                emit_object(l,objects,cover_templates,t,g,q,++placed);
            }
        lua_pop(l,1);
    }
    lua_setfield(l,map,"objects");
    return 1;
}
bool clear(const uint8_t *cells,uint32_t columns,TerrainCellRect r,uint8_t mask){
    for(uint32_t z=r.z0;z<r.z1;++z)for(uint32_t x=r.x0;x<r.x1;++x)
        if(cells[x+z*columns]&mask)return false;
    return true;
}
void stamp(uint8_t *cells,uint32_t columns,TerrainCellRect r){
    for(uint32_t z=r.z0;z<r.z1;++z)for(uint32_t x=r.x0;x<r.x1;++x)cells[x+z*columns]|=1;
}
bool reached_circle(const Content &c,const uint8_t *cells,float x,float z,float radius){
    const auto &d=c.terrain;const double r2=double(radius)*radius;
    const double gx=double(x)/d.cell_size+double(d.columns)*.5;
    const double gz=double(z)/d.cell_size+double(d.rows)*.5;
    const double r=double(radius)/d.cell_size;
    const auto low=[](double n,uint32_t m){return uint32_t(fmax(0.,fmin(double(m),floor(n))));};
    const auto high=[](double n,uint32_t m){return uint32_t(fmax(0.,fmin(double(m),ceil(n))));};
    for(uint32_t j=low(gz-r-1,d.rows);j<high(gz+r+1,d.rows);++j)
        for(uint32_t i=low(gx-r-1,d.columns);i<high(gx+r+1,d.columns);++i){
            if(!(cells[i+j*d.columns]&4))continue;
            const double dx=double(world_coordinate(i,d.columns,d.cell_size))-x,dz=double(world_coordinate(j,d.rows,d.cell_size))-z;
            if(dx*dx+dz*dz<=r2)return true;
        }
    return false;
}
}
void seeded_map_register(lua_State *l,const ContentLimits *limits){
    lua_pushlightuserdata(l,const_cast<ContentLimits *>(limits));lua_pushboolean(l,0);lua_pushcclosure(l,generate,2);
    lua_setglobal(l,"seeded_map");
}
void seeded_map_validate(lua_State *l,const Content &c,const ContentLimits &limits){
    if(!c.generation_version)return;
    const auto &d=c.terrain;const uint32_t count=d.columns*d.rows;
    require(l,c.generation_version!=map_generation_biome_version||(c.biome_surface&&c.biome_strength),"missing biome field");
    require(l,map_generation_supported(c.generation_version)&&c.generation_slot_cells>=3&&c.generation_slot_cells<=min2(d.columns,d.rows)&&
        d.heights&&c.generation_groundcover_first<=c.object_count&&(c.generation_version==map_generation_version?(!d.water_enabled&&!d.bridge_count):(d.water_enabled&&d.bridge_count>0)),"unsupported generated terrain metadata");
    require(l,uint64_t(count)*(sizeof(uint8_t)+sizeof(uint32_t))<=limits.lua_memory_bytes&&
        uint64_t(count)*(c.object_count+c.start_count+1)<=uint64_t(limits.instruction_budget)*8,
        "generated map validation work/storage budget exceeded");
    auto *cells=static_cast<uint8_t *>(lua_newuserdata(l,count));memset(cells,0,count);
    auto *queue=static_cast<uint32_t *>(lua_newuserdata(l,size_t(count)*sizeof(uint32_t)));
    for(uint32_t i=0;i<count;++i){
        if(c.generation_version==map_generation_version)require(l,d.costs[i]>0&&terrain_cell_walkable(d,i),"generated terrain gradient exceeds traversable bound");
        else if(!d.costs[i])cells[i]|=1;
        else require(l,terrain_cell_walkable(d,i),"generated surface disagrees with terrain passability");
    }
    for(uint32_t i=0;i<c.object_count;++i){
        const auto &o=c.objects[i];Footprint shape{};require(l,c.generation_version!=map_generation_biome_version||o.resource,"biome object lacks finite harvest");
        require(l,map_object_shape(c,o,&shape),"generated object shape");
        if(d.water_enabled){
            const uint32_t x=uint32_t(double(o.x)/d.cell_size+double(d.columns)*.5);
            const uint32_t z=uint32_t(double(o.z)/d.cell_size+double(d.rows)*.5);
            require(l,x<d.columns&&z<d.rows&&d.costs[x+z*d.columns]&&!terrain_cell_flooded(d,x+z*d.columns),"generated object on flooded or blocked terrain");
        }
        if(map_generation_natural(c.generation_version)&&i>=c.generation_groundcover_first)
            require(l,shape.width==0&&o.resource,"groundcover must remain a nonblocking finite harvest entity");
        if(shape.width>0){
            TerrainCellRect rect{};
            require(l,terrain_footprint_cells(d,o.x,o.z,shape.width,shape.depth,&rect)&&
                rect.x1-rect.x0<c.generation_slot_cells&&rect.z1-rect.z0<c.generation_slot_cells&&
                clear(cells,d.columns,rect,1),"generated object footprints overlap or exceed slot clearance");
            stamp(cells,d.columns,rect);
        }
    }
    // Prove connectivity with all headquarters actually occupying their
    // native footprint, even if a player chooses to delay initial placement.
    for(uint32_t i=0;i<c.start_count;++i){
        const auto &s=c.starts[i];const auto &p=*c.buildings[s.building];
        TerrainCellRect rect{};
        require(l,terrain_footprint_cells(d,s.x,s.z,prefab_width(p),prefab_depth(p),&rect)&&
            terrain_foundation_clear(d,s.x,s.z,prefab_width(p),prefab_depth(p),prefab_footprint(p)->foundation_max_height_delta)&&
            clear(cells,d.columns,rect,1),
            "generated start footprint overlaps placement");
        stamp(cells,d.columns,rect);
    }
    double diameter=0;
    for(uint32_t i=0;i<c.actor_count;++i){
        const auto &p=*c.actors[i];const auto *motion=prefab_motion(p);
        if(motion)diameter=fmax(diameter,double(motion->radius)*prefab_scale_max(p)*2);
    }
    if(!diameter)diameter=d.cell_size;
    require(l,diameter<=FLT_MAX,"generated clearance exceeds coordinate bounds");
    const double extent=ceil(diameter/d.cell_size)+1;
    require(l,extent<=double(UINT32_MAX)&&double(count)*extent*extent<=double(limits.instruction_budget)*8,
            "generated movement clearance exceeds validation budget");
    uint32_t first=UINT32_MAX;
    for(uint32_t i=0;i<count;++i){
        const float x=world_coordinate(i%d.columns,d.columns,d.cell_size),z=world_coordinate(i/d.columns,d.rows,d.cell_size);
        TerrainCellRect rect{};
        if(terrain_footprint_cells(d,x,z,float(diameter),float(diameter),&rect)&&clear(cells,d.columns,rect,1)){
            cells[i]|=2;if(first==UINT32_MAX)first=i;
        }
    }
    require(l,first!=UINT32_MAX,"generated map lacks clear movement cells");
    uint32_t head=0,tail=0;queue[tail++]=first;cells[first]|=4;
    auto visit=[&](uint32_t i){if((cells[i]&6)==2){cells[i]|=4;queue[tail++]=i;}};
    while(head<tail){
        const uint32_t i=queue[head++],x=i%d.columns,z=i/d.columns;
        if(x)visit(i-1);
        if(x+1<d.columns)visit(i+1);
        if(z)visit(i-d.columns);
        if(z+1<d.rows)visit(i+d.columns);
    }
    for(uint32_t i=0;i<count;++i)if((cells[i]&6)==2)luaL_error(l,"generated map has disconnected movement cell (%d,%d)",int(i%d.columns),int(i/d.columns));
    for(uint32_t i=0;i<c.start_count;++i){
        const auto &s=c.starts[i];const auto &p=*c.buildings[s.building];
        const auto *access=prefab_interaction_access(p);
        const float x=access?s.x+access->offset_x:s.x,z=access?s.z+access->offset_z:s.z;
        const float range=access?access->range:float(hypot(double(prefab_width(p)),double(prefab_depth(p)))*.5+diameter+d.cell_size);
        require(l,reached_circle(c,cells,x,z,range),"generated start has no connected interaction access");
    }
    for(uint32_t i=0;i<c.object_count;++i){
        const auto &o=c.objects[i];
        if(o.resource)require(l,reached_circle(c,cells,o.x,o.z,o.interact_range),"generated resource lacks reachable harvesting access");
    }
    lua_pop(l,2);
}
}
