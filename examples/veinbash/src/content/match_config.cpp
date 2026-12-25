#include "content/match_config.hpp"
#include "content/lua_read.hpp"
#include "veingine/script/native.hpp"
#include <stdlib.h>
#include <stdio.h>
namespace veingine::examples::veinbash {
namespace {
using namespace lua_read;
constexpr size_t source_limit=64*1024,mib=1024*1024;
struct Parse {assets::AssetArena *arena;MatchConfig *out;bool assigned;};
template<typename T>T *allocate(lua_State *l,Parse &p,uint32_t n){
    if(!n)return nullptr;
    require(l,n<=SIZE_MAX/sizeof(T),"match allocation overflow");
    auto *v=static_cast<T *>(assets::asset_allocate(p.arena,size_t(n)*sizeof(T),alignof(T)));
    require(l,v!=nullptr,"match arena budget");return v;
}
const char *key(lua_State *l,Parse &p,int t,const char *field){
    char temp[128]{};string(l,t,field,temp,sizeof(temp));const auto n=strlen(temp);
    require(l,key_valid(temp,n),"invalid match identifier");
    auto *v=allocate<char>(l,p,uint32_t(n+1));memcpy(v,temp,n+1);return v;
}
void name(lua_State *l,int t,const char *field,char *out,size_t cap){
    string(l,t,field,out,cap);require(l,key_valid(out,strlen(out)),"invalid appearance identifier");
}
bool present(lua_State *l,int t,const char *k){field(l,t,k);const bool has=!lua_isnil(l,-1);lua_pop(l,1);return has;}
bool boolean(lua_State *l,int t,const char *k){field(l,t,k);require(l,lua_isboolean(l,-1),k);const bool v=lua_toboolean(l,-1);lua_pop(l,1);return v;}
void appearance_layouts(lua_State *l,Parse &p,MatchConfig &c){
    c.appearance_count=array(l,1,"appearances",max_array_size<AppearanceLayout>());
    auto *layouts=allocate<AppearanceLayout>(l,p,c.appearance_count);c.appearances=layouts;
    for(uint32_t i=0;i<c.appearance_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"race","groups"});
        auto &a=layouts[i];a={};name(l,t,"race",a.race,sizeof(a.race));a.combinations=1;
        a.count=array(l,t,"groups",max_array_size<AppearanceGroup>());
        auto *groups=allocate<AppearanceGroup>(l,p,a.count);a.groups=groups;
        for(uint32_t j=0;j<a.count;++j){
            lua_rawgeti(l,-1,int(j+1));const int gt=lua_gettop(l);keys(l,gt,{"id","choices"});
            auto &g=groups[j];g={};name(l,gt,"id",g.id,sizeof(g.id));
            g.count=array(l,gt,"choices",max_array_size<AppearanceOption>());
            require(l,g.count&&a.combinations<=UINT64_MAX/g.count,"appearance combination overflow");
            a.combinations*=g.count;
            auto *choices=allocate<AppearanceOption>(l,p,g.count);g.choices=choices;
            for(uint32_t k=0;k<g.count;++k){
                lua_rawgeti(l,-1,int(k+1));string_at(l,-1,choices[k].id,sizeof(choices[k].id),"appearance choice");
                require(l,key_valid(choices[k].id,strlen(choices[k].id)),"invalid appearance choice");lua_pop(l,1);
            }
            qsort(choices,g.count,sizeof(*choices),[](const void *a,const void *b){return strcmp(static_cast<const AppearanceOption *>(a)->id,static_cast<const AppearanceOption *>(b)->id);});
            for(uint32_t k=1;k<g.count;++k)require(l,strcmp(choices[k-1].id,choices[k].id),"duplicate appearance choice");
            lua_pop(l,2);
        }
        if(a.count)qsort(groups,a.count,sizeof(*groups),[](const void *a,const void *b){return strcmp(static_cast<const AppearanceGroup *>(a)->id,static_cast<const AppearanceGroup *>(b)->id);});
        for(uint32_t j=1;j<a.count;++j)require(l,strcmp(groups[j-1].id,groups[j].id),"duplicate appearance group");
        for(uint32_t j=0;j<i;++j)require(l,strcmp(layouts[j].race,a.race),"duplicate appearance race");
        lua_pop(l,2);
    }
    lua_pop(l,1);
}
void anatomy_items(lua_State *l,Parse &p,int row,const char *name,const AnatomySupportDef **out,uint32_t *count){
    if(!present(l,row,name))return;
    *count=array(l,row,name,max_array_size<AnatomySupportDef>());require(l,*count,"empty anatomy equipment mapping");
    auto *items=allocate<AnatomySupportDef>(l,p,*count);*out=items;
    for(uint32_t k=0;k<*count;++k){
        lua_rawgeti(l,-1,int(k+1));const int at=lua_gettop(l);
        keys(l,at,{"slot","resource","floor"});
        items[k]={key(l,p,at,"slot"),key(l,p,at,"resource"),real(l,at,"floor",FLT_MIN,1)};
        lua_pop(l,1);
    }
    lua_pop(l,1);
}
void anatomy_layouts(lua_State *l,Parse &p,MatchConfig &c){
    const bool layouts=present(l,1,"anatomies"),budget=present(l,1,"anatomy_budget_kib");
    require(l,layouts==budget,"anatomies and anatomy budget must be authored together");
    if(!layouts)return;
    auto &config=c.anatomy;
    config.budget=size_t(integer(l,1,"anatomy_budget_kib",1,65536))*1024;
    config.count=array(l,1,"anatomies",max_array_size<AnatomyLayoutDef>());
    require(l,config.count,"anatomies must not be empty");
    auto *defs=allocate<AnatomyLayoutDef>(l,p,config.count);config.layouts=defs;
    for(uint32_t i=0;i<config.count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"component","parts","version"});
        auto &d=defs[i];d.component=key(l,p,t,"component");d.version=present(l,t,"version")?integer(l,t,"version",1,2):1;
        for(uint32_t j=0;j<i;++j)require(l,strcmp(defs[j].component,d.component),"duplicate anatomy component");
        d.count=array(l,t,"parts",max_array_size<AnatomyPartDef>());require(l,d.count,"empty anatomy parts");
        auto *parts=allocate<AnatomyPartDef>(l,p,d.count);d.parts=parts;
        for(uint32_t j=0;j<d.count;++j){
            lua_rawgeti(l,-1,int(j+1));const int row=lua_gettop(l);
            keys(l,row,{"field","capacity","hit_weight","attack_weight","supports","replacements","loss","parent","joint","fatal_on_detach","fatal_on_function_loss","fluid","locomotion_weight"});
            auto &part=parts[j];part={key(l,p,row,"field"),real(l,row,"capacity",FLT_MIN,FLT_MAX),
                real(l,row,"hit_weight",FLT_MIN,FLT_MAX),real(l,row,"attack_weight",0,FLT_MAX)};
            if(present(l,row,"locomotion_weight")){
                require(l,d.version==2,"locomotion weights require v2 anatomy");
                part.locomotion_weight=real(l,row,"locomotion_weight",0,FLT_MAX);
            }
            for(uint32_t k=0;k<j;++k)require(l,strcmp(parts[k].field,part.field),"duplicate anatomy field");
            anatomy_items(l,p,row,"supports",&part.supports,&part.support_count);
            anatomy_items(l,p,row,"replacements",&part.replacements,&part.replacement_count);
            const bool legacy=present(l,row,"loss"),joint=present(l,row,"joint"),parent=present(l,row,"parent");
            const bool fatal_detach=present(l,row,"fatal_on_detach"),fatal_function=present(l,row,"fatal_on_function_loss");
            require(l,d.version==1?(!joint&&!parent&&!fatal_detach&&!fatal_function):!legacy,"anatomy version/attachment grammar mismatch");
            if(parent)part.parent=key(l,p,row,"parent");
            if(present(l,row,"fluid")){
                require(l,d.version==2,"fluid requires v2 anatomy");field(l,row,"fluid");const int at=lua_gettop(l);
                keys(l,at,{"key","ul_per_tissue","cut_ul"});part.fluid={key(l,p,at,"key"),number(l,at,"ul_per_tissue",0,UINT32_MAX),uint32_t(integer(l,at,"cut_ul",0,UINT32_MAX))};
                require(l,part.fluid.ul_per_tissue>0||part.fluid.cut_ul,"empty fluid release");lua_pop(l,1);
            }
            if(fatal_detach){field(l,row,"fatal_on_detach");require(l,lua_isboolean(l,-1),"invalid fatal_on_detach");part.fatal_on_detach=lua_toboolean(l,-1)!=0;lua_pop(l,1);}
            if(fatal_function){field(l,row,"fatal_on_function_loss");require(l,lua_isboolean(l,-1),"invalid fatal_on_function_loss");part.fatal_on_function_loss=lua_toboolean(l,-1)!=0;lua_pop(l,1);}
            if(legacy||joint){
                field(l,row,legacy?"loss":"joint");const int at=lua_gettop(l);
                auto &loss=part.loss;loss.enabled=true;
                if(legacy){
                    keys(l,at,{"threshold","slots"});loss.threshold=real(l,at,"threshold",0,1);
                    require(l,loss.threshold<1,"loss threshold must be below full function");
                }else{
                    keys(l,at,{"field","capacity","slots"});loss.connection_field=key(l,p,at,"field");
                    loss.connection_capacity=real(l,at,"capacity",FLT_MIN,FLT_MAX);
                    require(l,parent,"detachable joint requires a parent region");
                }
                loss.count=array(l,at,"slots",max_array_size<const char *>());
                auto **slots=allocate<const char *>(l,p,loss.count);loss.slots=slots;
                for(uint32_t k=0;k<loss.count;++k){
                    char name[128]{};lua_rawgeti(l,-1,int(k+1));string_at(l,-1,name,sizeof(name),"dependent slot");
                    const auto n=strlen(name);require(l,key_valid(name,n),"invalid dependent slot");auto *copy=allocate<char>(l,p,uint32_t(n+1));
                    memcpy(copy,name,n+1);slots[k]=copy;
                    for(uint32_t q=0;q<k;++q)require(l,strcmp(slots[q],slots[k]),"duplicate dependent slot");
                    lua_pop(l,1);
                }
                lua_pop(l,2);
            }
            lua_pop(l,1);
        }
        lua_pop(l,2);
    }
    lua_pop(l,1);
}
void locomotion_profiles(lua_State *l,Parse &p,MatchConfig &c){
    const bool profiles=present(l,1,"locomotion_profiles"),budget=present(l,1,"locomotion_budget_kib");
    require(l,profiles==budget,"locomotion profiles and budget must be authored together");
    if(!profiles)return;
    auto &config=c.locomotion;
    config.budget=size_t(integer(l,1,"locomotion_budget_kib",1,65536))*1024;
    config.count=array(l,1,"locomotion_profiles",max_array_size<LocomotionProfileDef>());
    require(l,config.count,"locomotion profiles must not be empty");
    auto *defs=allocate<LocomotionProfileDef>(l,p,config.count);config.profiles=defs;
    for(uint32_t i=0;i<config.count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"id","load_curve"});
        auto &d=defs[i];d={};d.key=key(l,p,t,"id");
        for(uint32_t j=0;j<i;++j)require(l,strcmp(defs[j].key,d.key),"duplicate locomotion profile");
        if(present(l,t,"load_curve")){
            d.count=array(l,t,"load_curve",max_array_size<LocomotionPoint>());
            require(l,d.count>=2,"burden curve requires endpoints");
            auto *points=allocate<LocomotionPoint>(l,p,d.count);d.curve=points;
            for(uint32_t j=0;j<d.count;++j){
                lua_rawgeti(l,-1,int(j+1));const int row=lua_gettop(l);keys(l,row,{"load","speed"});
                points[j]={real(l,row,"load",0,1),real(l,row,"speed",0,1)};lua_pop(l,1);
            }
            require(l,locomotion_curve_valid(d.curve,d.count),"invalid monotone burden curve");lua_pop(l,1);
        }
        lua_pop(l,1);
    }
    lua_pop(l,1);
}
int parse(lua_State *l){
    auto &p=*static_cast<Parse *>(script::script_native_context(l));require(l,!p.assigned&&lua_istable(l,1),"one match_config table required");
    auto &c=*p.out;
    keys(l,1,{"players","spawns","appearances","tick_hz","max_entities","max_components","max_archetypes","route_count","flow_budget_mib","terrain_budget_mib","identity_budget_mib","fog_budget_mib","workers","job_grain","job_min_items","job_min_cost","estimated_move_cost","inventory_stacks","inventory_terms","inventory_instances","inventory_budget_mib","economy_budget_mib","construction_limit","actor_limit","body_limit","corpse_loot_range","order_queue_capacity","order_queue_budget_mib","detour_near_metres","detour_max_metres","anatomies","anatomy_budget_kib","damage","surface_stains","locomotion_profiles","locomotion_budget_kib","armor","initial_containers","initial_instances","ground_item_reach","inventory_ground_stacks"});
#define I(member,key,lo,hi) c.member=integer(l,1,key,lo,hi)
#define B(member,key,lo,hi) c.member=size_t(integer(l,1,key,lo,hi))*mib
    c.step_ns=1000000000ULL/integer(l,1,"tick_hz",15,240);
    I(world.ecs.max_entities,"max_entities",1,10000000);I(world.ecs.max_components,"max_components",1,65536);I(world.ecs.max_archetypes,"max_archetypes",1,65536);
    I(actors.max_actors,"actor_limit",1,1000000);I(actors.max_bodies,"body_limit",c.actors.max_actors,c.world.ecs.max_entities);c.corpse_loot_range=real(l,1,"corpse_loot_range",0,FLT_MAX);
    if(present(l,1,"ground_item_reach"))c.ground_item_reach=real(l,1,"ground_item_reach",0,FLT_MAX);
    I(actors.max_routes,"route_count",1,64);
    B(actors.max_flow_bytes,"flow_budget_mib",1,64);B(world.terrain_bytes,"terrain_budget_mib",1,64);B(world.identity_bytes,"identity_budget_mib",1,512);
    require(l,uint64_t(c.actors.max_routes)*c.actors.max_flow_bytes<=256*mib,"aggregate flow budget exceeded");
    B(fog_bytes,"fog_budget_mib",1,256);I(jobs.worker_count,"workers",0,3);
    c.jobs.queue_capacity=size_t(c.jobs.worker_count+1)*4;
    I(jobs.grain,"job_grain",1,65536);I(jobs.min_parallel_items,"job_min_items",1,1000000);I(jobs.min_parallel_cost,"job_min_cost",1,100000000);
    I(actors.estimated_move_cost,"estimated_move_cost",1,1000000);
    c.actors.detour_near_metres=real(l,1,"detour_near_metres",.1f,16);
    c.actors.detour_max_metres=real(l,1,"detour_max_metres",c.actors.detour_near_metres,16);
    I(inventory.max_stacks,"inventory_stacks",1,INT_MAX);I(inventory.max_recipe_terms,"inventory_terms",1,INT_MAX);
    if(present(l,1,"inventory_instances"))I(inventory.max_instances,"inventory_instances",0,c.world.ecs.max_entities);
    if(present(l,1,"inventory_ground_stacks"))I(inventory.max_ground_stacks,"inventory_ground_stacks",0,c.world.ecs.max_entities);
    B(inventory.max_bytes,"inventory_budget_mib",1,256);B(economy_bytes,"economy_budget_mib",1,256);
    I(construction_limit,"construction_limit",0,4096);I(pending_orders,"order_queue_capacity",1,128);B(order_bytes,"order_queue_budget_mib",1,256);
#undef I
#undef B
    c.player_count=array(l,1,"players",max_array_size<MatchPlayerDef>());require(l,c.player_count,"match players required");
    auto *players=allocate<MatchPlayerDef>(l,p,c.player_count);c.players=players;
    for(uint32_t i=0;i<c.player_count;++i){lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"id","start","place_at_start"});
        players[i]={key(l,p,t,"id"),key(l,p,t,"start"),boolean(l,t,"place_at_start")};lua_pop(l,1);}
    lua_pop(l,1);
    qsort(players,c.player_count,sizeof(*players),[](const void *a,const void *b){return strcmp(static_cast<const MatchPlayerDef *>(a)->id,static_cast<const MatchPlayerDef *>(b)->id);});
    for(uint32_t i=1;i<c.player_count;++i)require(l,strcmp(players[i-1].id,players[i].id),"duplicate match player");
    require(l,uint64_t(c.actors.max_bodies)+2*uint64_t(c.player_count)+c.construction_limit<=c.world.ecs.max_entities,"match world capacity");
    appearance_layouts(l,p,c);
    anatomy_layouts(l,p,c);locomotion_profiles(l,p,c);
    if(present(l,1,"surface_stains")){field(l,1,"surface_stains");stain_content_read(l,-1,p.arena,&c.stains);lua_pop(l,1);}
    if(present(l,1,"damage")){field(l,1,"damage");damage_catalog_read(l,-1,p.arena,&c.damage);lua_pop(l,1);}
    if(present(l,1,"armor")){field(l,1,"armor");armor_config_read(l,-1,p.arena,c.damage,&c.armor);lua_pop(l,1);}
    const bool legacy_initial=present(l,1,"initial_containers"),generic_initial=present(l,1,"initial_instances");
    require(l,!(legacy_initial&&generic_initial),"choose one authored initial instance list");
    if(legacy_initial||generic_initial){
        c.initial_instance_count=array(l,1,legacy_initial?"initial_containers":"initial_instances",max_array_size<MatchInitialInstance>());
        require(l,c.initial_instance_count&&c.initial_instance_count<=c.inventory.max_instances,"initial instance supply budget");
        auto *items=allocate<MatchInitialInstance>(l,p,c.initial_instance_count);c.initial_instances=items;uint64_t total=0;
        for(uint32_t i=0;i<c.initial_instance_count;++i){
            lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"resource","owner","count"});
            auto &item=items[i];item.require_container=legacy_initial;item.resource=key(l,p,t,"resource");char owner[128]{};name(l,t,"owner",owner,sizeof(owner));
            uint32_t lo=0,hi=c.player_count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(players[mid].id,owner)<0)lo=mid+1;else hi=mid;}
            require(l,lo<c.player_count&&!strcmp(players[lo].id,owner)&&players[lo].place_at_start,"initial supply owner needs authored HQ");
            item.player=lo;const uint64_t count=integer(l,t,"count",1,c.inventory.max_instances);
            require(l,count<=c.inventory.max_instances-total,"initial instance supply budget");
            total+=count;item.count=uint32_t(count);lua_pop(l,1);
        }
        lua_pop(l,1);
    }
    c.spawn_count=array(l,1,"spawns",max_array_size<MatchSpawnDef>());
    require(l,c.spawn_count<=c.actors.max_actors,"initial deployment exceeds actor limit");
    auto *spawns=allocate<MatchSpawnDef>(l,p,c.spawn_count);c.spawns=spawns;
    for(uint32_t i=0;i<c.spawn_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);keys(l,t,{"definition","owner","x","z","body_scale","appearance_seed","appearance"});
        auto &s=spawns[i];s={};s.prefab=key(l,p,t,"definition");char owner[128]{};name(l,t,"owner",owner,sizeof(owner));
        uint32_t lo=0,hi=c.player_count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(players[mid].id,owner)<0)lo=mid+1;else hi=mid;}
        require(l,lo<c.player_count&&!strcmp(players[lo].id,owner),"unknown spawn owner");s.player=lo;
        s.x=real(l,t,"x",-1e6f,1e6f);s.z=real(l,t,"z",-1e6f,1e6f);
        if(present(l,t,"body_scale"))s.body_scale=real(l,t,"body_scale",.000001f,FLT_MAX);
        if(present(l,t,"appearance_seed"))s.appearance_seed=integer(l,t,"appearance_seed",1,UINT64_C(9007199254740991));
        if(present(l,t,"appearance")){
            s.appearance_count=array(l,t,"appearance",max_array_size<MatchAppearanceChoice>());
            auto *choices=allocate<MatchAppearanceChoice>(l,p,s.appearance_count);s.appearance=choices;
            for(uint32_t j=0;j<s.appearance_count;++j){lua_rawgeti(l,-1,int(j+1));const int at=lua_gettop(l);keys(l,at,{"group","choice"});
                name(l,at,"group",choices[j].group,sizeof(choices[j].group));name(l,at,"choice",choices[j].choice,sizeof(choices[j].choice));lua_pop(l,1);}
            lua_pop(l,1);
            if(s.appearance_count)qsort(choices,s.appearance_count,sizeof(*choices),[](const void *a,const void *b){return strcmp(static_cast<const MatchAppearanceChoice *>(a)->group,static_cast<const MatchAppearanceChoice *>(b)->group);});
            for(uint32_t j=1;j<s.appearance_count;++j)require(l,strcmp(choices[j-1].group,choices[j].group),"duplicate appearance selection");
        }
        lua_pop(l,1);
    }
    lua_pop(l,1);p.assigned=true;return 0;
}
assets::AssetError decode(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out){
    if(!in.bytes||!in.size||in.size>source_limit)return {assets::ASSET_DECODE,0};
    auto *c=static_cast<MatchConfig *>(assets::asset_allocate(arena,sizeof(MatchConfig),alignof(MatchConfig)));
    if(!c)return {assets::asset_allocation_status(arena),0};
    *c={};Parse p{arena,c,false};char error[256]{};
    auto *vm=script::script_create({8*mib,source_limit,1000000},error,sizeof(error));
    const bool ok=vm&&script::script_register(vm,nullptr,"match_config",parse,&p,error,sizeof(error))==script::SCRIPT_OK&&
        script::script_load(vm,in.path,reinterpret_cast<const char *>(in.bytes),in.size,error,sizeof(error))==script::SCRIPT_OK&&p.assigned;
    script::script_destroy(vm);if(!ok){fprintf(stderr,"Match config: %s\n",error);return {assets::ASSET_DECODE,0};}
    *out=c;return {assets::ASSET_OK,0};
}
}
assets::AssetLoader match_config_loader(){return {decode,nullptr,nullptr,nullptr};}
}
