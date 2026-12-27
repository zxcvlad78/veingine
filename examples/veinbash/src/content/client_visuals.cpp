#include "content/match_config.hpp"
#include "content/client_visuals.hpp"
#include "content/client_config.hpp"
#include "content/lua_read.hpp"
#include "veingine/script/native.hpp"
#include <stdlib.h>
#include <stdio.h>
#include <float.h>

namespace veingine::examples::veinbash {
namespace {
constexpr size_t source_limit=64*1024;
using lua_read::require;
using lua_read::integer;
using lua_read::max_array_size;
using lua_read::string;
using lua_read::array;
using lua_read::rgb;
struct VisualParse { assets::AssetArena *arena; VisualConfig *out; bool assigned; };
void optional_path(lua_State *l,int table,const char *key,char *dst,size_t cap) {
    lua_read::field(l,table,key);
    lua_read::string_at(l,-1,dst,cap,key,true);
    lua_pop(l,1);
}
void optional_string_field(lua_State *l,int table,const char *key,char *dst,size_t cap){
    lua_read::field(l,table,key);
    if(!lua_isnil(l,-1))lua_read::string_at(l,-1,dst,cap,key,true);
    lua_pop(l,1);
}
bool find_material(const VisualConfig &c,const char *key,uint32_t *out) {
    uint32_t lo=0,hi=c.material_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.materials[mid].id,key)<0)lo=mid+1;else hi=mid;}
    if(lo==c.material_count||strcmp(c.materials[lo].id,key))return false;
    *out=lo;return true;
}
void read_stains(lua_State *l,VisualParse &p,VisualConfig &c){
    lua_read::field(l,1,"surface_stains");if(lua_isnil(l,-1)){lua_pop(l,1);return;}
    const int table=lua_gettop(l);lua_read::keys(l,table,{"visible_limit","dirty_limit","wet_steps","budget_kib","styles"});
    auto &v=c.stains;v.visible_limit=uint32_t(integer(l,table,"visible_limit",1,INT_MAX/6));
    v.dirty_limit=uint32_t(integer(l,table,"dirty_limit",1,UINT32_MAX));v.wet_steps=uint32_t(integer(l,table,"wet_steps",2,256));
    v.bytes=size_t(integer(l,table,"budget_kib",1,256*1024))*1024;
    v.count=array(l,table,"styles",max_array_size<VisualStainStyle>());require(l,v.count,"empty surface style catalog");
    auto *rows=static_cast<VisualStainStyle *>(assets::asset_allocate(p.arena,size_t(v.count)*sizeof(VisualStainStyle),alignof(VisualStainStyle)));
    require(l,rows,"surface style budget");v.styles=rows;
    for(uint32_t i=0;i<v.count;++i){lua_rawgeti(l,-1,int(i+1));const int row=lua_gettop(l);lua_read::keys(l,row,{"fluid","surface","material","dry","wet","dry_roughness","wet_roughness"});
        auto &style=rows[i];style={};char material[128]{};
        string(l,row,"fluid",style.fluid,sizeof(style.fluid));string(l,row,"surface",style.surface,sizeof(style.surface));string(l,row,"material",material,sizeof(material));
        require(l,lua_read::key_valid(style.fluid,strlen(style.fluid))&&lua_read::key_valid(style.surface,strlen(style.surface))&&find_material(c,material,&style.material),"invalid surface style keys");
        rgb(l,row,"dry",style.dry);rgb(l,row,"wet",style.wet);
        style.dry_roughness=lua_read::real(l,row,"dry_roughness",0,1);style.wet_roughness=lua_read::real(l,row,"wet_roughness",0,1);
        for(uint32_t j=0;j<i;++j)require(l,strcmp(rows[j].fluid,style.fluid)||strcmp(rows[j].surface,style.surface),"duplicate surface style");
        lua_pop(l,1);
    }
    lua_pop(l,2);
}
const VisualResourceModel *resource_models(lua_State *l,assets::AssetArena *arena,const VisualConfig &c,
                                          const char *key,uint32_t *count,bool optional){
    if(optional){
        lua_read::field(l,1,key);const bool omitted=lua_isnil(l,-1);lua_pop(l,1);
        if(omitted){*count=0;return nullptr;}
    }
    *count=array(l,1,key,max_array_size<VisualResourceModel>());
    auto *models=static_cast<VisualResourceModel *>(assets::asset_allocate(arena,size_t(*count)*sizeof(VisualResourceModel),alignof(VisualResourceModel)));
    require(l,!*count||models,"resource model budget");
    for(uint32_t i=0;i<*count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"resource model table");
        const int t=lua_gettop(l);auto &m=models[i];m={};
        if(optional)lua_read::keys(l,t,{"resource","mesh"});
        string(l,t,"resource",m.resource,sizeof(m.resource));string(l,t,"mesh",m.mesh,sizeof(m.mesh));
        if(optional)require(l,lua_read::key_valid(m.resource,strlen(m.resource)),"invalid ground resource key");
        uint32_t material{};require(l,visual_find_material(c,m.mesh,&material),"resource mesh binding missing");lua_pop(l,1);
    }
    lua_pop(l,1);
    if(*count)qsort(models,*count,sizeof(VisualResourceModel),[](const void *a,const void *b){return strcmp(static_cast<const VisualResourceModel *>(a)->resource,static_cast<const VisualResourceModel *>(b)->resource);});
    for(uint32_t i=1;i<*count;++i)require(l,strcmp(models[i-1].resource,models[i].resource)!=0,"duplicate resource model");
    return models;
}
int parse_visuals(lua_State *l) {
    auto &p=*static_cast<VisualParse *>(script::script_native_context(l));
    require(l,!p.assigned&&lua_istable(l,1),"one visual_config table required");
    auto &c=*p.out;
    c.material_count=array(l,1,"materials",max_array_size<VisualMaterialDef>());
    require(l,c.material_count>0,"empty material list");
    auto *materials=static_cast<VisualMaterialDef *>(assets::asset_allocate(p.arena,size_t(c.material_count)*sizeof(VisualMaterialDef),alignof(VisualMaterialDef)));
    require(l,materials,"material budget");
    for(uint32_t i=0;i<c.material_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"material table");const int t=lua_gettop(l);
        auto &m=materials[i];m={};string(l,t,"id",m.id,sizeof(m.id));
        optional_path(l,t,"albedo",m.albedo,sizeof(m.albedo));optional_path(l,t,"orm",m.orm,sizeof(m.orm));
        optional_path(l,t,"normal",m.normal,sizeof(m.normal));
        lua_read::field(l,t,"layers");
        if(lua_isnil(l,-1))require(l,*m.albedo&&*m.orm&&*m.normal,"Veinbash requires albedo, ORM and normal maps");
        else {
            require(l,lua_istable(l,-1)&&!*m.albedo&&!*m.orm&&!*m.normal,"layer maps are exclusive");
            const int lt=lua_gettop(l);auto &b=m.layered;b.enabled=true;
            string(l,lt,"albedo",b.albedo,sizeof(b.albedo));string(l,lt,"orm",b.orm,sizeof(b.orm));string(l,lt,"normal",b.normal,sizeof(b.normal));
            lua_read::field(l,lt,"world_uv");require(l,lua_isboolean(l,-1),"world_uv");b.world_uv=lua_toboolean(l,-1);lua_pop(l,1);
            b.fallback_layer=integer(l,lt,"fallback_layer",1,4)-1;
            lua_read::field(l,lt,"path_control");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1),"path control table");const int pt=lua_gettop(l);
                b.path_control=true;b.path_layer=integer(l,pt,"layer",1,4)-1;
                b.control_density=lua_read::real(l,pt,"pixels_per_metre",.1f,64);
                b.path_fade=lua_read::real(l,pt,"edge_fade",.01f,100);b.control_strength=lua_read::real(l,pt,"strength",.001f,1);
                lua_read::field(l,pt,"edge_variation");const bool variation=!lua_isnil(l,-1);lua_pop(l,1);
                if(variation){
                    b.path_edge_variation=lua_read::real(l,pt,"edge_variation",0,b.path_fade*.5f);
                    b.path_noise_frequency=lua_read::real(l,pt,"noise_frequency",.01f,10);
                }
            }
            lua_pop(l,1);
            lua_read::field(l,lt,"shore_control");
            if(!lua_isnil(l,-1)){
                const int st=lua_gettop(l);auto &q=b.shore;
                require(l,b.path_control&&lua_istable(l,st),"shore control shares the existing path control texture");
                lua_read::keys(l,st,{"soil_layer","rock_layer","width_metres","height_fade_metres","rock_slope_min","rock_slope_max","edge_variation","noise_frequency"});
                q.enabled=true;q.soil_layer=integer(l,st,"soil_layer",1,4)-1;q.rock_layer=integer(l,st,"rock_layer",1,4)-1;
                require(l,q.soil_layer!=q.rock_layer,"shore material layers must differ");
                q.width=lua_read::real(l,st,"width_metres",.1f,100);q.height_fade=lua_read::real(l,st,"height_fade_metres",.01f,100);
                q.rock_slope_min=lua_read::real(l,st,"rock_slope_min",0,1);q.rock_slope_max=lua_read::real(l,st,"rock_slope_max",q.rock_slope_min,1);
                require(l,q.rock_slope_max>q.rock_slope_min,"shore slope range");
                q.edge_variation=lua_read::real(l,st,"edge_variation",0,q.width*.5f);q.noise_frequency=lua_read::real(l,st,"noise_frequency",.01f,10);
            }
            lua_pop(l,1);
