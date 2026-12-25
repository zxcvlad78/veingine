#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/world/world_identity.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace a=veingine::assets;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical drop line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*20 do costs[i]=1 end
return {version=3,prefabs={
 {id='ore',components={item_mass={unit_mass=1}}},
 {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=6,mass_kg=6},durability={current=100,maximum=100}}},
 {id='tool',components={instance_item={},item_mass={unit_mass=1}}},
 {id='strong',components={physical_inventory={},body_lift={max_kg=6},motion={speed=2,radius=.2},vision={sight=8},health={hp=10}}},
 {id='blind',components={physical_inventory={},body_lift={max_kg=6},motion={speed=2,radius=.2},health={hp=10}}},
 {id='weak',components={physical_inventory={},body_lift={max_kg=1},motion={speed=2,radius=.2},health={hp=10}}},
 {id='scout',components={motion={speed=3,radius=.2},vision={sight=4},health={hp=10}}},
 {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=20,rows=20,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-4.5,z=-4.5},{id='b',building='hall',x=4.5,z=4.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={
 {prefab='strong',slots={{id='back',items={'pack'}},{id='grip',items={'tool'}}}},
 {prefab='blind',slots={{id='back',items={'pack'}},{id='grip',items={'tool'}}}},
 {prefab='weak',slots={{id='back',items={'pack'}},{id='grip',items={'tool'}}}}},
 deposits={{id='mine',resource='ore',quantity=8,x=-3,z=-1,interact_range=1,work_ns=100000000}},
 recipes={},construction_plans={},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='strong',owner='alpha',x=-3,z=-4.5},
 {definition='weak',owner='beta',x=-1.5,z=-4.5},{definition='blind',owner='beta',x=-1.5,z=-3.5},
 {definition='scout',owner='beta',x=7.5,z=7.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=64,max_archetypes=96,
 actor_limit=8,body_limit=16,corpse_loot_range=1.5,ground_item_reach=2,route_count=4,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=4,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,
 initial_containers={{owner='alpha',resource='pack',count=1}}})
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
    const auto eh=request(assets,et,"drop-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"drop-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(raw&&cfg&&weather&&cfg->ground_item_reach==2);
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);const auto alpha=m->players[0].entity,beta=m->players[1].entity;
    const auto actor=veinbash_test::subject(*m,"strong",0),weak=veinbash_test::subject(*m,"weak",1),
               receiver=veinbash_test::subject(*m,"blind",1),scout=veinbash_test::subject(*m,"scout",1);
    CHECK(actor.generation&&weak.generation&&receiver.generation&&scout.generation);
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,alpha,m->world.player));CHECK(player);const auto hq=player->headquarters;
    CHECK(veinbash_test::reach_storage(*m,actor,hq));v::ItemInstanceView kit{};uint32_t count{};
    CHECK(v::inventory_read_instances(stock,alpha,hq,&kit,1,&count)&&count==1);const auto bag=kit.entity;const auto id=v::world_identity(m->world,bag);
    CHECK(id&&v::match_equip_item_instance(m,alpha,actor,id,0)==v::INVENTORY_OK);
    uint32_t ore{};CHECK(v::content_find_resource(c,"ore",&ore));const auto mine=v::logistics_deposit_entity(m->logistics,0);
    uint64_t load{};CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000&&load<3;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,bag,ore,&load));
    CHECK(load>=3&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq));
    const auto pos=veinbash_test::position(m->world,actor)->translation;
    const float x=-2.f,z=-4.5f;float sentinel=123.f;CHECK(!v::map_sample_walkable(m->world.map,-4.5f,-4.5f,&sentinel)&&sentinel==123.f);
    CHECK(hypotf(pos.x-x,pos.z-z)<=cfg->ground_item_reach&&v::match_visible(*m,alpha,x,z)&&!v::match_visible(*m,beta,x,z));
    uint64_t sr{},dr{},stale{};CHECK(v::inventory_read_revision(stock,alpha,actor,&stale)&&v::inventory_damage_instance(stock,alpha,bag,37)==v::INVENTORY_OK&&v::inventory_read_revision(stock,alpha,actor,&sr)&&sr!=stale);
    CHECK(v::match_drop_item_instance(m,beta,actor,id,0,sr,x,z)==v::INVENTORY_OWNER&&
          v::match_drop_item_instance(m,alpha,actor,id,0,sr,-4.5f,-4.5f)==v::INVENTORY_INVALID&&
          v::match_drop_item_instance(m,alpha,actor,id,0,sr,2.f,z)==v::INVENTORY_INVALID&&
          v::match_drop_item_instance(m,alpha,actor,id,0,sr,100.f,z)==v::INVENTORY_INVALID&&
          v::match_drop_item_instance(m,alpha,actor,id,0,stale,x,z)==v::INVENTORY_STALE);
    const uint32_t pre_ground_archetypes=e::ecs_stats(m->world.ecs).archetypes;
    v::GroundItemView ground{};CHECK(!v::inventory_ground_view(stock,bag,&ground)&&!e::ecs_has(m->world.ecs,bag,m->world.scene.local));
    // Forced structural barrier refusal: no ground token, link, or revision
    // published on the actual ECS add failure.
    CHECK(e::ecs_lock_structure(m->world.ecs));
    const auto locked_drop=v::inventory_drop_instance(stock,alpha,actor,bag,0,sr,x,z);
    e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked_drop==v::INVENTORY_LIMIT&&!v::inventory_ground_view(stock,bag,&ground)&&
          v::inventory_read_revision(stock,alpha,actor,&dr)&&dr==sr&&v::inventory_instance_view(stock,bag,&kit)&&kit.container==actor);
    CHECK(v::match_drop_item_instance(m,alpha,actor,id,0,sr,x,z)==v::INVENTORY_OK&&v::inventory_ground_view(stock,bag,&ground)&&
          ground.item.entity==bag&&!ground.item.container.generation&&ground.x==x&&ground.z==z&&ground.mass_kg==double(load)+.5&&
          ground.item.durability==63&&!v::world_owner(m->world,bag).generation&&v::world_identity(m->world,bag)==id&&v::inventory_integrity(stock));
    const auto original=ground.revision;CHECK(original&&v::inventory_read_revision(stock,beta,receiver,&dr));
    CHECK(v::match_pickup_item_instance(m,beta,receiver,id,0,original,dr)==v::INVENTORY_INVALID); // genuine unseen, receiver in reach
    const auto rpos=veinbash_test::position(m->world,receiver)->translation;CHECK(hypotf(rpos.x-x,rpos.z-z)<cfg->ground_item_reach);
    CHECK(veinbash_test::order(*m,scout,{v::ORDER_MOVE,{},{},{},-.5f,-5.5f}));
    for(uint32_t t=0;t<2000&&!v::match_visible(*m,beta,x,z);++t)CHECK(v::match_tick(m));
    CHECK(v::match_visible(*m,beta,x,z)&&v::inventory_read_revision(stock,beta,weak,&stale));
    CHECK(v::match_pickup_item_instance(m,beta,weak,id,0,original,stale)==v::INVENTORY_CAPACITY&&
          v::match_pickup_item_instance(m,alpha,receiver,id,0,original,dr)==v::INVENTORY_OWNER&&
          v::match_pickup_item_instance(m,beta,receiver,id,1,original,dr)==v::INVENTORY_TOOL&&
          v::match_pickup_item_instance(m,beta,receiver,id,0,original+1,dr)==v::INVENTORY_STALE&&
          v::match_pickup_item_instance(m,beta,receiver,id,0,original,dr+1)==v::INVENTORY_STALE);
    CHECK(e::ecs_lock_structure(m->world.ecs));const auto locked_pickup=v::inventory_pickup_instance(stock,beta,receiver,bag,0,original,dr);e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked_pickup==v::INVENTORY_LIMIT&&v::inventory_ground_view(stock,bag,&ground)&&ground.revision==original&&
          v::inventory_read_revision(stock,beta,receiver,&stale)&&stale==dr&&v::inventory_integrity(stock));
    CHECK(v::match_pickup_item_instance(m,beta,receiver,id,0,original,dr)==v::INVENTORY_OK&&!v::inventory_ground_view(stock,bag,&ground)&&
          !e::ecs_has(m->world.ecs,bag,m->world.scene.local)&&!e::ecs_has(m->world.ecs,bag,m->world.scene.global)&&!e::ecs_has(m->world.ecs,bag,m->world.scene.parent)&&
          v::inventory_instance_view(stock,bag,&kit)&&kit.container==receiver&&kit.slot==0&&kit.durability==63&&v::world_identity(m->world,bag)==id&&
          !v::inventory_read_revision(stock,alpha,bag,&stale)&&v::inventory_read_revision(stock,beta,bag,&stale)&&
          v::inventory_transfer(stock,alpha,bag,hq,{ore,1})==v::INVENTORY_OWNER&&
          v::inventory_quantity(stock,bag,ore,&stale)&&stale==load&&v::inventory_integrity(stock));
    CHECK(v::inventory_read_revision(stock,beta,receiver,&dr)&&
          v::match_pickup_item_instance(m,beta,receiver,id,0,original,dr)==v::INVENTORY_STALE&&
          v::match_drop_item_instance(m,beta,receiver,id,0,dr,x,z)==v::INVENTORY_OK&&v::inventory_ground_view(stock,bag,&ground)&&ground.revision!=original);
    CHECK(v::inventory_read_revision(stock,beta,receiver,&dr)&&v::match_pickup_item_instance(m,beta,receiver,id,0,original,dr)==v::INVENTORY_STALE&&
          v::match_pickup_item_instance(m,beta,receiver,id,0,ground.revision,dr)==v::INVENTORY_OK&&v::inventory_quantity(stock,bag,ore,&stale)&&stale==load&&v::inventory_integrity(stock));
    uint64_t left{};CHECK(v::inventory_deposit_remaining(stock,mine,&left)&&left+load==8&&v::inventory_stats(stock).used_instances==1);
    v::match_destroy(m);
    // Exact archetype budget exhausts the new ground composition. The
    // transaction must leave the attached item and revisions unchanged even
    // if the ground sparse component reserved capacity before failure.
    auto limited=*cfg;limited.world.ecs.max_archetypes=pre_ground_archetypes;
    m=v::match_create(&c,raw,weather,limited,{},error,sizeof(error));CHECK(m);
    const auto limited_actor=veinbash_test::subject(*m,"strong",0),limited_owner=m->players[0].entity;
    const auto *home=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,limited_owner,m->world.player));
    CHECK(home&&veinbash_test::reach_storage(*m,limited_actor,home->headquarters));
    stock=v::logistics_inventory(m->logistics);CHECK(v::inventory_read_instances(stock,limited_owner,home->headquarters,&kit,1,&count)&&count==1);
    const auto limited_bag=kit.entity;const auto limited_id=v::world_identity(m->world,limited_bag);
    CHECK(v::match_equip_item_instance(m,limited_owner,limited_actor,limited_id,0)==v::INVENTORY_OK&&
          e::ecs_stats(m->world.ecs).archetypes==pre_ground_archetypes&&v::inventory_read_revision(stock,limited_owner,limited_actor,&sr)&&
          v::match_drop_item_instance(m,limited_owner,limited_actor,limited_id,0,sr,x,z)==v::INVENTORY_LIMIT&&
          v::inventory_read_revision(stock,limited_owner,limited_actor,&dr)&&dr==sr&&
          v::inventory_instance_view(stock,limited_bag,&kit)&&kit.container==limited_actor&&
          !v::inventory_ground_view(stock,limited_bag,&ground)&&!e::ecs_has(m->world.ecs,limited_bag,m->world.scene.local)&&v::inventory_integrity(stock));
    v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Physical drop actual MatchRuntime: exact filled bag identity/condition, ownerless terrain position, range/fog, overload, structural refusal, new owner, ABA PASS");
}
