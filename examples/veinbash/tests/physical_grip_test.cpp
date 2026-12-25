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
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical grip line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,16*12 do costs[i]=1 end
return {version=3,prefabs={
  {id='ore',components={item_mass={unit_mass=.5},cargo_visible={}}},
  {id='timber',components={item_mass={unit_mass=.5},cargo_visible={}}},
  {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=12,mass_kg=10},durability={current=100,maximum=100}}},
  {id='toolcase',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=2,mass_kg=1}}},
  {id='worker',components={physical_inventory={},body_lift={max_kg=2},motion={speed=2,radius=.2},locomotion_profile={key='load'},vision={sight=8},health={hp=10}}},
  {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}},
  {id='site',components={footprint={width=1,depth=1},inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=16,rows=12,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-3.5,z=-3.5},{id='b',building='hall',x=3.5,z=3.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='cargo',items={'ore','toolcase'},grip={units=2,mass_kg=1},work={{resource='toolcase',slots={}}}},{id='tool',items={'toolcase'},work={{resource='toolcase',slots={}}}},{id='z_backup',items={'toolcase'},work={{resource='toolcase',slots={}}}}}}},
 deposits={{id='mine',resource='ore',required_tool='toolcase',quantity=8,x=-1,z=1,interact_range=1,work_ns=100000000},
 {id='wood',resource='timber',required_tool='toolcase',quantity=4,x=2,z=1,interact_range=1,work_ns=100000000}},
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
    auto *stock=v::logistics_inventory(m->logistics);const auto actor=m->initial_entities[0],owner=m->players[0].entity,other=m->players[1].entity;
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,owner,m->world.player));CHECK(player);const auto hq=player->headquarters;
    uint32_t ore{},wood{},tool{},site_index{};CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"timber",&wood)&&
        v::content_find_resource(c,"toolcase",&tool)&&v::content_find_building(c,"site",&site_index));
    const v::InventoryEndpoint grip{actor,0};
    uint64_t room{},count{},ore_left{},wood_left{};
    const auto mine=v::logistics_deposit_entity(m->logistics,0),forest=v::logistics_deposit_entity(m->logistics,1);
    CHECK(v::inventory_endpoint_available(stock,grip,ore,&room)&&room==2&&v::inventory_available(stock,actor,ore,&room)&&!room&&
          !v::world_inventory_capacity(m->world,actor)&&!v::inventory_endpoint_available(stock,grip,wood,&room));
    CHECK(v::inventory_deposit_remaining(stock,mine,&ore_left)&&ore_left==8&&v::inventory_deposit_remaining(stock,forest,&wood_left)&&wood_left==4);
    // Without actual equipped required tool, a failed Gather must not erase the existing movement.
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_MOVE,{},{},{},-1.5f,-3.5f}));
    v::OrderView view{};CHECK(v::orders_view(m->orders,actor,&view)&&view.active);
    const auto denied=v::match_issue(m,owner,&actor,1,{v::ORDER_GATHER,mine,hq},false);
    CHECK(denied.accepted==0&&v::orders_view(m->orders,actor,&view)&&view.active&&view.kind==v::ORDER_MOVE);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq));
    v::ItemInstanceView kit[2]{};uint32_t items{};CHECK(v::inventory_read_instances(stock,owner,hq,kit,2,&items)&&items==2&&kit[0].resource==tool&&kit[1].resource==tool);
    const auto bag=kit[0].entity,backup=kit[1].entity;const auto identity=v::world_identity(m->world,bag);
    CHECK(v::match_equip_item_instance(m,owner,actor,identity,1)==v::INVENTORY_OK&&
          v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,backup),2)==v::INVENTORY_OK&&v::inventory_has_equipped(stock,actor,tool));
    CHECK(v::inventory_extract_to_endpoint(stock,other,actor,mine,grip,1)==v::INVENTORY_OWNER&&
          v::inventory_extract_to_endpoint(stock,owner,bag,mine,{bag,v::inventory_no_item},1)==v::INVENTORY_INVALID);
    // Unique tool moved in an empty compatible physical grip excludes a
    // commodity stack; put it back unchanged before starting actual work.
    CHECK(v::match_equip_item_instance(m,owner,actor,identity,0)==v::INVENTORY_OK&&
          !v::inventory_endpoint_available(stock,grip,ore,&room)&&
          v::match_equip_item_instance(m,owner,actor,identity,1)==v::INVENTORY_OK);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    bool picked=false;v::LogisticsTask task{};
    for(uint32_t t=0;t<4000&&!picked;++t){
        CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task));
        CHECK(task.carrier.endpoint.container==actor&&task.carrier.endpoint.slot==0);
        CHECK(v::inventory_endpoint_quantity(stock,grip,ore,&count));picked=count==2;
    }
    CHECK(picked&&count<=2&&v::inventory_deposit_remaining(stock,mine,&ore_left)&&ore_left+count==8);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&v::inventory_endpoint_quantity(stock,grip,ore,&room)&&room==count);
    CHECK(v::inventory_unequip_slot(stock,owner,actor,0)==v::INVENTORY_TOOL&&v::inventory_transfer(stock,owner,actor,hq,{ore,1})==v::INVENTORY_CAPACITY&&
          v::match_equip_item_instance(m,owner,actor,identity,0)==v::INVENTORY_TOOL);
    // At exact lift limit, same-body grip -> real bag -> grip moves net zero.
    const v::InventoryEndpoint grip_bag{bag,v::inventory_no_item};v::InventoryTotals carried_mass{};
    CHECK(v::inventory_totals(stock,actor,&carried_mass)&&carried_mass.mass_kg==2&&
          v::inventory_transfer_endpoint(stock,owner,grip,grip_bag,{ore,1})==v::INVENTORY_OK&&
          v::inventory_transfer_endpoint(stock,owner,grip_bag,grip,{ore,1})==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,grip,ore,&count)&&count==2&&v::inventory_totals(stock,actor,&carried_mass)&&carried_mass.mass_kg==2&&v::inventory_integrity(stock));
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    uint64_t warehouse{};
    for(uint32_t t=0;t<4000&&warehouse<2;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,hq,ore,&warehouse));
    CHECK(warehouse>=2&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&v::inventory_endpoint_quantity(stock,grip,ore,&count)&&
          v::inventory_deposit_remaining(stock,mine,&ore_left)&&ore_left+warehouse+count==8);
    const uint64_t before_haul=warehouse;const v::InventoryEndpoint pack{bag,v::inventory_no_item};
    CHECK(v::inventory_endpoint_quantity(stock,pack,ore,&room)&&!room);
    e::EcsEntity site{};CHECK(v::match_place_site(m,owner,site_index,0,-3.5f,&site)==v::CONSTRUCTION_OK);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_HAUL,hq,site,{ore,2}}));
    uint64_t delivered{};
    for(uint32_t t=0;t<4000&&delivered<2;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,site,ore,&delivered));
    CHECK(delivered==2&&v::inventory_quantity(stock,hq,ore,&warehouse)&&warehouse+delivered==before_haul&&
          veinbash_test::order(*m,actor,{v::ORDER_STOP}));
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000;++t){CHECK(v::match_tick(m)&&v::inventory_endpoint_quantity(stock,grip,ore,&count));if(count)break;}
    CHECK(count&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,site));
    CHECK(v::construction_deliver(m->construction,owner,actor,site,{ore,count})==v::CONSTRUCTION_OK&&
          v::inventory_quantity(stock,site,ore,&delivered)&&delivered==2+count&&v::inventory_endpoint_quantity(stock,grip,ore,&room)&&!room&&
          v::inventory_deposit_remaining(stock,mine,&ore_left)&&v::inventory_quantity(stock,hq,ore,&warehouse)&&ore_left+warehouse+delivered==8);
    // Timber incompatible with exposed grip: exact worn toolcase storage is bound.
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,forest,hq}));
    uint64_t timber{};
    for(uint32_t t=0;t<4000&&!timber;++t){
        CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task)&&task.carrier.endpoint.container==bag&&task.carrier.mount_slot==1);
        CHECK(v::inventory_endpoint_quantity(stock,pack,wood,&timber));
    }
    CHECK(timber&&v::inventory_deposit_remaining(stock,forest,&wood_left)&&wood_left+timber==4);
    uint32_t visible{};CHECK(v::inventory_visual_cargo(stock,actor,&visible)&&visible==v::inventory_no_item); // bag contents are not exposed
    // Deliberate controlled native detachment emulates a future forced loss
    // without initiating an unimplemented world-drop system. The alternative
    // toolcase remains equipped and valid, but Retry must not switch to it.
    uint64_t sr{},dr{};CHECK(v::inventory_read_revision(stock,owner,actor,&sr)&&v::inventory_read_revision(stock,owner,hq,&dr)&&
        v::inventory_move_equipped_instance(stock,owner,bag,actor,1,sr,hq,v::inventory_no_item,dr)==v::INVENTORY_OK&&v::match_tick(m)&&
        v::logistics_task(m->logistics,actor,&task)&&task.phase==v::LOGISTICS_PAUSED&&task.carrier.endpoint.container==bag&&
        v::inventory_has_equipped(stock,actor,tool)&&v::logistics_retry(m->logistics,owner,actor)==v::LOGISTICS_INTERRUPTED&&
        v::inventory_quantity(stock,bag,wood,&count)&&count==timber&&v::world_identity(m->world,bag)==identity);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq)&&
          v::match_equip_item_instance(m,owner,actor,identity,1)==v::INVENTORY_OK);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,forest,hq}));
    uint64_t deposited{};
    for(uint32_t t=0;t<4000&&deposited<4;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,hq,wood,&deposited));
    CHECK(deposited==4&&v::inventory_deposit_remaining(stock,forest,&wood_left)&&!wood_left&&v::inventory_integrity(stock));
    v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Physical grip native orders: exact grip/attached bag Gather, Stop, real Haul/site, finite conservation and owner/tool checks PASS");
}