#define L(k,lo,hi) b.k=lua_read::real(l,lt,#k,lo,hi)
            L(relief_width,.001f,1);L(relief_strength,0,1);L(noise_frequency,0,100);L(noise_strength,0,1);L(macro_frequency,0,100);L(macro_strength,0,1);
#undef L
            lua_read::field(l,lt,"patch");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1)&&b.world_uv,"patch tiling requires world UV");
                const int pt=lua_gettop(l);
                b.patch_metres=lua_read::real(l,pt,"metres",.01f,10000);
                b.patch_overlap=lua_read::real(l,pt,"overlap",.001f,b.patch_metres*.5f);
                require(l,b.patch_overlap<b.patch_metres*.5f,"patch overlap must be less than half size");
                b.patch_seed=integer(l,pt,"seed",0,UINT32_MAX);
                const uint32_t count=array(l,pt,"layers",4);require(l,count>0,"patch layer list");
                for(uint32_t j=0;j<count;++j){
                    lua_rawgeti(l,-1,int(j+1));const double x=lua_tonumber(l,-1);
                    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(x)&&x>=1&&x<=4&&floor(x)==x,"patch layer index");
                    const uint32_t bit=1u<<(uint32_t(x)-1);
                    require(l,!(b.patch_mask&bit),"duplicate patch layer");b.patch_mask|=bit;lua_pop(l,1);
                }
                lua_pop(l,1);
            }
            lua_pop(l,1);
            require(l,array(l,lt,"rules",4)==4,"four authored layer rules required");
            for(int j=0;j<4;++j){
                lua_rawgeti(l,-1,j+1);require(l,lua_istable(l,-1),"layer rule");const int rt=lua_gettop(l);auto &r=b.rules[j];
#define R(k,lo,hi) r.k=lua_read::real(l,rt,#k,lo,hi)
                R(height_min,-100000,100000);R(height_max,r.height_min,100000);R(height_width,.001f,100000);
                R(slope_min,0,1);R(slope_max,r.slope_min,1);R(slope_width,.001f,1);R(uv_scale,.00001f,100);R(weight,0,1);
#undef R
                lua_pop(l,1);
            }
            lua_pop(l,1);
        }
        lua_pop(l,1);optional_path(l,t,"emissive_map",m.emissive_map,sizeof(m.emissive_map));
        optional_path(l,t,"team_mask",m.team_mask,sizeof(m.team_mask));
        m.metallic=lua_read::real(l,t,"metallic",0,1);m.roughness=lua_read::real(l,t,"roughness",0,1);m.ao=lua_read::real(l,t,"ao",0,1);
        m.normal_scale=lua_read::real(l,t,"normal_scale",0,1);m.team_strength=lua_read::real(l,t,"team_strength",0,1);
        lua_read::field(l,t,"alpha_cutoff");
        if(!lua_isnil(l,-1)){const double v=lua_tonumber(l,-1);require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&v>=0&&v<=1,"alpha cutoff");m.alpha_cutoff=float(v);}
        lua_pop(l,1);lua_read::field(l,t,"double_sided");
        if(!lua_isnil(l,-1)){require(l,lua_isboolean(l,-1),"double_sided");m.double_sided=lua_toboolean(l,-1);}
        lua_pop(l,1);lua_read::field(l,t,"alpha_blend");
        if(!lua_isnil(l,-1)){require(l,lua_isboolean(l,-1),"alpha_blend");m.alpha_blend=lua_toboolean(l,-1);}
        lua_pop(l,1);require(l,(!m.layered.enabled||(!m.alpha_blend&&m.alpha_cutoff==0))&&(!m.alpha_blend||m.alpha_cutoff==0),"incompatible material coverage modes");
        lua_read::field(l,t,"environment_specular");
        if(!lua_isnil(l,-1)){const double v=lua_tonumber(l,-1);require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&v>=0&&v<=1,"environment_specular");m.environment_specular=float(v);}
        lua_pop(l,1);lua_read::field(l,t,"normal_flow");
        if(!lua_isnil(l,-1)){
            require(l,lua_istable(l,-1)&&!m.layered.enabled&&*m.normal,"normal flow requires single normal map");
            const int nt=lua_gettop(l);
            m.normal_scale_a=lua_read::real(l,nt,"scale_a",.001f,1024);m.normal_scale_b=lua_read::real(l,nt,"scale_b",.001f,1024);
            m.normal_rate_a[0]=lua_read::real(l,nt,"u_a",-10,10);m.normal_rate_a[1]=lua_read::real(l,nt,"v_a",-10,10);
            m.normal_rate_b[0]=lua_read::real(l,nt,"u_b",-10,10);m.normal_rate_b[1]=lua_read::real(l,nt,"v_b",-10,10);
            m.normal_mix=lua_read::real(l,nt,"mix",0,1);
        }
        lua_pop(l,1);lua_read::field(l,t,"bend");
        if(!lua_isnil(l,-1)){
            require(l,lua_istable(l,-1),"bend table");const int bt=lua_gettop(l);
            m.bend_amplitude=lua_read::real(l,bt,"amplitude",.0001f,100);
            m.bend_base=lua_read::real(l,bt,"base",-100,100);
            m.bend_height=lua_read::real(l,bt,"height",.001f,100);
            m.bend_frequency=lua_read::real(l,bt,"frequency",0,10);
            m.bend_rate=lua_read::real(l,bt,"rate",-10,10);
            m.bend_direction[0]=lua_read::real(l,bt,"x",-1,1);m.bend_direction[1]=lua_read::real(l,bt,"z",-1,1);
            require(l,m.bend_direction[0]!=0||m.bend_direction[1]!=0,"nonzero bend direction");
        }
        lua_pop(l,1);
        require(l,array(l,t,"emissive",3)==3,"emissive vector");
        for(int j=0;j<3;++j){lua_rawgeti(l,-1,j+1);double v=lua_tonumber(l,-1);
            require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&v>=0&&v<=FLT_MAX,"emissive");m.emissive[j]=float(v);lua_pop(l,1);}
        lua_pop(l,2);
    }
    lua_pop(l,1);
    qsort(materials,c.material_count,sizeof(VisualMaterialDef),[](const void *a,const void *b){return strcmp(static_cast<const VisualMaterialDef *>(a)->id,static_cast<const VisualMaterialDef *>(b)->id);});
    for(uint32_t i=1;i<c.material_count;++i)require(l,strcmp(materials[i-1].id,materials[i].id)!=0,"duplicate material id");
    c.materials=materials;read_stains(l,p,c);
    char terrain[128]{};string(l,1,"terrain_material",terrain,sizeof(terrain));
    require(l,find_material(c,terrain,&c.terrain_material),"unknown terrain material");
    lua_read::field(l,1,"water");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"water visual table");const int wt=lua_gettop(l);
        char material[128]{};string(l,wt,"material",material,sizeof(material));
        require(l,find_material(c,material,&c.water.material),"unknown water material");
        c.water.style.depth_range=lua_read::real(l,wt,"depth_range",.001f,10000);
        rgb(l,wt,"shallow",c.water.style.shallow);rgb(l,wt,"deep",c.water.style.deep);
        rgb(l,wt,"minimap",c.water.minimap);c.water.enabled=true;
    }
    lua_pop(l,1);
    c.binding_count=array(l,1,"bindings",max_array_size<VisualBinding>());
    require(l,c.binding_count>0,"empty mesh bindings");
    auto *bindings=static_cast<VisualBinding *>(assets::asset_allocate(p.arena,size_t(c.binding_count)*sizeof(VisualBinding),alignof(VisualBinding)));
    require(l,bindings,"binding budget");
    for(uint32_t i=0;i<c.binding_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"binding table");const int t=lua_gettop(l);
        auto &b=bindings[i];b={};string(l,t,"mesh",b.mesh,sizeof(b.mesh));char id[128]{};
        string(l,t,"material",id,sizeof(id));require(l,find_material(c,id,&b.material),"unknown material binding");
        lua_read::field(l,t,"lods");const bool has_lods=!lua_isnil(l,-1);lua_pop(l,1);
        lua_read::field(l,t,"lod_hysteresis");const bool has_hysteresis=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_hysteresis){
            require(l,has_lods,"lod_hysteresis requires LOD levels");
            b.lod_hysteresis=lua_read::real(l,t,"lod_hysteresis",0,1);
            // After narrowing, the native renderer must still receive [0,1).
            require(l,b.lod_hysteresis<1,"lod_hysteresis must be less than one");
        }
        if(has_lods){
            b.lod_count=array(l,t,"lods",max_array_size<VisualLodLevel>());
            require(l,b.lod_count>=2,"LOD list needs base and reduced mesh");
            auto *levels=static_cast<VisualLodLevel *>(assets::asset_allocate(p.arena,size_t(b.lod_count)*sizeof(VisualLodLevel),alignof(VisualLodLevel)));
            require(l,levels,"LOD list budget");b.lods=levels;
            for(uint32_t j=0;j<b.lod_count;++j){
                lua_rawgeti(l,-1,int(j+1));require(l,lua_istable(l,-1),"LOD level table");const int lt=lua_gettop(l);
                auto &level=levels[j];level={};string(l,lt,"mesh",level.mesh,sizeof(level.mesh));
                level.min_pixels=lua_read::real(l,lt,"min_pixels",0,FLT_MAX);
                require(l,j+1==b.lod_count?level.min_pixels==0:level.min_pixels>0,"last LOD threshold must be zero");
                require(l,j?level.min_pixels<levels[j-1].min_pixels:!strcmp(level.mesh,b.mesh),"LOD thresholds descending; first mesh matches binding");
                for(uint32_t k=0;k<j;++k)require(l,strcmp(level.mesh,levels[k].mesh)!=0,"duplicate LOD mesh");
                lua_pop(l,1);
            }
            lua_pop(l,1);
        }
        lua_pop(l,1);
    }
    lua_pop(l,1);
    qsort(bindings,c.binding_count,sizeof(VisualBinding),[](const void *a,const void *b){return strcmp(static_cast<const VisualBinding *>(a)->mesh,static_cast<const VisualBinding *>(b)->mesh);});
    for(uint32_t i=1;i<c.binding_count;++i)require(l,strcmp(bindings[i-1].mesh,bindings[i].mesh)!=0,"duplicate mesh binding");
    c.bindings=bindings;
    lua_read::field(l,1,"construction_sites");const bool sites=!lua_isnil(l,-1);lua_pop(l,1);
    if(sites){
        c.site_count=array(l,1,"construction_sites",max_array_size<VisualConstructionSite>());
        auto *items=static_cast<VisualConstructionSite *>(assets::asset_allocate(p.arena,size_t(c.site_count)*sizeof(VisualConstructionSite),alignof(VisualConstructionSite)));
        require(l,!c.site_count||items,"construction visuals budget");c.sites=items;
        for(uint32_t i=0;i<c.site_count;++i){
            lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"construction visual");const int t=lua_gettop(l);
            auto &b=items[i];b={};string(l,t,"building",b.building,sizeof(b.building));string(l,t,"mesh",b.mesh,sizeof(b.mesh));
            uint32_t material{};require(l,visual_find_material(c,b.mesh,&material),"missing construction site mesh binding");lua_pop(l,1);
        }
        lua_pop(l,1);
        if(c.site_count)qsort(items,c.site_count,sizeof(VisualConstructionSite),[](const void *a,const void *b){return strcmp(static_cast<const VisualConstructionSite *>(a)->building,static_cast<const VisualConstructionSite *>(b)->building);});
        for(uint32_t i=1;i<c.site_count;++i)require(l,strcmp(items[i-1].building,items[i].building)!=0,"duplicate construction visual");
    }
    lua_read::field(l,1,"bridges");const bool bridge_visuals=!lua_isnil(l,-1);lua_pop(l,1);
    if(bridge_visuals){
        c.bridge_count=array(l,1,"bridges",max_array_size<VisualBridge>());
        auto *items=static_cast<VisualBridge *>(assets::asset_allocate(p.arena,size_t(c.bridge_count)*sizeof(VisualBridge),alignof(VisualBridge)));
        require(l,!c.bridge_count||items,"bridge visual budget");c.bridges=items;
        for(uint32_t i=0;i<c.bridge_count;++i){
            lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"bridge visual");const int t=lua_gettop(l);
            auto &b=items[i];b={};string(l,t,"mesh",b.mesh,sizeof(b.mesh));
            b.span=lua_read::real(l,t,"span",.001f,10000);b.lane=lua_read::real(l,t,"lane",.001f,10000);
            uint32_t material{};require(l,visual_find_material(c,b.mesh,&material),"missing bridge mesh binding");
            lua_pop(l,1);
        }
        lua_pop(l,1);
    }
    c.deposit_models=resource_models(l,p.arena,c,"deposit_models",&c.deposit_model_count,false);
    c.ground_models=resource_models(l,p.arena,c,"ground_models",&c.ground_model_count,true);
    c.scenery_count=array(l,1,"scenery",max_array_size<VisualScenery>());
    auto *scenery=static_cast<VisualScenery *>(assets::asset_allocate(p.arena,size_t(c.scenery_count)*sizeof(VisualScenery),alignof(VisualScenery)));
    require(l,!c.scenery_count||scenery,"scenery budget");
    for(uint32_t i=0;i<c.scenery_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"scenery table");
        const int t=lua_gettop(l);auto &s=scenery[i];s={};
        string(l,t,"mesh",s.mesh,sizeof(s.mesh));uint32_t m{};
        require(l,visual_find_material(c,s.mesh,&m),"missing scenery binding");
        s.x=lua_read::real(l,t,"x",-FLT_MAX,FLT_MAX);s.z=lua_read::real(l,t,"z",-FLT_MAX,FLT_MAX);
        s.scale=lua_read::real(l,t,"scale",.01f,100);s.yaw=lua_read::real(l,t,"yaw",-6.283186f,6.283186f);lua_pop(l,1);
    }
    lua_pop(l,1);c.scenery=scenery;
    c.actor_rig_count=array(l,1,"actor_rigs",max_array_size<VisualActorRig>());
    auto *rigs=static_cast<VisualActorRig *>(assets::asset_allocate(p.arena,size_t(c.actor_rig_count)*sizeof(VisualActorRig),alignof(VisualActorRig)));
    require(l,!c.actor_rig_count||rigs,"actor rig budget");
    for(uint32_t i=0;i<c.actor_rig_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"actor rig table");const int t=lua_gettop(l);
        auto &r=rigs[i];r={};
        string(l,t,"id",r.id,sizeof(r.id));
        require(l,lua_read::key_valid(r.id,strlen(r.id)),"invalid actor visual profile ID");
        string(l,t,"mesh",r.mesh,sizeof(r.mesh));string(l,t,"rig",r.rig,sizeof(r.rig));uint32_t m{};
        require(l,visual_find_material(c,r.mesh,&m),"missing rig mesh binding");
        r.idle_clip=integer(l,t,"idle_clip",1,INT_MAX)-1;r.move_clip=integer(l,t,"move_clip",1,INT_MAX)-1;
        auto optional_clip=[&](const char *key){
            lua_read::field(l,t,key);const bool has=!lua_isnil(l,-1);lua_pop(l,1);
            return has?integer(l,t,key,1,INT_MAX)-1:UINT32_MAX;
        };
        r.construct_clip=optional_clip("construct_clip");r.handle_clip=optional_clip("handle_clip");
        r.attack_clip=optional_clip("attack_clip");
        lua_read::field(l,t,"corpse_pose");
        if(!lua_isnil(l,-1)){
            const int ct=lua_gettop(l);lua_read::keys(l,ct,{"clip","time","roll","offset"});
            r.corpse_clip=integer(l,ct,"clip",1,INT_MAX)-1;
            r.corpse_time=lua_read::real(l,ct,"time",0,FLT_MAX);
            r.corpse_roll=lua_read::real(l,ct,"roll",-3.141593f,3.141593f);
            r.corpse_offset=lua_read::real(l,ct,"offset",0,FLT_MAX);
        }
        lua_pop(l,1);
        r.move_speed=lua_read::real(l,t,"move_speed",.01f,100);r.transition_seconds=lua_read::real(l,t,"transition_seconds",0,2);
        r.forward_yaw=lua_read::real(l,t,"forward_yaw",-6.283186f,6.283186f);
        r.turn_speed=lua_read::real(l,t,"turn_speed",.01f,100);
        if(r.handle_clip!=UINT32_MAX){
            r.pickup_contact=lua_read::real(l,t,"pickup_contact",.001f,.999f);
            r.drop_contact=lua_read::real(l,t,"drop_contact",.001f,.999f);
        }
        r.footfall_count=array(l,t,"footfall_phases",max_array_size<float>());

        auto *phases=static_cast<float *>(assets::asset_allocate(p.arena,size_t(r.footfall_count)*sizeof(float),alignof(float)));
        require(l,!r.footfall_count||phases,"walk contact budget");
        for(uint32_t j=0;j<r.footfall_count;++j){
            lua_rawgeti(l,-1,int(j+1));const double value=lua_tonumber(l,-1);
            require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(value)&&value>=0&&value<1,"walk contact phase");
            phases[j]=float(value);
            require(l,phases[j]<1&&(!j||phases[j]>phases[j-1]),"ordered unique walk contacts");
            lua_pop(l,1);
        }
        lua_pop(l,1);r.footfall_phases=phases;
        const char *keys[]{"bounds_min","bounds_max"};float *dest[]{r.bounds_min,r.bounds_max};
        for(unsigned j=0;j<2;++j){
            require(l,array(l,t,keys[j],3)==3,"rig bounds");
            for(int k=0;k<3;++k){lua_rawgeti(l,-1,k+1);const double v=lua_tonumber(l,-1);
                require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&fabs(v)<=FLT_MAX,"rig bounds value");
                dest[j][k]=float(v);lua_pop(l,1);}
            lua_pop(l,1);
        }
        for(unsigned j=0;j<3;++j)require(l,r.bounds_min[j]<=r.bounds_max[j],"invalid rig bounds");
        r.cargo_count=array(l,t,"cargo",max_array_size<VisualCargoDef>());
        auto *items=static_cast<VisualCargoDef *>(assets::asset_allocate(p.arena,size_t(r.cargo_count)*sizeof(VisualCargoDef),alignof(VisualCargoDef)));
        require(l,!r.cargo_count||items,"cargo attachment budget");r.cargo=items;
        for(uint32_t j=0;j<r.cargo_count;++j){
            lua_rawgeti(l,-1,int(j+1));require(l,lua_istable(l,-1),"cargo visual");
            const int it=lua_gettop(l);auto &e=items[j];e={};
            string(l,it,"resource",e.resource,sizeof(e.resource));string(l,it,"mesh",e.mesh,sizeof(e.mesh));
            require(l,visual_find_material(c,e.mesh,&m),"missing cargo mesh binding");
            lua_read::field(l,it,"corpse_ground_offset");const bool offset=!lua_isnil(l,-1);lua_pop(l,1);
            if(offset)e.corpse_ground_offset=lua_read::real(l,it,"corpse_ground_offset",0,FLT_MAX);
            lua_pop(l,1);
        }
        lua_pop(l,1);
        if(r.cargo_count)qsort(items,r.cargo_count,sizeof(VisualCargoDef),[](const void *a,const void *b){
            return strcmp(static_cast<const VisualCargoDef *>(a)->resource,static_cast<const VisualCargoDef *>(b)->resource);
        });
        for(uint32_t j=1;j<r.cargo_count;++j)require(l,strcmp(items[j-1].resource,items[j].resource)!=0,"duplicate cargo resource");
        lua_read::field(l,t,"equipment");require(l,lua_isnil(l,-1),"equipment visuals require explicit wearable slots");lua_pop(l,1);
        lua_read::field(l,t,"wearables");const bool supplied=!lua_isnil(l,-1);lua_pop(l,1);
        if(supplied){
            r.wearable_count=array(l,t,"wearables",max_array_size<VisualWearableDef>());
            auto *wearables=static_cast<VisualWearableDef *>(assets::asset_allocate(p.arena,size_t(r.wearable_count)*sizeof(VisualWearableDef),alignof(VisualWearableDef)));
            require(l,!r.wearable_count||wearables,"wearable budget");r.wearables=wearables;
            for(uint32_t j=0;j<r.wearable_count;++j){
                lua_rawgeti(l,-1,int(j+1));require(l,lua_istable(l,-1),"wearable mesh");const int wt=lua_gettop(l);
                auto &e=wearables[j];e={};string(l,wt,"slot",e.slot,sizeof(e.slot));
                string(l,wt,"resource",e.resource,sizeof(e.resource));optional_string_field(l,wt,"mesh",e.mesh,sizeof(e.mesh));
                require(l,!*e.mesh||visual_find_material(c,e.mesh,&m),"missing wearable mesh binding");
                lua_read::field(l,wt,"work_clip");const bool work=!lua_isnil(l,-1);lua_pop(l,1);
                lua_read::field(l,wt,"work_contact");const bool contact=!lua_isnil(l,-1);lua_pop(l,1);
                require(l,work==contact,"work clip and contact must be paired");
                e.work_clip=work?integer(l,wt,"work_clip",1,INT_MAX)-1:UINT32_MAX;
                if(work)e.work_contact=lua_read::real(l,wt,"work_contact",.001f,.999f);
                optional_string_field(l,wt,"fit_slot",e.fit_slot,sizeof(e.fit_slot));
                lua_read::field(l,wt,"fits");const bool fitted=!lua_isnil(l,-1);lua_pop(l,1);
                require(l,fitted==bool(*e.fit_slot),"wearable fit slot and variants must be paired");
                if(fitted){
                    require(l,*e.mesh&&strcmp(e.slot,e.fit_slot),"wearable fit requires a core and another slot");
                    e.fit_count=array(l,wt,"fits",max_array_size<VisualWearableFitDef>());
                    auto *fits=static_cast<VisualWearableFitDef *>(assets::asset_allocate(p.arena,size_t(e.fit_count)*sizeof(VisualWearableFitDef),alignof(VisualWearableFitDef)));
                    require(l,e.fit_count&&fits,"wearable fits must be nonempty and bounded");e.fits=fits;
                    for(uint32_t k=0;k<e.fit_count;++k){
                        lua_rawgeti(l,-1,int(k+1));require(l,lua_istable(l,-1),"wearable fit");
                        auto &f=fits[k];string(l,lua_gettop(l),"resource",f.resource,sizeof(f.resource));
                        string(l,lua_gettop(l),"mesh",f.mesh,sizeof(f.mesh));
                        require(l,*f.resource&&*f.mesh&&visual_find_material(c,f.mesh,&m),"missing wearable fit binding");
                        lua_pop(l,1);
                    }
                    lua_pop(l,1);
                    qsort(fits,e.fit_count,sizeof(VisualWearableFitDef),[](const void *a,const void *b){
                        return strcmp(static_cast<const VisualWearableFitDef *>(a)->resource,static_cast<const VisualWearableFitDef *>(b)->resource);
                    });
                    for(uint32_t k=1;k<e.fit_count;++k)require(l,strcmp(fits[k-1].resource,fits[k].resource),"duplicate wearable fit resource");
                }
                lua_pop(l,1);
            }
            lua_pop(l,1);
            if(r.wearable_count)qsort(wearables,r.wearable_count,sizeof(VisualWearableDef),[](const void *a,const void *b){
                const auto &x=*static_cast<const VisualWearableDef *>(a),&y=*static_cast<const VisualWearableDef *>(b);
                const int slot=strcmp(x.slot,y.slot);return slot?slot:strcmp(x.resource,y.resource);
            });
            for(uint32_t j=1;j<r.wearable_count;++j)require(l,strcmp(wearables[j-1].slot,wearables[j].slot)||
                strcmp(wearables[j-1].resource,wearables[j].resource),"duplicate slot/resource wearable");
        }
        lua_read::field(l,t,"ground_pickups");const bool has_pickups=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_pickups){
            r.ground_pickup_count=array(l,t,"ground_pickups",max_array_size<VisualGroundPickupDef>());
            auto *pickups=static_cast<VisualGroundPickupDef *>(assets::asset_allocate(p.arena,size_t(r.ground_pickup_count)*sizeof(VisualGroundPickupDef),alignof(VisualGroundPickupDef)));
            require(l,!r.ground_pickup_count||pickups,"ground pickup binding budget");r.ground_pickups=pickups;
            for(uint32_t j=0;j<r.ground_pickup_count;++j){
                lua_rawgeti(l,-1,int(j+1));const int pt=lua_gettop(l);lua_read::keys(l,pt,{"slot","tool","resource","clip","contact_frame"});
                auto &e=pickups[j];e={};string(l,pt,"slot",e.slot,sizeof(e.slot));string(l,pt,"tool",e.tool,sizeof(e.tool));
                string(l,pt,"resource",e.resource,sizeof(e.resource));e.clip=integer(l,pt,"clip",1,INT_MAX)-1;
                e.contact_frame=integer(l,pt,"contact_frame",1,INT_MAX);lua_pop(l,1);
            }
            lua_pop(l,1);
            if(r.ground_pickup_count)qsort(pickups,r.ground_pickup_count,sizeof(*pickups),[](const void *a,const void *b){
                const auto &x=*static_cast<const VisualGroundPickupDef *>(a),&y=*static_cast<const VisualGroundPickupDef *>(b);
                const int slot=strcmp(x.slot,y.slot),tool=strcmp(x.tool,y.tool);return slot?slot:tool?tool:strcmp(x.resource,y.resource);
            });
            for(uint32_t j=1;j<r.ground_pickup_count;++j)require(l,strcmp(pickups[j-1].slot,pickups[j].slot)||strcmp(pickups[j-1].tool,pickups[j].tool)||
                strcmp(pickups[j-1].resource,pickups[j].resource),"duplicate ground pickup binding");
        }
        lua_read::field(l,t,"sections");const bool has_sections=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_sections){
            r.section_count=array(l,t,"sections",max_array_size<VisualRegionSectionDef>());
            auto *sections=static_cast<VisualRegionSectionDef *>(assets::asset_allocate(p.arena,size_t(r.section_count)*sizeof(VisualRegionSectionDef),alignof(VisualRegionSectionDef)));
            require(l,!r.section_count||sections,"region section budget");r.sections=sections;
            for(uint32_t j=0;j<r.section_count;++j){
                lua_rawgeti(l,-1,int(j+1));const int st=lua_gettop(l);
                lua_read::keys(l,st,{"component","field","present","missing","slot","resource","cover_slot","cover_resource"});
                auto &e=sections[j];e={};
                string(l,st,"component",e.component,sizeof(e.component));string(l,st,"field",e.field,sizeof(e.field));
                string(l,st,"present",e.present,sizeof(e.present));
                optional_string_field(l,st,"missing",e.missing,sizeof(e.missing));
                optional_string_field(l,st,"slot",e.slot,sizeof(e.slot));
                optional_string_field(l,st,"resource",e.resource,sizeof(e.resource));
                optional_string_field(l,st,"cover_slot",e.cover_slot,sizeof(e.cover_slot));
                optional_string_field(l,st,"cover_resource",e.cover_resource,sizeof(e.cover_resource));
                require(l,*e.component&&*e.field&&*e.present&&bool(*e.slot)==bool(*e.resource)&&
                    bool(*e.cover_slot)==bool(*e.cover_resource)&&(!*e.cover_slot||*e.missing)&&
                    (!*e.missing||strcmp(e.present,e.missing))&&visual_find_material(c,e.present,&m)&&
                    (!*e.missing||visual_find_material(c,e.missing,&m)),"invalid region section");
                // Intact sections partition one core: material and LOD
                // thresholds must agree, otherwise a mixed-level seam can
                // appear despite individually valid native meshes.
                const char *core=r.mesh;
                if(*e.slot){
                    core=nullptr;
                    for(uint32_t k=0;k<r.wearable_count;++k)if(!strcmp(r.wearables[k].slot,e.slot)&&!strcmp(r.wearables[k].resource,e.resource)){
                        core=r.wearables[k].mesh;break;
                    }
                }
                // A section-only wearable has an explicit slot/resource binding
                // but no common geometry. Its first intact section determines
                // the shared material and LOD policy for its other sections.
                require(l,core,"region section has no matching core");
                if(!*core){
                    core=e.present;
                    for(uint32_t k=0;k<j;++k)
                        if(!strcmp(sections[k].slot,e.slot)&&!strcmp(sections[k].resource,e.resource)){
                            core=sections[k].present;break;
                        }
                }
                uint32_t core_id{},part_id{};
                require(l,visual_find_binding(c,core,&core_id)&&visual_find_binding(c,e.present,&part_id),"region section has no matching core");
                const auto &core_binding=c.bindings[core_id],&part_binding=c.bindings[part_id];
                require(l,core_binding.material==part_binding.material&&core_binding.lod_count==part_binding.lod_count,"region section material/LOD differs from core");
                for(uint32_t k=0;k<core_binding.lod_count;++k)
                    require(l,core_binding.lods[k].min_pixels==part_binding.lods[k].min_pixels,"region section LOD threshold differs from core");
                require(l,strcmp(r.mesh,e.present)&&(!*e.missing||strcmp(r.mesh,e.missing)),"region repeats body core mesh");
                for(uint32_t k=0;k<r.wearable_count;++k)
                    require(l,strcmp(r.wearables[k].mesh,e.present)&&(!*e.missing||strcmp(r.wearables[k].mesh,e.missing)),"region repeats wearable core mesh");
                for(uint32_t k=0;k<j;++k){
                    const auto &previous=sections[k];
                    require(l,strcmp(previous.component,e.component)||strcmp(previous.field,e.field)||strcmp(previous.slot,e.slot)||strcmp(previous.resource,e.resource),"duplicate region section");
                    require(l,strcmp(previous.present,e.present)&&(!*previous.missing||strcmp(previous.missing,e.present))&&
                        (!*e.missing||(strcmp(previous.present,e.missing)&&(!*previous.missing||strcmp(previous.missing,e.missing)))),"repeated section mesh");
                }
                lua_pop(l,1);
            }
            lua_pop(l,1);
        }
        for(uint32_t j=0;j<r.wearable_count;++j){
            const auto &item=r.wearables[j];
            if(*item.mesh)continue;
            bool found=false;
            for(uint32_t k=0;k<r.section_count&&!found;++k)
                found=!strcmp(r.sections[k].slot,item.slot)&&!strcmp(r.sections[k].resource,item.resource);
            require(l,found,"section-only wearable has no region section");
        }
        r.cosmetic_combinations=1;
        lua_read::field(l,t,"cosmetics");const bool has_cosmetics=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_cosmetics){
            r.cosmetic_count=array(l,t,"cosmetics",max_array_size<VisualCosmeticDef>());
            auto *groups=static_cast<VisualCosmeticDef *>(assets::asset_allocate(p.arena,size_t(r.cosmetic_count)*sizeof(VisualCosmeticDef),alignof(VisualCosmeticDef)));
            require(l,!r.cosmetic_count||groups,"cosmetic group budget");r.cosmetics=groups;
            for(uint32_t j=0;j<r.cosmetic_count;++j){
                lua_rawgeti(l,-1,int(j+1));require(l,lua_istable(l,-1),"cosmetic group table");const int gt=lua_gettop(l);
                auto &g=groups[j];g={};string(l,gt,"id",g.id,sizeof(g.id));optional_string_field(l,gt,"hidden_by_slot",g.hidden_by_slot,sizeof(g.hidden_by_slot));
                g.choice_count=array(l,gt,"choices",max_array_size<VisualCosmeticChoiceDef>());
                require(l,g.choice_count&&r.cosmetic_combinations<=UINT64_MAX/g.choice_count,"appearance combination limit");
                r.cosmetic_combinations*=g.choice_count;
                auto *choices=static_cast<VisualCosmeticChoiceDef *>(assets::asset_allocate(p.arena,size_t(g.choice_count)*sizeof(VisualCosmeticChoiceDef),alignof(VisualCosmeticChoiceDef)));
                require(l,choices,"cosmetic choice budget");g.choices=choices;
                for(uint32_t k=0;k<g.choice_count;++k){
                    lua_rawgeti(l,-1,int(k+1));require(l,lua_istable(l,-1),"cosmetic choice table");const int ct=lua_gettop(l);
                    auto &v=choices[k];v={};string(l,ct,"id",v.id,sizeof(v.id));optional_string_field(l,ct,"mesh",v.mesh,sizeof(v.mesh));
                    require(l,!*v.mesh||visual_find_material(c,v.mesh,&m),"missing cosmetic mesh binding");lua_pop(l,1);
                }
                lua_pop(l,1);
                qsort(choices,g.choice_count,sizeof(VisualCosmeticChoiceDef),[](const void *a,const void *b){return strcmp(static_cast<const VisualCosmeticChoiceDef *>(a)->id,static_cast<const VisualCosmeticChoiceDef *>(b)->id);});
                for(uint32_t k=1;k<g.choice_count;++k)require(l,strcmp(choices[k-1].id,choices[k].id),"duplicate cosmetic choice");
                lua_pop(l,1);
            }
            lua_pop(l,1);
            if(r.cosmetic_count)qsort(groups,r.cosmetic_count,sizeof(VisualCosmeticDef),[](const void *a,const void *b){return strcmp(static_cast<const VisualCosmeticDef *>(a)->id,static_cast<const VisualCosmeticDef *>(b)->id);});
            for(uint32_t j=1;j<r.cosmetic_count;++j)require(l,strcmp(groups[j-1].id,groups[j].id),"duplicate cosmetic group");
        }
        if(r.cargo_count){
            const char *bounds_keys[]{"cargo_bounds_min","cargo_bounds_max"};
            float *bounds_dest[]{r.cargo_bounds_min,r.cargo_bounds_max};
            for(unsigned j=0;j<2;++j){
                require(l,array(l,t,bounds_keys[j],3)==3,"cargo bounds");
                for(unsigned k=0;k<3;++k){lua_rawgeti(l,-1,int(k+1));const double value=lua_tonumber(l,-1);
                    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(value)&&fabs(value)<=FLT_MAX,"cargo bounds value");
                    bounds_dest[j][k]=float(value);lua_pop(l,1);}
                lua_pop(l,1);
            }
            for(unsigned j=0;j<3;++j)require(l,r.cargo_bounds_min[j]<=r.cargo_bounds_max[j],"invalid cargo bounds");
        }
        lua_pop(l,1);
    }
    lua_pop(l,1);if(c.actor_rig_count)qsort(rigs,c.actor_rig_count,sizeof(VisualActorRig),[](const void *a,const void *b){return strcmp(static_cast<const VisualActorRig *>(a)->id,static_cast<const VisualActorRig *>(b)->id);});
    for(uint32_t i=1;i<c.actor_rig_count;++i)require(l,strcmp(rigs[i-1].id,rigs[i].id)!=0,"duplicate actor visual profile ID");
    c.actor_rigs=rigs;
    lua_read::field(l,1,"actor_profile_refs");const bool has_refs=!lua_isnil(l,-1);lua_pop(l,1);
    if(has_refs){
        c.actor_profile_ref_count=array(l,1,"actor_profile_refs",max_array_size<VisualProfileRef>());
        auto *refs=static_cast<VisualProfileRef *>(assets::asset_allocate(p.arena,
            size_t(c.actor_profile_ref_count)*sizeof(VisualProfileRef),alignof(VisualProfileRef)));
        require(l,!c.actor_profile_ref_count||refs,"actor profile reference budget");
        for(uint32_t i=0;i<c.actor_profile_ref_count;++i){
            lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);
            lua_read::keys(l,t,{"prefab","profile"});
            auto &ref=refs[i];ref={};char key[sizeof(VisualActorRig::id)]{};
            string(l,t,"prefab",ref.prefab,sizeof(ref.prefab));string(l,t,"profile",key,sizeof(key));
            require(l,lua_read::key_valid(ref.prefab,strlen(ref.prefab))&&lua_read::key_valid(key,strlen(key)),
                    "invalid actor visual prefab/profile key");
            const auto *profile=visual_find_profile(c,key);
            require(l,profile,"unknown actor visual profile reference");
            ref.profile=uint32_t(profile-rigs);lua_pop(l,1);
        }
        lua_pop(l,1);
        if(c.actor_profile_ref_count)qsort(refs,c.actor_profile_ref_count,sizeof(VisualProfileRef),[](const void *a,const void *b){
            return strcmp(static_cast<const VisualProfileRef *>(a)->prefab,static_cast<const VisualProfileRef *>(b)->prefab);
        });
        for(uint32_t i=1;i<c.actor_profile_ref_count;++i)
            require(l,strcmp(refs[i-1].prefab,refs[i].prefab)!=0,"duplicate actor visual prefab reference");
        c.actor_profile_refs=refs;
    }
    p.assigned=true;return 0;
}
assets::AssetError decode_visuals(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out) {
    if(!in.bytes||!in.size||in.size>source_limit)return {assets::ASSET_DECODE,0};
    auto *v=static_cast<VisualConfig *>(assets::asset_allocate(arena,sizeof(VisualConfig),alignof(VisualConfig)));
    if(!v)return {assets::asset_allocation_status(arena),0};
    *v={};VisualParse p{arena,v,false};char error[256]{};
    auto *vm=script::script_create({8*1024*1024,source_limit,1000000},error,sizeof(error));
    const bool ok=vm&&script::script_register(vm,nullptr,"visual_config",parse_visuals,&p,error,sizeof(error))==script::SCRIPT_OK&&
        script::script_load(vm,in.path,reinterpret_cast<const char *>(in.bytes),in.size,error,sizeof(error))==script::SCRIPT_OK&&p.assigned;
    script::script_destroy(vm);
    if(!ok){fprintf(stderr,"Visual config: %s\n",error);return {assets::ASSET_DECODE,0};}
    *out=v;return {assets::ASSET_OK,0};
}
} // namespace
assets::AssetLoader visual_config_loader() { return {decode_visuals,nullptr,nullptr,nullptr}; }
bool visual_appearance_matches(const VisualActorRig &rig,const AppearanceLayout *layout){
    if(!layout)return rig.cosmetic_count==0;
    if(rig.cosmetic_count!=layout->count||rig.cosmetic_combinations!=layout->combinations)return false;
    for(uint32_t i=0;i<layout->count;++i){
        const auto &native=layout->groups[i];const auto &art=rig.cosmetics[i];
        if(strcmp(native.id,art.id)||native.count!=art.choice_count)return false;
        for(uint32_t j=0;j<native.count;++j)if(strcmp(native.choices[j].id,art.choices[j].id))return false;
    }
    return true;
}
const VisualActorRig *visual_find_profile(const VisualConfig &c,const char *profile) {
    if(!profile)return nullptr;
    uint32_t lo=0,hi=c.actor_rig_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.actor_rigs[mid].id,profile)<0)lo=mid+1;else hi=mid;}
    return lo<c.actor_rig_count&&!strcmp(c.actor_rigs[lo].id,profile)?c.actor_rigs+lo:nullptr;
}
const VisualActorRig *visual_find_actor_rig(const VisualConfig &c,const char *prefab) {
    if(!prefab)return nullptr;
    uint32_t lo=0,hi=c.actor_profile_ref_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.actor_profile_refs[mid].prefab,prefab)<0)lo=mid+1;else hi=mid;}
    if(lo>=c.actor_profile_ref_count)return nullptr;
    const auto &ref=c.actor_profile_refs[lo];
    return !strcmp(ref.prefab,prefab)&&ref.profile<c.actor_rig_count?c.actor_rigs+ref.profile:nullptr;
}
const char *visual_find_deposit_model(const VisualConfig &c,const char *resource) {
    if(!resource)return nullptr;
    uint32_t lo=0,hi=c.deposit_model_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.deposit_models[mid].resource,resource)<0)lo=mid+1;else hi=mid;}
    return lo<c.deposit_model_count&&!strcmp(c.deposit_models[lo].resource,resource)?c.deposit_models[lo].mesh:nullptr;
}
bool visual_find_binding(const VisualConfig &c,const char *mesh,uint32_t *out) {
    if(!mesh||!out)return false;
    uint32_t lo=0,hi=c.binding_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.bindings[mid].mesh,mesh)<0)lo=mid+1;else hi=mid;}
    if(lo==c.binding_count||strcmp(c.bindings[lo].mesh,mesh))return false;
    *out=lo;return true;
}
bool visual_find_material(const VisualConfig &c,const char *mesh,uint32_t *out) {
    uint32_t index{};if(!out||!visual_find_binding(c,mesh,&index))return false;
    *out=c.bindings[index].material;return true;
}
} // namespace veingine::examples::veinbash
