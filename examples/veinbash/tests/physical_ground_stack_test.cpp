#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/world/world_identity.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace a=veingine::assets;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Commodity ground line %d: %s\n",__LINE__,#test);return 1;}}while(0)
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
 {prefab='strong',slots={{id='back',items={'pack'}},{id='grip',items={'ore','tool'},grip={units=2,mass_kg=2}},{id='z_back',items={'pack'}}}},
 {prefab='blind',slots={{id='back',items={'pack'}},{id='grip',items={'ore','tool'},grip={units=2,mass_kg=2}}}},
 {prefab='weak',slots={{id='back',items={'pack'}},{id='grip',items={'ore','tool'},grip={units=2,mass_kg=2}}}}},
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
 inventory_stacks=1,inventory_terms=8,inventory_instances=4,inventory_ground_stacks=1,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,
 initial_containers={{owner='alpha',resource='pack',count=2}}})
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
    CHECK(veinbash_test::reach_storage(*m,actor,hq));v::ItemInstanceView kit[2]{};uint32_t count{};
    CHECK(v::inventory_read_instances(stock,alpha,hq,kit,2,&count)&&count==2);
    const auto bag=kit[0].entity,other=kit[1].entity;
    CHECK(v::match_equip_item_instance(m,alpha,actor,v::world_identity(m->world,bag),0)==v::INVENTORY_OK&&
          v::match_equip_item_instance(m,alpha,actor,v::world_identity(m->world,other),2)==v::INVENTORY_OK);
    const v::InventoryEndpoint first{bag},second{other},hand{actor,1},beta_hand{receiver,1},weak_hand{weak,1};
    uint32_t ore{};CHECK(v::content_find_resource(c,"ore",&ore));const auto mine=v::logistics_deposit_entity(m->logistics,0);
    uint64_t load{};CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000&&load<3;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,bag,ore,&load));
    CHECK(load>=3&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq));
    const auto pos=veinbash_test::position(m->world,actor)->translation;
    const float x=-2.f,z=-4.5f;
    CHECK(hypotf(pos.x-x,pos.z-z)<=cfg->ground_item_reach&&v::match_visible(*m,alpha,x,z)&&!v::match_visible(*m,beta,x,z));
    uint64_t sr{},dr{},stale{};CHECK(v::inventory_read_revision(stock,alpha,bag,&sr));
    e::EcsEntity ground{};v::GroundStackView view{};uint64_t q{};
    CHECK(v::match_drop_stack(m,beta,actor,first,{ore,2},sr,x,z,&ground)==v::INVENTORY_OWNER&&
          v::match_drop_stack(m,alpha,actor,first,{ore,2},sr+1,x,z,&ground)==v::INVENTORY_STALE&&
          v::match_drop_stack(m,alpha,actor,first,{ore,2},sr,-4.5f,-4.5f,&ground)==v::INVENTORY_INVALID&&
          v::match_drop_stack(m,alpha,actor,first,{ore,load+1},sr,x,z,&ground)==v::INVENTORY_INSUFFICIENT&&
          !ground.generation);
    const uint32_t before=e::ecs_stats(m->world.ecs).archetypes;
    CHECK(e::ecs_lock_structure(m->world.ecs));const auto locked=v::inventory_drop_stack(stock,alpha,actor,first,{ore,2},sr,x,z,&ground);e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked==v::INVENTORY_LIMIT&&!ground.generation&&v::inventory_read_revision(stock,alpha,bag,&stale)&&stale==sr&&
          v::inventory_endpoint_quantity(stock,first,ore,&q)&&q==load);
    CHECK(v::match_drop_stack(m,alpha,actor,first,{ore,2},sr,x,z,&ground)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,ground,&view)&&view.amount.resource==ore&&view.amount.quantity==2&&view.mass_kg==2&&
          view.x==x&&view.z==z&&!v::world_owner(m->world,ground).generation&&v::inventory_stats(stock).used_ground_stacks==1&&
          v::inventory_endpoint_quantity(stock,first,ore,&q)&&q==load-2&&v::inventory_integrity(stock));
    const auto id=v::world_identity(m->world,ground),token=view.revision;CHECK(id&&token);
    CHECK(v::inventory_read_revision(stock,alpha,bag,&sr)&&v::inventory_read_revision(stock,alpha,other,&dr));
    e::EcsEntity denied{};
    CHECK(v::match_drop_stack(m,alpha,actor,first,{ore,1},sr,x,z,&denied)==v::INVENTORY_LIMIT&&!denied.generation&&
          v::match_pickup_stack(m,alpha,actor,id,second,2,token,dr)==v::INVENTORY_LIMIT&&
          v::inventory_read_revision(stock,alpha,other,&stale)&&stale==dr&&v::inventory_ground_stack_view(stock,ground,&view)&&view.revision==token&&view.amount.quantity==2);
    CHECK(v::inventory_read_revision(stock,beta,receiver,&dr)&&
          v::match_pickup_stack(m,beta,receiver,id,beta_hand,1,token,dr)==v::INVENTORY_INVALID&&
          v::match_pickup_stack(m,alpha,actor,id,beta_hand,1,token,dr)==v::INVENTORY_OWNER);
    CHECK(veinbash_test::order(*m,scout,{v::ORDER_MOVE,{},{},{},-.5f,-5.5f}));
    for(uint32_t t=0;t<2000&&!v::match_visible(*m,beta,x,z);++t)CHECK(v::match_tick(m));
    CHECK(v::match_visible(*m,beta,x,z)&&v::inventory_read_revision(stock,beta,weak,&stale));
    CHECK(v::match_pickup_stack(m,beta,weak,id,weak_hand,2,token,stale)==v::INVENTORY_CAPACITY&&
          v::match_pickup_stack(m,beta,receiver,id,beta_hand,3,token,dr)==v::INVENTORY_INSUFFICIENT&&
          v::match_pickup_stack(m,beta,receiver,id,beta_hand,1,token,dr+1)==v::INVENTORY_STALE);
    CHECK(v::match_pickup_stack(m,beta,receiver,id,beta_hand,1,token,dr)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,ground,&view)&&view.amount.quantity==1&&view.mass_kg==1&&
          view.revision!=token&&view.x==x&&view.z==z&&v::world_identity(m->world,ground)==id&&
          v::inventory_endpoint_quantity(stock,beta_hand,ore,&q)&&q==1&&v::inventory_read_revision(stock,beta,receiver,&dr));
    CHECK(v::match_pickup_stack(m,beta,receiver,id,beta_hand,1,token,dr)==v::INVENTORY_STALE);
    const auto partial=view.revision;
    CHECK(e::ecs_lock_structure(m->world.ecs));const auto locked_pickup=v::inventory_pickup_stack(stock,beta,receiver,ground,beta_hand,1,partial,dr);e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked_pickup==v::INVENTORY_LIMIT&&v::inventory_ground_stack_view(stock,ground,&view)&&view.revision==partial&&
          v::inventory_read_revision(stock,beta,receiver,&stale)&&stale==dr&&v::inventory_endpoint_quantity(stock,beta_hand,ore,&q)&&q==1);
    CHECK(v::match_pickup_stack(m,beta,receiver,id,beta_hand,1,partial,dr)==v::INVENTORY_OK&&
          !e::ecs_alive(m->world.ecs,ground)&&!v::world_resolve_identity(m->world,id).generation&&
          v::inventory_endpoint_quantity(stock,beta_hand,ore,&q)&&q==2&&v::inventory_stats(stock).used_ground_stacks==0&&v::inventory_integrity(stock));
    CHECK(v::inventory_read_revision(stock,beta,receiver,&dr)&&
          v::match_pickup_stack(m,beta,receiver,id,beta_hand,1,partial,dr)==v::INVENTORY_STALE&&
          v::match_drop_stack(m,beta,receiver,beta_hand,{ore,2},dr,x,z,&ground)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,ground,&view)&&v::world_identity(m->world,ground)!=id&&view.amount.quantity==2);
    CHECK(v::inventory_read_revision(stock,alpha,bag,&sr)&&
          v::match_pickup_stack(m,alpha,actor,v::world_identity(m->world,ground),first,2,view.revision,sr)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,first,ore,&q)&&q==load&&v::inventory_endpoint_quantity(stock,beta_hand,ore,&q)&&q==0&&
          v::inventory_endpoint_quantity(stock,hand,ore,&q)&&q==0&&v::inventory_integrity(stock));
    uint64_t left{};CHECK(v::inventory_deposit_remaining(stock,mine,&left)&&left+load==8&&v::inventory_stats(stock).used_ground_stacks==0);
    // Exhaust actual ECS entity capacity after a valid prior ground cycle.
    uint32_t filler_count=0;for(;;){e::EcsEntity filler{};const auto spawn=e::ecs_spawn(m->world.ecs,{},&filler);
        if(spawn==e::ECS_LIMIT)break;
        CHECK(spawn==e::ECS_OK&&filler.generation&&++filler_count<=cfg->world.ecs.max_entities);
    }
    CHECK(filler_count&&v::inventory_read_revision(stock,alpha,bag,&sr)&&
          v::match_drop_stack(m,alpha,actor,first,{ore,1},sr,x,z,&denied)==v::INVENTORY_LIMIT&&!denied.generation&&
          v::inventory_endpoint_quantity(stock,first,ore,&q)&&q==load&&v::inventory_read_revision(stock,alpha,bag,&stale)&&stale==sr&&
          v::inventory_stats(stock).used_ground_stacks==0&&v::inventory_integrity(stock));
    v::match_destroy(m);
    // Exact archetype budget exhausts the unpublished ground prefab composition.
    auto limited=*cfg;limited.world.ecs.max_archetypes=before;
    m=v::match_create(&c,raw,weather,limited,{},error,sizeof(error));CHECK(m);
    const auto limited_actor=veinbash_test::subject(*m,"strong",0),limited_owner=m->players[0].entity;
    const auto *home=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,limited_owner,m->world.player));
    CHECK(home&&veinbash_test::reach_storage(*m,limited_actor,home->headquarters));stock=v::logistics_inventory(m->logistics);
    CHECK(v::inventory_read_instances(stock,limited_owner,home->headquarters,kit,2,&count)&&count==2);
    const auto limited_bag=kit[0].entity;const v::InventoryEndpoint limited_ep{limited_bag};
    CHECK(v::match_equip_item_instance(m,limited_owner,limited_actor,v::world_identity(m->world,limited_bag),0)==v::INVENTORY_OK);
    const auto limited_mine=v::logistics_deposit_entity(m->logistics,0);load=0;
    CHECK(veinbash_test::order(*m,limited_actor,{v::ORDER_GATHER,limited_mine,home->headquarters}));
    for(uint32_t t=0;t<4000&&!load;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,limited_bag,ore,&load));
    CHECK(load&&veinbash_test::order(*m,limited_actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,limited_actor,home->headquarters)&&
          e::ecs_stats(m->world.ecs).archetypes==before&&v::inventory_read_revision(stock,limited_owner,limited_bag,&sr)&&
          v::match_drop_stack(m,limited_owner,limited_actor,limited_ep,{ore,1},sr,x,z,&denied)==v::INVENTORY_LIMIT&&
          !denied.generation&&v::inventory_endpoint_quantity(stock,limited_ep,ore,&q)&&q==load&&
          v::inventory_read_revision(stock,limited_owner,limited_bag,&stale)&&stale==sr&&v::inventory_integrity(stock));
    v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Commodity ground actual MatchRuntime: bound bags and grips, exact quantity/identity, two owners, partial retirement, pool/structure/budget refusal, conservation PASS");
}
