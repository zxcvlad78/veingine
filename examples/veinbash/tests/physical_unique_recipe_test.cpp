#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/match/match_save.hpp"
#include "simulation/world/world_identity.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical unique recipe line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*14 do costs[i]=1 end
return {version=3,prefabs={
 {id='ore',components={item_mass={unit_mass=.5},storage_footprint={width=2,height=1,max_stack=3,rotatable=true}}},
 {id='bar',components={item_mass={unit_mass=.5},storage_footprint={width=1,height=1,max_stack=3,rotatable=false}}},
 {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=12,mass_kg=10},storage_grid={width=3,height=2},storage_footprint={width=2,height=2,max_stack=1,rotatable=false}}},
 {id='tool',components={instance_item={},item_mass={unit_mass=.5},storage_footprint={width=1,height=2,max_stack=1,rotatable=true},durability={current=87,maximum=100}}},
 {id='living_token',components={instance_item={},item_mass={unit_mass=.5},health={hp=10}}},
 {id='worker',components={physical_inventory={},body_lift={max_kg=4},motion={speed=2,radius=.2},vision={sight=8},health={hp=10}}},
 {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=20,rows=14,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-5.5,z=-3.5},{id='b',building='hall',x=4.5,z=3.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='back',items={'pack'}},{id='grip',items={'bar','ore','tool'},grip={units=2,mass_kg=1}},{id='tool',items={'tool'}}}}},
 deposits={{id='ore_a',resource='ore',quantity=20,x=-3,z=-1,interact_range=1,work_ns=100000000},
 {id='ore_b',resource='ore',quantity=20,x=5,z=0,interact_range=1,work_ns=100000000}},
 recipes={{id='forge_kit',building='hall',duration_ns=120000000,inputs={{resource='ore',quantity=2}},
 outputs={{resource='bar',quantity=1},{resource='pack',quantity=1},{resource='tool',quantity=1}}}},
 construction_plans={},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=true}},
 spawns={{definition='worker',owner='alpha',x=-4,z=-3.5},{definition='worker',owner='beta',x=6,z=3.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=80,max_archetypes=112,
 actor_limit=4,body_limit=8,corpse_loot_range=1.5,route_count=4,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=4,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,ground_item_reach=2,inventory_ground_stacks=4})
)LUA";
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key,const char *source=nullptr,size_t bytes=0){
    a::AssetHandle h{};a::AssetInfo info{};
    const auto rc=source?a::asset_request_memory(server,type,key,0,source,bytes,&h):a::asset_request(server,type,key,0,&h);
    if(rc!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Asset failure: %s\n",key);abort();}
    return h;
}
struct Home {e::EcsEntity owner{},actor{},building{};uint64_t owner_id{},actor_id{},building_id{};};
bool identify(v::MatchRuntime &m,Home &home,uint32_t player){
    home.owner=m.players[player].entity;home.actor=m.initial_entities[player];
    const auto *p=static_cast<const v::Player *>(e::ecs_get_const(m.world.ecs,home.owner,m.world.player));if(!p)return false;
    home.building=p->headquarters;
    home.owner_id=v::world_identity(m.world,home.owner);home.actor_id=v::world_identity(m.world,home.actor);home.building_id=v::world_identity(m.world,home.building);
    return home.owner_id&&home.actor_id&&home.building_id;
}
bool rebind(v::MatchRuntime &m,Home &h){
    h.owner=v::world_resolve_identity(m.world,h.owner_id);h.actor=v::world_resolve_identity(m.world,h.actor_id);h.building=v::world_resolve_identity(m.world,h.building_id);
    return h.owner.generation&&h.actor.generation&&h.building.generation;
}
bool qty(v::MatchRuntime &m,e::EcsEntity stock,uint32_t resource,uint64_t expected){
    uint64_t q{};return v::inventory_quantity(v::logistics_inventory(m.logistics),stock,resource,&q)&&q==expected;
}
bool gather(v::MatchRuntime &m,const Home &h,uint32_t deposit,uint32_t ore,uint64_t amount){
    auto *stock=v::logistics_inventory(m.logistics);uint64_t got{},left{},after{};const auto source=v::logistics_deposit_entity(m.logistics,deposit);
    if(!v::inventory_deposit_remaining(stock,source,&left)||!veinbash_test::order(m,h.actor,{v::ORDER_GATHER,source,h.building}))return false;
    for(uint32_t t=0;t<4000;++t){
        if(!v::match_tick(&m)||!v::inventory_quantity(stock,h.building,ore,&got))return false;
        if(got==amount)return v::inventory_deposit_remaining(stock,source,&after)&&after<left&&
            veinbash_test::order(m,h.actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(m,h.actor,h.building);
        if(got>amount)return false;
    }
    return false;
}
bool terminal(v::MatchRuntime &m,e::EcsEntity building,v::RecipeTask *out){
    for(uint32_t i=0;i<32;++i){
        if(!v::match_tick(&m)||!v::logistics_recipe_task(m.logistics,building,out))return false;
        if(out->phase!=v::RECIPE_RUNNING)return true;
    }
    return false;
}
bool capture_file(const char *path,uint8_t **out,size_t *size){
    FILE *f=fopen(path,"rb");if(!f)return false;
    bool ok=fseek(f,0,SEEK_END)==0;const long bytes=ok?ftell(f):0;ok=bytes>0&&fseek(f,0,SEEK_SET)==0;
    auto *data=ok?static_cast<uint8_t *>(malloc(size_t(bytes))):nullptr;
    ok=data&&fread(data,1,size_t(bytes),f)==size_t(bytes)&&fgetc(f)==EOF;
    const bool closed=fclose(f)==0;if(!ok||!closed){free(data);return false;}
    *out=data;*size=size_t(bytes);return true;
}
bool exact_save_reload(v::MatchRuntime **m,const char *path,uint64_t fingerprint,const v::Content *c,const v::EconomyContent *raw,
        const v::EnvironmentConfig *weather,const v::MatchConfig &cfg){
    const v::MatchSaveLimits budget{4<<20,4<<20,2048};
    uint8_t *one{},*two{};size_t first{},second{};
    const bool ok=v::match_save_file(**m,path,fingerprint,budget)==v::MATCH_SAVE_OK&&capture_file(path,&one,&first)&&
        v::match_load_file(m,path,fingerprint,budget,c,raw,weather,cfg)==v::MATCH_SAVE_OK&&
        v::match_save_file(**m,path,fingerprint,budget)==v::MATCH_SAVE_OK&&capture_file(path,&two,&second)&&first==second&&!memcmp(one,two,first);
    free(one);free(two);return ok;
}
}
int main(int argc,char **argv){
    CHECK(argc==2);v::ContentLimits limits{128,1<<20,2<<20,65536,1000000};limits.physical_inventory_profile=true;limits.storage_grid_profile=true;
    v::Content c{};char error[512]{};CHECK(v::content_load(&c,scenario,sizeof(scenario)-1,limits,error,sizeof(error)));
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    const auto eh=request(assets,et,"recipe-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"recipe-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(raw&&cfg&&weather&&raw->recipe_count==1);
    // Source authoring refuses unique inputs and animated/non-passive output.
    v::EconomyDefinitions resolved{};CHECK(v::economy_resolve(*raw,c,&resolved,cfg->economy_bytes,error,sizeof(error)));
    uint32_t unique_outputs{};CHECK(v::economy_recipe_unique_outputs(c,resolved.recipes[0],&unique_outputs)&&unique_outputs==2);
    v::EconomyContent invalid=*raw;v::RecipeDef bad=raw->recipes[0];invalid.recipes=&bad;
    const v::EconomyQuantityDef unique_input{"pack",1},active_output{"living_token",1};
    bad.inputs=&unique_input;bad.input_count=1;CHECK(!v::economy_resolve(invalid,c,&resolved,cfg->economy_bytes,error,sizeof(error)));
    bad=raw->recipes[0];bad.outputs=&active_output;bad.output_count=1;CHECK(!v::economy_resolve(invalid,c,&resolved,cfg->economy_bytes,error,sizeof(error)));
    v::economy_definitions_destroy(&resolved);
    auto too_small=*cfg;too_small.inventory.max_instances=1;
    CHECK(!v::match_create(&c,raw,weather,too_small,{},error,sizeof(error))&&strstr(error,"unique instance capacity"));
    too_small=*cfg;too_small.inventory.max_bytes=sizeof(uint64_t);
    CHECK(!v::match_create(&c,raw,weather,too_small,{},error,sizeof(error)));
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    Home alpha{},beta{};CHECK(identify(*m,alpha,0)&&identify(*m,beta,1));
    uint32_t ore{},bar{},pack{},tool{},recipe{};CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"bar",&bar)&&
        v::content_find_resource(c,"pack",&pack)&&v::content_find_resource(c,"tool",&tool)&&v::economy_recipe_index(m->economy,"forge_kit",&recipe));
    auto *stock=v::logistics_inventory(m->logistics);const auto duration=m->economy.recipes[recipe].duration_ns;
    CHECK(v::match_recipe_start(m,alpha.owner,alpha.building,recipe)==v::LOGISTICS_INSUFFICIENT&&
          v::match_recipe_start(m,beta.owner,alpha.building,recipe)==v::LOGISTICS_OWNER&&gather(*m,alpha,0,ore,2));
    v::RecipeTask task{};
    CHECK(v::match_recipe_start(m,alpha.owner,alpha.building,recipe)==v::LOGISTICS_OK&&
          v::match_recipe_start(m,alpha.owner,alpha.building,recipe)==v::LOGISTICS_INVALID&&v::match_tick(m)&&
          v::logistics_recipe_task(m->logistics,alpha.building,&task)&&task.phase==v::RECIPE_RUNNING&&task.elapsed_ns<duration&&
          qty(*m,alpha.building,ore,2)&&qty(*m,alpha.building,pack,0));
    // Withdraw real material into a compatible native grip during the recipe.
    const v::InventoryEndpoint grip{alpha.actor,1},store{alpha.building,v::inventory_no_item};
    CHECK(v::inventory_transfer_endpoint(stock,alpha.owner,store,grip,{ore,1})==v::INVENTORY_OK&&v::match_tick(m)&&
          v::logistics_recipe_task(m->logistics,alpha.building,&task)&&task.phase==v::RECIPE_PAUSED&&task.status==v::LOGISTICS_INSUFFICIENT&&!task.elapsed_ns&&
          qty(*m,alpha.building,ore,1)&&qty(*m,alpha.building,pack,0)&&v::inventory_transfer_endpoint(stock,alpha.owner,grip,store,{ore,1})==v::INVENTORY_OK);
    CHECK(v::match_recipe_start(m,alpha.owner,alpha.building,recipe)==v::LOGISTICS_OK&&v::match_tick(m)&&
          v::match_recipe_cancel(m,beta.owner,alpha.building)==v::LOGISTICS_OWNER&&
          v::match_recipe_cancel(m,alpha.owner,alpha.building)==v::LOGISTICS_OK&&
          !v::logistics_recipe_task(m->logistics,alpha.building,&task)&&qty(*m,alpha.building,ore,2));
    v::InventoryTotals total{};CHECK(v::inventory_totals(stock,alpha.building,&total));const auto capacity=total.capacity;
    const v::InventoryCapacity tight{total.units,capacity.mass_kg};
    CHECK(e::ecs_set(m->world.ecs,alpha.building,m->world.inventory_capacity,&tight)==e::ECS_OK&&
          v::match_recipe_start(m,alpha.owner,alpha.building,recipe)==v::LOGISTICS_OK&&terminal(*m,alpha.building,&task)&&
          task.phase==v::RECIPE_PAUSED&&task.status==v::LOGISTICS_CAPACITY&&task.elapsed_ns==duration&&
          qty(*m,alpha.building,ore,2)&&qty(*m,alpha.building,bar,0)&&qty(*m,alpha.building,pack,0)&&
          e::ecs_set(m->world.ecs,alpha.building,m->world.inventory_capacity,&capacity)==e::ECS_OK);
    // Mid-recipe V4 exact save/resume. No actual output or ingredient consumed
    // until the authoritative elapsed duration is reached.
    CHECK(v::match_recipe_start(m,alpha.owner,alpha.building,recipe)==v::LOGISTICS_OK&&v::match_tick(m)&&v::match_tick(m)&&
          v::logistics_recipe_task(m->logistics,alpha.building,&task)&&task.elapsed_ns<duration&&qty(*m,alpha.building,ore,2));
    const auto elapsed=task.elapsed_ns;char path[]="/tmp/veinbash-unique-recipe-XXXXXX";const int fd=mkstemp(path);CHECK(fd>=0&&close(fd)==0);
    constexpr uint64_t fingerprint=UINT64_C(0x731957344);
    CHECK(exact_save_reload(&m,path,fingerprint,&c,raw,weather,*cfg)&&rebind(*m,alpha)&&rebind(*m,beta));
    stock=v::logistics_inventory(m->logistics);
    CHECK(v::logistics_recipe_task(m->logistics,alpha.building,&task)&&task.phase==v::RECIPE_RUNNING&&task.elapsed_ns==elapsed&&
          terminal(*m,alpha.building,&task)&&task.phase==v::RECIPE_COMPLETE&&task.status==v::LOGISTICS_OK&&task.elapsed_ns==duration&&
          qty(*m,alpha.building,ore,0)&&qty(*m,alpha.building,bar,1)&&qty(*m,alpha.building,pack,1)&&qty(*m,alpha.building,tool,1)&&v::inventory_integrity(stock));
    v::ItemInstanceView kit[4]{};uint32_t count{};CHECK(v::inventory_read_instances(stock,alpha.owner,alpha.building,kit,4,&count)&&count==2);
    const auto bag=kit[0].entity,t=kit[1].entity;const auto bag_id=v::world_identity(m->world,bag),tool_id=v::world_identity(m->world,t);
    CHECK(kit[0].resource==pack&&kit[1].resource==tool&&kit[1].durability==87&&bag_id&&tool_id&&bag_id<tool_id&&
          !v::inventory_read_instances(stock,beta.owner,alpha.building,kit,4,&count)&&veinbash_test::reach_storage(*m,alpha.actor,alpha.building));
    v::StorageGrid grid{};v::InventoryGridEntryView rows[2]{};CHECK(v::inventory_grid_layout(stock,alpha.owner,bag,&grid)&&grid.width==3&&grid.height==2&&
          v::inventory_grid_read(stock,alpha.owner,bag,rows,2,&count)&&!count);
    // Exact real crafted items can be worn from actual native HQ access.
    uint64_t sr{},dr{};auto revisions=[&](){return v::inventory_read_revision(stock,alpha.owner,alpha.building,&sr)&&v::inventory_read_revision(stock,alpha.owner,alpha.actor,&dr);};
    CHECK(revisions()&&v::match_storage_instance_transfer(m,alpha.owner,alpha.actor,alpha.building_id,bag_id,0,true,sr,dr)==v::INVENTORY_OK&&
          revisions()&&v::match_storage_instance_transfer(m,alpha.owner,alpha.actor,alpha.building_id,tool_id,2,true,sr,dr)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,alpha.owner,bag,rows,2,&count)&&!count&&v::inventory_integrity(stock));
    CHECK(gather(*m,alpha,0,ore,2)&&gather(*m,beta,1,ore,2));
    // Both reach contact on the same tick, but only two native unique slots
    // remain. Reverse start order; lowest actual stable building ID wins.
    const Home &low=alpha.building_id<beta.building_id?alpha:beta,&high=alpha.building_id<beta.building_id?beta:alpha;
    CHECK(v::match_recipe_start(m,high.owner,high.building,recipe)==v::LOGISTICS_OK&&
          v::match_recipe_start(m,low.owner,low.building,recipe)==v::LOGISTICS_OK);
    v::RecipeTask lo{},hi{};CHECK(terminal(*m,low.building,&lo)&&v::logistics_recipe_task(m->logistics,high.building,&hi)&&
          lo.phase==v::RECIPE_COMPLETE&&hi.phase==v::RECIPE_PAUSED&&hi.status==v::LOGISTICS_LIMIT&&
          qty(*m,low.building,ore,0)&&qty(*m,high.building,ore,2)&&qty(*m,low.building,pack,1)&&qty(*m,low.building,tool,1)&&
          qty(*m,high.building,pack,0)&&qty(*m,high.building,tool,0)&&v::inventory_stats(stock).used_instances==4&&v::inventory_integrity(stock));
    CHECK(v::match_recipe_start(m,high.owner,high.building,recipe)==v::LOGISTICS_OK&&terminal(*m,high.building,&hi)&&hi.status==v::LOGISTICS_LIMIT&&
          qty(*m,high.building,ore,2)&&v::inventory_stats(stock).used_instances==4);
    CHECK(exact_save_reload(&m,path,fingerprint,&c,raw,weather,*cfg)&&rebind(*m,alpha)&&rebind(*m,beta));
    stock=v::logistics_inventory(m->logistics);
    CHECK(v::inventory_integrity(stock)&&v::inventory_stats(stock).used_instances==4&&
          v::logistics_recipe_task(m->logistics,high.building,&hi)&&hi.phase==v::RECIPE_PAUSED&&hi.status==v::LOGISTICS_LIMIT&&qty(*m,high.building,ore,2));
    unlink(path);v::match_destroy(m);a::asset_server_destroy(assets);v::content_destroy(&c);
    puts("Physical unique recipe: actual timed gather/forge, withdraw/cancel/capacity/retry, exact active and terminal V4, actual wear and stable concurrent completion PASS");
    return 0;
}
