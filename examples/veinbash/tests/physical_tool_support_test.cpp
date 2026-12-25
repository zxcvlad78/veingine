#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/match/match_save.hpp"
#include "simulation/actors/mobility.hpp"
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
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical work support line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,16*12 do costs[i]=1 end
return {version=3,prefabs={
  {id='ore',components={item_mass={unit_mass=.5},cargo_visible={}}},
  {id='timber',components={item_mass={unit_mass=.5},cargo_visible={}}},
  {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=12,mass_kg=10},durability={current=100,maximum=100}}},
  {id='toolcase',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=2,mass_kg=1},durability={current=100,maximum=100}}},
  {id='worker',components={physical_inventory={},body_lift={max_kg=2},motion={speed=2,radius=.2},locomotion_profile={key='load'},vision={sight=8},health={hp=10}}},
  {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}},
  {id='site',components={footprint={width=1,depth=1},inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=16,rows=12,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-3.5,z=-3.5},{id='b',building='hall',x=3.5,z=3.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='cargo',items={'ore','toolcase'},grip={units=2,mass_kg=1}},{id='tool',items={'toolcase','pack'},work={{resource='toolcase',slots={'cargo'}},{resource='pack',slots={}}}},{id='z_backup',items={'toolcase'}}}}},
 deposits={{id='mine',resource='ore',required_tool='toolcase',quantity=8,x=-1,z=1,interact_range=1,work_ns=100000000},
 {id='free',resource='ore',quantity=4,x=2,z=1,interact_range=1,work_ns=100000000}},
 recipes={},construction_plans={{prefab='site',construction={duration_ns=1000000000,inputs={{resource='ore',quantity=2}}}}},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='worker',owner='alpha',x=-2,z=-3.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=64,max_archetypes=96,
 actor_limit=4,body_limit=8,corpse_loot_range=1.5,route_count=2,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=4,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,
 initial_containers={{owner='alpha',resource='toolcase',count=2}},
 locomotion_budget_kib=64,locomotion_profiles={{id='load',load_curve={{load=0,speed=1},{load=1,speed=.25}}}}})
)LUA";
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key,const char *source=nullptr,size_t bytes=0){
    a::AssetHandle h{};a::AssetInfo info{};
    const auto rc=source?a::asset_request_memory(server,type,key,0,source,bytes,&h):a::asset_request(server,type,key,0,&h);
    if(rc!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Asset failure: %s\n",key);abort();}
    return h;
}
}
int main(int argc,char **argv){
    CHECK(argc==2);v::ContentLimits limits{128,1<<20,2<<20,65536,1000000};limits.physical_inventory_profile=true;
    v::Content c{};char error[512]{};CHECK(v::content_load(&c,scenario,sizeof(scenario)-1,limits,error,sizeof(error)));
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    const auto eh=request(assets,et,"grip-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"grip-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));
    CHECK(raw&&cfg&&weather&&cfg->initial_instance_count==1);
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);const auto actor=m->initial_entities[0],owner=m->players[0].entity;
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,owner,m->world.player));CHECK(player);const auto hq=player->headquarters;
    uint32_t ore{},tool{},pack{};CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"toolcase",&tool)&&v::content_find_resource(c,"pack",&pack));
    const auto *layout=v::economy_inventory_layout(*raw,"worker");CHECK(layout&&layout->slot_count==3&&layout->slots[1].work_count==2&&
        !strcmp(layout->slots[1].work[0].resource,"pack")&&!strcmp(layout->slots[1].work[1].resource,"toolcase"));
    const auto *native=v::economy_prefab(m->economy,c.actors[0]);
    CHECK(native&&native->slot_count==3&&native->slots[1].work_count==2&&native->slots[1].work[0].resource==pack&&
          native->slots[1].work[0].slot_count==0&&native->slots[1].work[1].resource==tool&&
          native->slots[1].work[1].slot_count==1&&native->slots[1].work[1].slots[0]==0);
    // Cold resolver must reject corrupted/mis-authored policies without publishing any allocation.
    v::EconomyContent malformed=*raw;v::InventoryLayoutDef copied=*layout;v::EconomySlotDef slots[3]{};
    for(uint32_t j=0;j<3;++j)slots[j]=layout->slots[j];
    copied.slots=slots;malformed.layouts=&copied;
    v::EconomyWorkSupportDef binding=slots[1].work[1];slots[1].work=&binding;slots[1].work_count=1;
    const char *invalid_slots[]{"missing","tool"};v::EconomyDefinitions rejected{};
    for(const char *invalid:invalid_slots){binding.slots=&invalid;CHECK(!v::economy_resolve(malformed,c,&rejected,1<<20,error,sizeof(error))&&!rejected.allocated_bytes);}
    const char *duplicates[]{"cargo","cargo"};binding.slots=duplicates;binding.slot_count=2;
    CHECK(!v::economy_resolve(malformed,c,&rejected,1<<20,error,sizeof(error))&&!rejected.allocated_bytes);
    binding.slot_count=0;binding.slots=nullptr;binding.resource="ore";
    CHECK(!v::economy_resolve(malformed,c,&rejected,1<<20,error,sizeof(error))&&!rejected.allocated_bytes);
    const auto free_deposit=v::logistics_deposit_entity(m->logistics,0),mine=v::logistics_deposit_entity(m->logistics,1);
    CHECK(veinbash_test::reach_storage(*m,actor,hq));
    v::ItemInstanceView kit[2]{};uint32_t count{};CHECK(v::inventory_read_instances(stock,owner,hq,kit,2,&count)&&count==2);
    const auto primary=kit[0].entity,blocker=kit[1].entity;const auto first=v::world_identity(m->world,primary),second=v::world_identity(m->world,blocker);
    CHECK(v::match_equip_item_instance(m,owner,actor,first,1)==v::INVENTORY_OK&&v::inventory_has_equipped(stock,actor,tool)&&
          v::inventory_tool_usable(stock,actor,tool)&&!v::inventory_tool_usable(stock,actor,tool,true));
    const v::InventoryEndpoint grip{actor,0},bag{primary};
    uint64_t before{},after{},q{},revision{};CHECK(v::inventory_deposit_remaining(stock,mine,&before)&&before==8&&
          v::inventory_read_revision(stock,owner,actor,&revision));
    // Free support is not sufficient for instantaneous extraction: the real release/stow stage is absent.
    CHECK(v::inventory_extract_to_endpoint(stock,owner,actor,mine,grip,1)==v::INVENTORY_TOOL&&
          v::inventory_extract_to_endpoint(stock,owner,actor,mine,bag,1)==v::INVENTORY_TOOL&&
          v::inventory_deposit_remaining(stock,mine,&after)&&after==before&&v::inventory_read_revision(stock,owner,actor,&after)&&after==revision&&
          v::inventory_endpoint_quantity(stock,grip,ore,&q)&&q==0&&v::inventory_endpoint_quantity(stock,bag,ore,&q)&&q==0);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_MOVE,{},{},{},-1.5f,-3.5f}));
    v::OrderView view{};CHECK(v::orders_view(m->orders,actor,&view)&&view.active&&view.kind==v::ORDER_MOVE&&
          !v::match_order_can_issue(m,owner,actor,{v::ORDER_GATHER,mine,hq})&&
          !v::match_issue(m,owner,&actor,1,{v::ORDER_GATHER,mine,hq},false).accepted&&
          v::orders_view(m->orders,actor,&view)&&view.active&&view.kind==v::ORDER_MOVE);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq));
    CHECK(v::match_equip_item_instance(m,owner,actor,second,0)==v::INVENTORY_OK&&
          !v::inventory_tool_usable(stock,actor,tool)&&v::inventory_has_equipped(stock,actor,tool)&&
          v::match_equip_item_instance(m,owner,actor,second,2)==v::INVENTORY_OK&&v::inventory_tool_usable(stock,actor,tool));
    CHECK(v::inventory_extract_to_endpoint(stock,owner,actor,free_deposit,grip,1)==v::INVENTORY_OK&&
          !v::inventory_tool_usable(stock,actor,tool)&&v::inventory_endpoint_quantity(stock,grip,ore,&q)&&q==1&&
          v::inventory_transfer_endpoint(stock,owner,grip,bag,{ore,1})==v::INVENTORY_OK&&v::inventory_tool_usable(stock,actor,tool));
    // A compatible unique tool in a slot without work policy is not a valid primary; intact backup cannot mask broken exact tool.
    CHECK(v::match_equip_item_instance(m,owner,actor,first,0)==v::INVENTORY_OK&&
          !v::inventory_tool_usable(stock,actor,tool)&&v::inventory_has_equipped(stock,actor,tool)&&
          v::match_equip_item_instance(m,owner,actor,first,1)==v::INVENTORY_OK&&v::inventory_tool_usable(stock,actor,tool)&&
          v::inventory_damage_instance(stock,owner,primary,100)==v::INVENTORY_OK&&
          !v::inventory_tool_usable(stock,actor,tool)&&v::inventory_has_equipped(stock,actor,tool));
    CHECK(v::inventory_deposit_remaining(stock,mine,&after)&&after==before&&v::inventory_endpoint_quantity(stock,bag,ore,&q)&&q==1&&
          v::inventory_deposit_remaining(stock,free_deposit,&after)&&after+q==4&&v::inventory_integrity(stock));
    v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Physical work support: authored exact primary/support, unique and commodity occupancy, broken/missing bind, staged extraction fail-closed, route preserved PASS");
}
