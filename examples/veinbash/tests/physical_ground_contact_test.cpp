#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/match/match_save.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics_detail.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical ground contact line %d: %s\n",__LINE__,#test);return 1;}}while(0)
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
 map={columns=16,rows=12,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-3.5,z=-3.5},{id='b',building='hall',x=3.5,z=3.5}},objects={{mesh='mine.mesh',x=-.5,z=1.5,yaw=0,scale=1,width=.4,depth=.4,harvest={resource='ore',required_tool='toolcase',quantity=4,work_ns=100000000,interact_range=1.6}}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='cargo',items={'ore','toolcase'},grip={units=2,mass_kg=1}},{id='tool',items={'toolcase','pack'},work={{resource='toolcase',slots={'cargo'},output_slot='cargo',release_forward_metres=.2,release_lateral_metres=-.1,release_yaw=1.57079632679,pickup_ns=200000000},{resource='pack',slots={}}}},{id='z_backup',items={'toolcase'}}}}},
 deposits={},
 recipes={},construction_plans={{prefab='site',construction={duration_ns=1000000000,inputs={{resource='ore',quantity=2}}}}},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='worker',owner='alpha',x=-2,z=-3.5},{definition='worker',owner='beta',x=-1.5,z=2.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=64,max_archetypes=96,
 actor_limit=4,body_limit=8,corpse_loot_range=1.5,ground_item_reach=2,route_count=2,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=4,inventory_ground_stacks=1,inventory_budget_mib=1,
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
    uint32_t ore{},tool{};CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"toolcase",&tool));
    const auto *native=v::economy_prefab(m->economy,c.actors[0]);
    CHECK(native&&native->slot_count==3&&native->slots[1].work_count==2);
    const auto &policy=native->slots[1].work[1];
    CHECK(policy.resource==tool&&policy.output_slot==0&&policy.release_forward_metres==.2f&&policy.release_lateral_metres==-.1f&&policy.pickup_ns==200000000&&
          fabsf(policy.release_yaw-1.5707963f)<1e-6f);
    const auto mine=v::logistics_deposit_entity(m->logistics,0);
    const auto *stamp=v::world_placed_footprint(m->world,mine);CHECK(stamp&&stamp->active);
    const auto beta=m->players[1].entity,receiver=veinbash_test::subject(*m,"worker",1);
    CHECK(receiver.generation&&veinbash_test::reach_storage(*m,actor,hq));
    v::ItemInstanceView kit[2]{};uint32_t count{};CHECK(v::inventory_read_instances(stock,owner,hq,kit,2,&count)&&count==2);
    const auto exact=kit[0].entity,backup=kit[1].entity;
    CHECK(v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,exact),1)==v::INVENTORY_OK&&
          v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,backup),2)==v::INVENTORY_OK);
    const v::InventoryEndpoint grip{actor,0},other_grip{receiver,0},bag{exact};
    const auto visible=[](void *p,e::EcsEntity o,float x,float z){return v::match_visible(*static_cast<v::MatchRuntime *>(p),o,x,z);};
    namespace ld=v::logistics_detail;
    uint64_t before{},q{},revision{},check{};CHECK(v::inventory_deposit_remaining(stock,mine,&before)&&before==4&&
          v::inventory_read_revision(stock,owner,actor,&revision));
    v::GroundStackView out{};
    // Native contact is not an immediate player action and the direct two-hand extraction gate stays closed (timed native FSM separately tested).
    CHECK(!v::inventory_tool_usable(stock,actor,tool,true)&&
          ld::ground_extract_contact(m->logistics,owner,actor,mine,exact,grip,2,before,revision,cfg->ground_item_reach,visible,m,&out)==v::LOGISTICS_INTERRUPTED&&
          !out.entity.generation);
    const auto contact=[&](e::EcsEntity item,v::InventoryEndpoint ep,uint64_t amount,uint64_t expected,uint64_t rev,float reach,v::GroundContactVisible visibility=nullptr){
        return ld::ground_extract_contact(m->logistics,owner,actor,mine,item,ep,amount,expected,rev,reach,visibility?visibility:visible,m,&out);
    };
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_MOVE,{},{},{},-1.5f,1.5f}));
    for(uint32_t t=0;t<4000;++t){CHECK(v::match_tick(m));v::OrderView view{};CHECK(v::orders_view(m->orders,actor,&view));if(!view.active&&!view.pending)break;}
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP}));
    const auto pos=veinbash_test::position(m->world,actor)->translation;
    CHECK(hypotf(pos.x+.5f,pos.z-1.5f)<1.6f&&v::match_visible(*m,owner,-.5f,1.5f)&&v::match_can_change_equipment(*m,owner,actor)&&v::match_order_can_issue(m,owner,actor,{v::ORDER_GATHER,mine,hq}));
    CHECK(ld::ground_extract_contact(m->logistics,beta,actor,mine,exact,grip,2,before,revision,2,visible,m,&out)==v::LOGISTICS_OWNER&&
          contact(backup,grip,2,before,revision,2)==v::LOGISTICS_TOOL&&
          contact(exact,bag,2,before,revision,2)==v::LOGISTICS_INVALID&&
          contact(exact,grip,3,before,revision,2)==v::LOGISTICS_CAPACITY&&
          contact(exact,grip,2,before+1,revision,2)==v::LOGISTICS_STALE&&
          contact(exact,grip,2,before,revision+1,2)==v::LOGISTICS_STALE&&
          contact(exact,grip,2,before,revision,.05f)==v::LOGISTICS_INVALID);
    // Visibility failure injected at the ground contact (the actual deposit is visible).
    const auto only_deposit=[](void *,e::EcsEntity,float x,float z){return x==-.5f&&z==1.5f;};
    CHECK(contact(exact,grip,2,before,revision,2,only_deposit)==v::LOGISTICS_INVALID);
    CHECK(e::ecs_lock_structure(m->world.ecs));const auto locked=contact(exact,grip,2,before,revision,2);e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked==v::LOGISTICS_LIMIT&&!out.entity.generation&&v::inventory_deposit_remaining(stock,mine,&q)&&q==before&&
          v::inventory_read_revision(stock,owner,actor,&q)&&q==revision&&v::inventory_endpoint_quantity(stock,grip,ore,&q)&&q==0&&
          v::inventory_stats(stock).used_ground_stacks==0&&v::world_placed_footprint(m->world,mine)->active);
    CHECK(contact(exact,grip,2,before,revision,2)==v::LOGISTICS_OK&&out.amount.resource==ore&&out.amount.quantity==2&&
          v::inventory_ground_stack_view(stock,out.entity,&out)&&v::inventory_endpoint_quantity(stock,grip,ore,&q)&&q==0&&
          v::inventory_deposit_remaining(stock,mine,&q)&&q==2&&v::inventory_read_revision(stock,owner,actor,&q)&&q==revision&&
          fabsf(hypotf(out.x-pos.x,out.z-pos.z)-hypotf(policy.release_forward_metres,policy.release_lateral_metres))<1e-5f&&v::world_placed_footprint(m->world,mine)->active);
    const auto first=out.entity;const auto id=v::world_identity(m->world,first),token=out.revision;
    const auto *tr=static_cast<const veingine::scene::Transform *>(e::ecs_get_const(m->world.ecs,first,m->world.scene.local));
    const float direction=atan2f(-.5f-pos.x,1.5f-pos.z),yaw=direction+policy.release_yaw;
    CHECK(fabsf((out.x-pos.x)*sinf(direction)+(out.z-pos.z)*cosf(direction)-policy.release_forward_metres)<1e-5f&&
          fabsf((out.x-pos.x)*cosf(direction)-(out.z-pos.z)*sinf(direction)-policy.release_lateral_metres)<1e-5f);
    CHECK(id&&token&&tr&&fabsf(tr->rotation.y-sinf(yaw*.5f))<1e-5f&&fabsf(tr->rotation.w-cosf(yaw*.5f))<1e-5f);
    CHECK(contact(exact,grip,1,2,revision,2)==v::LOGISTICS_LIMIT&&contact(exact,grip,2,before,revision,2)==v::LOGISTICS_STALE&&
          v::inventory_deposit_remaining(stock,mine,&q)&&q==2);
    // An actual other owner can legally collect ownerless output; no recreation.
    CHECK(v::inventory_read_revision(stock,beta,receiver,&check)&&v::match_visible(*m,beta,out.x,out.z)&&
          v::match_pickup_stack(m,beta,receiver,id,other_grip,2,token,check)==v::INVENTORY_OK&&
          !v::world_resolve_identity(m->world,id).generation&&v::inventory_endpoint_quantity(stock,other_grip,ore,&q)&&q==2&&
          v::match_pickup_stack(m,owner,actor,id,grip,2,token,revision)==v::INVENTORY_STALE);
    // Final-depletion rollback: even after map release preflight, a structural
    // publication failure must leave source quantity, occupancy and revision intact.
    float blocked_y=123.f;
    CHECK(!v::map_sample_walkable(m->world.map,-.5f,1.5f,&blocked_y)&&blocked_y==123.f&&e::ecs_lock_structure(m->world.ecs));
    const auto final_locked=contact(exact,grip,2,2,revision,2);e::ecs_unlock_structure(m->world.ecs);
    CHECK(final_locked==v::LOGISTICS_LIMIT&&v::inventory_deposit_remaining(stock,mine,&q)&&q==2&&
          v::world_placed_footprint(m->world,mine)->active&&!v::map_sample_walkable(m->world.map,-.5f,1.5f,&blocked_y)&&
          blocked_y==123.f&&v::inventory_read_revision(stock,owner,actor,&q)&&q==revision&&v::inventory_stats(stock).used_ground_stacks==0);
    // Exact final depletion releases actual occupied terrain after atomic ground publication.
    CHECK(contact(exact,grip,2,2,revision,2)==v::LOGISTICS_OK&&v::inventory_deposit_remaining(stock,mine,&q)&&q==0&&
          !v::world_placed_footprint(m->world,mine)->active);
    float ground_y{};CHECK(v::map_sample_walkable(m->world.map,-.5f,1.5f,&ground_y));
    const auto final_id=v::world_identity(m->world,out.entity);CHECK(final_id&&final_id!=id&&
          v::match_pickup_stack(m,owner,actor,final_id,grip,2,out.revision,revision)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,grip,ore,&q)&&q==2&&v::inventory_endpoint_quantity(stock,other_grip,ore,&check)&&q+check==before&&
          !v::inventory_tool_usable(stock,actor,tool)&&v::inventory_stats(stock).used_ground_stacks==0&&v::inventory_integrity(stock));
    v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Native ground extraction contact: exact tool/grip, ownerless quantity, actual occupancy release, stale/lock/budget and two-owner conservation PASS; trusted contact only");
}
