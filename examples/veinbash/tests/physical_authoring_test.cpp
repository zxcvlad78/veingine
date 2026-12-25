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
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical authoring line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,16*12 do costs[i]=1 end
return {version=3,prefabs={
  {id='ore',components={item_mass={unit_mass=.5}}},
  {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=12,mass_kg=10},durability={current=100,maximum=100}}},
  {id='heavy_pack',components={instance_item={},item_mass={unit_mass=4},inventory_capacity={units=12,mass_kg=10}}},
  {id='worker',components={physical_inventory={},body_lift={max_kg=3},motion={speed=2,radius=.2},locomotion_profile={key='load'},vision={sight=8},health={hp=10}}},
  {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=16,rows=12,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-3.5,z=-3.5},{id='b',building='hall',x=3.5,z=3.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='back',items={'heavy_pack','pack'}},{id='grip',items={'pack'}}}}},
 deposits={{id='mine',resource='ore',quantity=20,x=-1,z=1,interact_range=1,work_ns=100000000}},
 recipes={},construction_plans={},recruitments={}})LUA";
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
 initial_containers={{owner='alpha',resource='pack',count=2},{owner='alpha',resource='heavy_pack',count=1}},
 locomotion_budget_kib=64,locomotion_profiles={{id='load',load_curve={{load=0,speed=1},{load=1,speed=0}}}}})
)LUA";
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key,const char *source=nullptr,size_t bytes=0){
    a::AssetHandle h{};a::AssetInfo info{};
    const auto rc=source?a::asset_request_memory(server,type,key,0,source,bytes,&h):a::asset_request(server,type,key,0,&h);
    if(rc!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Asset failure: %s\n",key);abort();}
    return h;
}
}
int main(int argc,char **argv){
    CHECK(argc==2);
    v::ContentLimits legacy{128,1<<20,2<<20,65536,1000000};auto physical=legacy;physical.physical_inventory_profile=true;
    uint32_t old_count{},new_count{};const auto *old_schemas=v::prefab_schemas(&old_count);const auto *new_schemas=v::prefab_schemas(&new_count,true);
    CHECK(new_count==old_count+2);for(uint32_t i=0;i<old_count;++i)CHECK(old_schemas[i]==new_schemas[i]);
    v::Content c{};char error[512]{};
    CHECK(!v::content_load(&c,scenario,sizeof(scenario)-1,legacy,error,sizeof(error))&&!c.prefabs);
    CHECK(v::content_load(&c,scenario,sizeof(scenario)-1,physical,error,sizeof(error))&&c.physical_inventory_profile);
    uint32_t body{};CHECK(v::content_find_actor(c,"worker",&body)&&v::prefab_physical_inventory(*c.actors[body])&&v::prefab_body_lift(*c.actors[body])->max_kg==3&&!v::prefab_inventory_capacity(*c.actors[body]));
    char wrong[sizeof(scenario)+64]{};const char *marker=strstr(scenario,"physical_inventory={},");CHECK(marker);
    const size_t prefix=size_t(marker-scenario);
    snprintf(wrong,sizeof(wrong),"%.*sinventory_capacity={units=2,mass_kg=10},%s",int(prefix),scenario,marker);
    CHECK(!v::content_load(&c,wrong,strlen(wrong),physical,error,sizeof(error))&&c.physical_inventory_profile);
    memcpy(wrong,scenario,sizeof(scenario));char *lift=strstr(wrong,"max_kg=3");CHECK(lift);lift[7]='0';
    CHECK(!v::content_load(&c,wrong,strlen(wrong),physical,error,sizeof(error)));
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&physical),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    const auto eh=request(assets,et,"physical-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"physical-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(raw&&cfg&&weather&&cfg->initial_instance_count==2);
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);const auto owner=m->players[0].entity,other=m->players[1].entity,actor=m->initial_entities[0];
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,owner,m->world.player));CHECK(player);const auto hq=player->headquarters;
    const auto *lift_schema=veingine::ecsdb::database_find(m->world.prefab_database,v::body_lift_schema.key);
    CHECK(lift_schema&&lift_schema->schema==&v::body_lift_schema&&lift_schema->component==m->world.body_lift&&
          v::world_physical_inventory(m->world,actor)&&!v::world_inventory_capacity(m->world,actor)&&v::world_body_lift(m->world,actor)->max_kg==3);
    v::InventoryTotals total{};uint64_t room{};uint32_t ore{},pack{},heavy{};
    CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"pack",&pack)&&v::content_find_resource(c,"heavy_pack",&heavy));
    CHECK(v::inventory_totals(stock,actor,&total)&&!total.capacity.units&&!total.units&&v::inventory_available(stock,actor,ore,&room)&&!room&&v::world_effective_speed(m->world,actor)==2);
    v::ItemInstanceView items[3]{};uint32_t count{};CHECK(v::inventory_read_instances(stock,owner,hq,items,3,&count)&&count==3);
    e::EcsEntity first{},second{},heavy_item{};
    for(uint32_t i=0;i<count;++i){if(items[i].resource==heavy)heavy_item=items[i].entity;else if(!first.generation)first=items[i].entity;else second=items[i].entity;}
    CHECK(first.generation&&second.generation&&heavy_item.generation&&v::world_identity(m->world,first)&&v::world_identity(m->world,first)!=v::world_identity(m->world,second));
    CHECK(veinbash_test::reach_storage(*m,actor,hq));
    CHECK(v::match_equip_item_instance(m,other,actor,v::world_identity(m->world,first),0)==v::INVENTORY_OWNER);
    CHECK(v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,heavy_item),0)==v::INVENTORY_CAPACITY);
    CHECK(v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,first),0)==v::INVENTORY_OK&&
          v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,second),1)==v::INVENTORY_OK);
    e::EcsEntity exact{};CHECK(v::inventory_slot_instance(stock,actor,0,&exact)&&exact==first&&
          v::inventory_slot_instance(stock,actor,1,&exact)&&exact==second&&v::world_body_lift(m->world,actor)->max_kg==3);
    CHECK(v::match_tick(m)&&fabsf(v::world_effective_speed(m->world,actor)-4.f/3.f)<1e-5f&&v::inventory_totals(stock,actor,&total)&&total.mass_kg==1&&!total.capacity.units);
    const auto deposit=v::logistics_deposit_entity(m->logistics,0);
    // Exact low-level stock operation fixture, not a physical logistics order:
    // worker tool/grip routing is intentionally still disabled.
    CHECK(v::inventory_available(stock,first,ore,&room)&&room==4&&v::inventory_extract(stock,owner,first,deposit,4)==v::INVENTORY_OK);
    CHECK(v::inventory_available(stock,second,ore,&room)&&room==0&&v::inventory_extract(stock,owner,second,deposit,1)==v::INVENTORY_CAPACITY);
    CHECK(v::inventory_transfer(stock,owner,first,second,{ore,2})==v::INVENTORY_OK&&v::inventory_totals(stock,actor,&total)&&total.mass_kg==3&&
          v::inventory_totals(stock,first,&total)&&total.mass_kg==1&&v::inventory_totals(stock,second,&total)&&total.mass_kg==1&&
          v::match_tick(m)&&v::world_effective_speed(m->world,actor)==0&&v::inventory_integrity(stock));
    CHECK(v::match_unequip_slot(m,owner,actor,0)==v::INVENTORY_TOOL);
    char path[]="/tmp/veinbash-physical-save-XXXXXX";const int fd=mkstemp(path);CHECK(fd>=0);
    const char sentinel[]="Existing save";CHECK(write(fd,sentinel,sizeof(sentinel))==ssize_t(sizeof(sentinel))&&close(fd)==0);
    CHECK(v::match_save_file(*m,path,17,{1<<20,1<<20,1024},true)==v::MATCH_SAVE_IO); // V3 idle save now enabled, create-only still protects existing file
    FILE *f=fopen(path,"rb");char readback[sizeof(sentinel)]{};CHECK(f&&fread(readback,1,sizeof(readback),f)==sizeof(readback)&&memcmp(readback,sentinel,sizeof(sentinel))==0&&fgetc(f)==EOF);fclose(f);unlink(path);
    auto invalid=*cfg;invalid.initial_instance_count=0;CHECK(!v::match_create(&c,raw,weather,invalid));
    v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Authored physical inventory MatchRuntime: physical ECS tag/lift, naked body, exact HQ bag, owner/access, lift mass and existing-save no-clobber PASS");
}
