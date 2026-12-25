#include "content/content.hpp"
#include "simulation/economy/inventory_grid.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "veingine/assets/binary.hpp"
#include "simulation/world/world.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/match_config.hpp"
#include "simulation/match/match_save.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace a=veingine::assets;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Inventory grid line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
// Deliberately non-production authored dimensions and explicit stack policy.
constexpr char scenario[]=R"LUA(
local costs={} for i=1,16*12 do costs[i]=1 end
return {version=3,prefabs={
  {id='ore',components={item_mass={unit_mass=.5},storage_footprint={width=2,height=1,max_stack=3,rotatable=true}}},
  {id='bar',components={item_mass={unit_mass=.5},storage_footprint={width=1,height=3,max_stack=1,rotatable=false}}},
  {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=12,mass_kg=10},storage_grid={width=3,height=2},storage_footprint={width=2,height=2,max_stack=1,rotatable=false}}},
  {id='tool',components={instance_item={},item_mass={unit_mass=.5},storage_footprint={width=1,height=2,max_stack=1,rotatable=true},durability={current=87,maximum=100}}},
  {id='worker',components={physical_inventory={},body_lift={max_kg=3},motion={speed=2,radius=.2},vision={sight=8},health={hp=10}}},
  {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}},
  {id='site',components={footprint={width=1,depth=1},inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=16,rows=12,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-3.5,z=-3.5},{id='b',building='hall',x=3.5,z=3.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='back',items={'pack'}},{id='grip',items={'bar','ore','tool'},grip={units=4,mass_kg=2}},{id='tool',items={'tool'}},{id='z_storage',items={'pack'}},{id='z_storage2',items={'pack'}}}}},
 deposits={{id='mine',resource='ore',quantity=8,x=-1,z=1,interact_range=1,work_ns=100000000}},
 recipes={},construction_plans={{prefab='site',construction={duration_ns=1000000000,work_access={offset_x=0,offset_z=1.5,range=1},inputs={{resource='bar',quantity=1},{resource='ore',quantity=1}}}}},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='worker',owner='alpha',x=-2,z=-3.5},{definition='worker',owner='alpha',x=-1,z=-3.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=80,max_archetypes=112,
 actor_limit=4,body_limit=8,corpse_loot_range=1.5,route_count=4,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=8,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,ground_item_reach=2,inventory_ground_stacks=4,initial_instances={{owner='alpha',resource='pack',count=3},{owner='alpha',resource='tool',count=1}}})
)LUA";
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key,const char *source=nullptr,size_t bytes=0){
    a::AssetHandle h{};a::AssetInfo info{};
    const auto rc=source?a::asset_request_memory(server,type,key,0,source,bytes,&h):a::asset_request(server,type,key,0,&h);
    if(rc!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Asset failure: %s\n",key);abort();}
    return h;
}
bool replace_text(char *dst,size_t cap,const char *from,const char *to){
    const auto *at=strstr(scenario,from);if(!at)return false;
    const auto n=snprintf(dst,cap,"%.*s%s%s",int(at-scenario),scenario,to,at+strlen(from));
    return n>0&&size_t(n)<cap;
}
}
#ifdef VEINBASH_GRID_UI_GL_FIXTURE
bool grid_inventory_popup_fixture(v::MatchRuntime &,e::EcsEntity actor,e::EcsEntity bag,uint32_t ore,const char *asset_root,const char *capture);
bool grid_compartment_popup_fixture(v::MatchRuntime &,e::EcsEntity actor,e::EcsEntity bag,e::EcsEntity other,e::EcsEntity third,uint32_t ore,const char *asset_root,const char *capture);
#endif
int main(int argc,char **argv){
#ifdef VEINBASH_GRID_UI_GL_FIXTURE
    CHECK(argc==4);
#else
    CHECK(argc==2);
#endif
    v::ContentLimits legacy{128,1<<20,2<<20,65536,1000000};
    auto physical=legacy;physical.physical_inventory_profile=true;
    auto grid=physical;grid.storage_grid_profile=true;
    uint32_t old{},body{},new_count{};
    const auto *a=v::prefab_schemas(&old),*b=v::prefab_schemas(&body,true),*c=v::prefab_schemas(&new_count,true,true);
    CHECK(body==old+2&&new_count==body+2);
    for(uint32_t i=0;i<old;++i)CHECK(a[i]==b[i]&&b[i]==c[i]);
    for(uint32_t i=old;i<body;++i)CHECK(b[i]==c[i]);
    v::Content content{};char error[512]{};
    CHECK(!v::content_load(&content,scenario,sizeof(scenario)-1,legacy,error,sizeof(error))&&!content.prefabs);
    CHECK(!v::content_load(&content,scenario,sizeof(scenario)-1,physical,error,sizeof(error))&&!content.prefabs);
    auto invalid=grid;invalid.physical_inventory_profile=false;
    CHECK(!v::content_load(&content,scenario,sizeof(scenario)-1,invalid,error,sizeof(error)));
    if(!v::content_load(&content,scenario,sizeof(scenario)-1,grid,error,sizeof(error))){fprintf(stderr,"%s\n",error);return 1;}
    CHECK(content.storage_grid_profile&&content.physical_inventory_profile);
    uint32_t ore{},bar{},pack{},tool{};
    CHECK(v::content_find_resource(content,"ore",&ore)&&v::content_find_resource(content,"bar",&bar)&&v::content_find_resource(content,"pack",&pack)&&v::content_find_resource(content,"tool",&tool));
    const auto *g=v::prefab_storage_grid(*content.resources[pack]);
    const auto *o=v::prefab_storage_footprint(*content.resources[ore]);
    const auto *bshape=v::prefab_storage_footprint(*content.resources[bar]);
    CHECK(g&&g->width==3&&g->height==2&&o&&o->width==2&&o->height==1&&o->max_stack==3&&o->rotatable&&bshape&&!bshape->rotatable);
    const auto *old_data=content.prefabs;
    char wrong[sizeof(scenario)+64]{};
    CHECK(replace_text(wrong,sizeof(wrong),"storage_grid={width=3,height=2}","storage_grid={width=0,height=2}")&&!v::content_load(&content,wrong,strlen(wrong),grid,error,sizeof(error))&&content.prefabs==old_data);
    CHECK(replace_text(wrong,sizeof(wrong),"width=2,height=2,max_stack=1","width=2,height=2,max_stack=2")&&!v::content_load(&content,wrong,strlen(wrong),grid,error,sizeof(error))&&content.prefabs==old_data);
    CHECK(replace_text(wrong,sizeof(wrong),"item_mass={unit_mass=.5},storage_footprint","storage_grid={width=2,height=2},item_mass={unit_mass=.5},storage_footprint")&&!v::content_load(&content,wrong,strlen(wrong),grid,error,sizeof(error))&&content.prefabs==old_data);

    uint64_t bits[4]{0,0,UINT64_MAX,UINT64_MAX};size_t words{};
    CHECK(v::storage_grid_word_count(*g,&words)&&words==1);
    v::StorageGridScratch cells{*g,bits,words};
    CHECK(v::storage_grid_reset(cells)&&bits[0]==0&&bits[2]==UINT64_MAX);
    v::StoragePlacement placement{7,7,true};
    CHECK(!v::storage_grid_find(cells,*bshape,&placement)&&placement.x==7&&placement.y==7&&placement.rotated);
    CHECK(v::storage_grid_claim(cells,*o,{0,0,false})&&bits[0]==3);
    const auto old_bits=bits[0];
    CHECK(!v::storage_grid_claim(cells,*o,{1,0,false})&&bits[0]==old_bits);
    CHECK(!v::storage_grid_claim(cells,*o,{UINT32_MAX,0,false})&&bits[0]==old_bits);
    CHECK(v::storage_grid_find(cells,*o,&placement)&&placement.x==2&&placement.y==0&&placement.rotated);
    CHECK(v::storage_grid_claim(cells,*o,placement));
    CHECK(v::storage_grid_find(cells,*o,&placement)&&placement.x==0&&placement.y==1&&!placement.rotated);
    CHECK(v::storage_grid_claim(cells,*o,placement)&&bits[0]==63&&!v::storage_grid_find(cells,*o,&placement));
    CHECK(!v::storage_grid_fits(cells,*bshape,{0,0,true}));
    CHECK(!v::storage_grid_reset({*g,bits,0})&&bits[0]==63);
    CHECK(!v::storage_grid_word_count({UINT32_MAX,2},&words));

    // Cross a machine word boundary and the second row: exact allocated bits,
    // no mutation on a late overlap even if earlier words would be free.
    v::StorageGridScratch wide{{65,2},bits,3};
    CHECK(v::storage_grid_reset(wide)&&bits[3]==UINT64_MAX);
    const v::StorageFootprint two{1,2,2,false};
    CHECK(v::storage_grid_claim(wide,two,{63,0,false})&&bits[0]==(UINT64_C(1)<<63)&&bits[1]==1&&bits[2]==3);
    const v::StorageFootprint full{1,64,2,false};
    uint64_t snapshot[4];memcpy(snapshot,bits,sizeof(bits));
    CHECK(!v::storage_grid_claim(wide,full,{0,0,false})&&!memcmp(snapshot,bits,sizeof(bits)));

    CHECK(v::storage_grid_reset(wide)&&v::storage_grid_claim(wide,{1,1,1,false},{40,1,false}));
    memcpy(snapshot,bits,sizeof(bits));
    CHECK(!v::storage_grid_claim(wide,full,{0,0,false})&&!memcmp(snapshot,bits,sizeof(bits)));

    // Independent scalar oracle for varied placements through all rows and
    // word boundaries, not only the hand-selected fixture.
    bool oracle[130]{};CHECK(v::storage_grid_reset(wide));
    uint32_t random=1;
    for(uint32_t i=0;i<1000;++i){
        random=random*1664525u+1013904223u;const uint32_t x=random%68;
        random=random*1664525u+1013904223u;const uint32_t y=random%4;
        random=random*1664525u+1013904223u;const uint32_t w=1+random%7;
        random=random*1664525u+1013904223u;const uint32_t h=1+random%3;
        const v::StorageFootprint shape{1,w,h,true};
        const bool rotate=(random>>8)&1u;
        const uint32_t rw=rotate?h:w,rh=rotate?w:h;
        bool fit=x+rw<=65&&y+rh<=2;
        if(fit)for(uint32_t r=0;r<rh;++r)for(uint32_t col=0;col<rw;++col)fit&=!oracle[(y+r)*65+x+col];
        memcpy(snapshot,bits,sizeof(bits));
        CHECK(v::storage_grid_fits(wide,shape,{x,y,rotate})==fit);
        CHECK(v::storage_grid_claim(wide,shape,{x,y,rotate})==fit);
        if(fit){for(uint32_t r=0;r<rh;++r)for(uint32_t col=0;col<rw;++col)oracle[(y+r)*65+x+col]=true;}
        else CHECK(!memcmp(snapshot,bits,sizeof(bits)));
        for(uint32_t j=0;j<130;++j)CHECK(bool(bits[j/64]&(UINT64_C(1)<<(j%64)))==oracle[j]);
        if(i%17==0){memset(oracle,0,sizeof(oracle));CHECK(v::storage_grid_reset(wide));}
    }
    // Actual authority integration: the authored bag is a unique ECS item,
    // quantities are native stack records, and two stacks may share a resource.
    v::World world{};CHECK(v::world_create(&world,&content,{{64,64,96},1<<20,1<<20}));
    auto spawn=[&](e::EcsEntity *out){return e::ecs_spawn(world.ecs,{nullptr,0},out)==e::ECS_OK;};
    e::EcsEntity owner{},foreign{},warehouse{},actor{};uint32_t worker{};
    CHECK(spawn(&owner)&&spawn(&foreign)&&spawn(&warehouse)&&v::content_find_actor(content,"worker",&worker)&&
          v::world_spawn_prefab(world,*content.actors[worker],{nullptr,0},1,&actor)==e::ECS_OK);
    v::InventoryConfig config{4,8,1<<20,8,3,1};
    auto *stock=v::inventory_create(world.ecs,&content,config,world.owner,world.inventory_capacity,&world);CHECK(stock);
    const uint32_t grip_items[]={bar,ore,tool};CHECK(bar<ore&&ore<tool);
    const v::GripCapacity grip_cap{6,3},small_grip{1,.25};
    const v::InventoryEquipmentSlot slots[]{{"back",&pack,1},{"grip",grip_items,3,v::inventory_no_item,&grip_cap},{"tool",&tool,1},{"z_small",&tool,1,v::inventory_no_item,&small_grip},{"z_storage",&pack,1}};
    CHECK(v::inventory_attach(stock,warehouse,owner,{100,100})==v::INVENTORY_OK&&v::inventory_attach_slots(stock,actor,owner,slots,5)==v::INVENTORY_OK);
    CHECK(v::inventory_seed(stock,owner,warehouse,{ore,6})==v::INVENTORY_OK&&v::inventory_seed(stock,owner,warehouse,{bar,1})==v::INVENTORY_OK);
    e::EcsEntity bag{},unique{},second_bag{};CHECK(v::inventory_seed_container_instance(stock,owner,warehouse,pack,&bag)==v::INVENTORY_OK&&v::inventory_seed_container_instance(stock,owner,warehouse,pack,&second_bag)==v::INVENTORY_OK&&v::inventory_seed_instance(stock,owner,warehouse,tool,&unique)==v::INVENTORY_OK);
    const auto *binding=veingine::ecsdb::database_find(world.prefab_database,v::storage_grid_schema.key);
    CHECK(binding&&binding->schema==&v::storage_grid_schema&&e::ecs_has(world.ecs,bag,binding->component));
    const auto bag_identity=v::world_identity(world,bag);
    CHECK(bag_identity&&v::inventory_transfer_and_equip_instance(stock,owner,bag,actor,0)==v::INVENTORY_OK);
    v::inventory_finish_bootstrap(stock);
    const v::InventoryEndpoint grip{actor,1},store{warehouse,v::inventory_no_item};
    CHECK(v::inventory_transfer_endpoint(stock,owner,store,grip,{ore,5})==v::INVENTORY_OK);
    auto gesture=[&](){v::InventoryGridGesture out{};v::inventory_read_revision(stock,owner,actor,&out.body_revision);v::inventory_read_revision(stock,owner,bag,&out.bag_revision);return out;};
    auto unchanged=[&](v::InventoryGridGesture before){const auto after=gesture();return before.body_revision==after.body_revision&&before.bag_revision==after.bag_revision;};
    v::InventoryGridEntryView rows[3]{};uint32_t n=0;uint64_t q=0;v::InventoryTotals total{};
    CHECK(v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&!n&&v::inventory_totals(stock,actor,&total)&&total.mass_kg==3);
    const auto stale=gesture();CHECK(stale.body_revision&&stale.bag_revision);
    CHECK(v::inventory_grid_stow(stock,foreign,grip,bag,stale,{ore,1},{0,0,false})==v::INVENTORY_OWNER&&unchanged(stale));
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,stale,{ore,2},{0,0,false},0,v::InventoryGridMode::preview)==v::INVENTORY_OK&&unchanged(stale)&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&!n);
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,stale,{ore,2},{0,0,false})==v::INVENTORY_OK&&!unchanged(stale));
    CHECK(v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].identity&&rows[0].amount.quantity==2);
    const uint64_t first=rows[0].identity;
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,stale,{ore,1},{0,1,false})==v::INVENTORY_STALE);
    auto now=gesture();
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,now,{ore,2},{1,0,false})==v::INVENTORY_CAPACITY&&unchanged(now));
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,now,{ore,2},{2,0,true})==v::INVENTORY_OK);
    CHECK(v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[0].identity==first&&rows[1].identity>first&&rows[1].placement.rotated);
    const uint64_t second=rows[1].identity;
    now=gesture();
    CHECK(v::inventory_stats(stock).used_stacks==config.max_stacks&&
          v::inventory_grid_stow(stock,owner,grip,bag,now,{ore,1},{0,1,false})==v::INVENTORY_LIMIT&&unchanged(now));
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,gesture(),{ore,1},{0,0,false},first)==v::INVENTORY_OK);
    CHECK(v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[0].amount.quantity==3&&rows[1].amount.quantity==2&&
          v::inventory_quantity(stock,bag,ore,&q)&&q==5&&v::inventory_totals(stock,bag,&total)&&total.stacks==2&&total.units==5&&total.mass_kg==2.5&&
          v::inventory_totals(stock,actor,&total)&&total.mass_kg==3&&v::inventory_integrity(stock));
    // A native invalid grid mutation cannot reinterpret existing positions
    // or fall back to ordinary storage. Restoring authored dimensions repairs
    // this deliberate external invariant violation without changing stock.
    const auto native_component=binding->component;const v::StorageGrid different{2,3};
    now=gesture();
    CHECK(e::ecs_set(world.ecs,bag,native_component,&different)==e::ECS_OK&&
          !v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&
          v::inventory_transfer(stock,owner,warehouse,bag,{ore,1})==v::INVENTORY_CAPACITY&&unchanged(now)&&
          e::ecs_set(world.ecs,bag,native_component,g)==e::ECS_OK&&v::inventory_integrity(stock));
    CHECK(v::inventory_grid_take(stock,owner,bag,second,grip,gesture(),1)==v::INVENTORY_OK);
    now=gesture();
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,now,{ore,1},{0,0,false},first)==v::INVENTORY_CAPACITY&&unchanged(now)&&
          v::inventory_grid_stow(stock,owner,grip,bag,now,{ore,1},{2,0,true},second)==v::INVENTORY_OK);
    now=gesture();uint32_t untouched=99;
    CHECK(!v::inventory_grid_read(stock,foreign,bag,rows,3,&untouched)&&untouched==99&&
          !v::inventory_grid_read(stock,owner,bag,rows,1,&untouched)&&untouched==99&&
          v::inventory_transfer(stock,owner,warehouse,bag,{ore,1})==v::INVENTORY_CAPACITY&&
          v::inventory_grid_reposition(stock,owner,bag,second,now.bag_revision,{1,0,true})==v::INVENTORY_CAPACITY&&unchanged(now));
    CHECK(v::inventory_grid_reposition(stock,owner,bag,first,now.bag_revision,{0,1,false})==v::INVENTORY_OK);
    CHECK(v::inventory_grid_take(stock,owner,bag,first,grip,gesture(),1)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[0].identity==first&&rows[0].amount.quantity==2&&rows[0].placement.y==1);
    CHECK(v::inventory_grid_take(stock,owner,bag,first,grip,gesture(),2)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].identity==second&&
          v::inventory_grid_take(stock,owner,bag,first,grip,gesture(),1)==v::INVENTORY_STALE);
    CHECK(v::inventory_grid_stow(stock,owner,grip,bag,gesture(),{ore,1},{0,0,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[1].identity>second);
    // Capacity-free body still has no pooled storage; a long item fails the
    // real geometry despite free kilograms and count in the same actual bag.
    CHECK(v::inventory_transfer_endpoint(stock,owner,grip,store,{ore,2})==v::INVENTORY_OK&&
          v::inventory_transfer_endpoint(stock,owner,store,grip,{bar,1})==v::INVENTORY_OK);
    now=gesture();CHECK(v::inventory_grid_stow(stock,owner,grip,bag,now,{bar,1},{0,0,false})==v::INVENTORY_CAPACITY&&unchanged(now));
    CHECK(v::inventory_transfer_endpoint(stock,owner,grip,store,{bar,1})==v::INVENTORY_OK);
    // Whole bag keeps actual placements and quantities through mount changes.
    now=gesture();uint64_t warehouse_revision{};CHECK(v::inventory_read_revision(stock,owner,warehouse,&warehouse_revision));
    CHECK(v::inventory_move_equipped_instance(stock,owner,bag,actor,0,now.body_revision,warehouse,v::inventory_no_item,warehouse_revision)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&
          v::inventory_transfer_and_equip_instance(stock,owner,bag,actor,0)==v::INVENTORY_OK&&v::world_identity(world,bag)==bag_identity&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[0].identity==second&&
          v::inventory_quantity(stock,bag,ore,&q)&&q==3&&v::inventory_quantity(stock,warehouse,ore,&q)&&q==3&&v::inventory_integrity(stock));
    now=gesture();v::GroundItemView ground{};
    CHECK(v::inventory_drop_instance(stock,owner,actor,bag,0,now.body_revision,0,0)==v::INVENTORY_OK&&
          v::inventory_ground_view(stock,bag,&ground)&&ground.mass_kg==2&&
          !v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&v::inventory_integrity(stock));
    uint64_t root_revision{};CHECK(v::inventory_read_revision(stock,owner,actor,&root_revision)&&
          v::inventory_pickup_instance(stock,owner,actor,bag,0,ground.revision,root_revision)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[0].identity==second&&
          !v::inventory_ground_view(stock,bag,&ground)&&v::inventory_integrity(stock));
    const uint64_t unique_id=v::world_identity(world,unique);CHECK(unique_id&&
          v::inventory_transfer_and_equip_instance(stock,owner,unique,actor,3)==v::INVENTORY_CAPACITY&&
          v::inventory_transfer_and_equip_instance(stock,owner,unique,actor,2)==v::INVENTORY_OK);
    const v::InventoryEndpoint tool_slot{actor,2};v::ItemInstanceView unique_view{};
    now=gesture();
    CHECK(v::inventory_grid_stow_instance(stock,owner,tool_slot,bag,now,unique,{0,1,false})==v::INVENTORY_CAPACITY&&unchanged(now)&&
          v::inventory_grid_stow_instance(stock,owner,{actor,0},bag,now,bag,{0,1,true})==v::INVENTORY_TOOL&&unchanged(now));
    CHECK(e::ecs_lock_structure(world.ecs));
    const auto locked_stow=v::inventory_grid_stow_instance(stock,owner,tool_slot,bag,now,unique,{0,1,true});
    e::ecs_unlock_structure(world.ecs);
    CHECK(locked_stow!=v::INVENTORY_OK&&unchanged(now)&&v::inventory_instance_view(stock,unique,&unique_view)&&unique_view.slot==2);
    CHECK(v::inventory_grid_stow_instance(stock,owner,tool_slot,bag,now,unique,{0,1,true},v::InventoryGridMode::preview)==v::INVENTORY_OK&&unchanged(now)&&
          v::inventory_grid_stow_instance(stock,owner,tool_slot,bag,now,unique,{0,1,true})==v::INVENTORY_OK&&v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3&&
          rows[2].instance&&rows[2].identity==unique_id&&rows[2].amount.quantity==1&&rows[2].durability==87&&rows[2].placement.rotated&&
          v::inventory_instance_view(stock,unique,&unique_view)&&unique_view.container==bag&&unique_view.slot==v::inventory_no_item&&
          v::inventory_totals(stock,actor,&total)&&total.mass_kg==2.5&&v::inventory_totals(stock,bag,&total)&&total.mass_kg==2&&total.instances==1&&v::inventory_integrity(stock));
    now=gesture();
    CHECK(v::inventory_transfer_instance(stock,owner,unique,warehouse)==v::INVENTORY_TOOL&&unchanged(now)&&
          v::inventory_grid_take_instance(stock,foreign,bag,unique,tool_slot,now)==v::INVENTORY_OWNER&&
          v::inventory_grid_reposition_instance(stock,owner,bag,unique,now.bag_revision,{0,0,false})==v::INVENTORY_CAPACITY&&unchanged(now));
    // Wear updates exact actual item and invalidates mounted bag token.
    CHECK(v::inventory_damage_instance(stock,owner,unique,9)==v::INVENTORY_OK&&!unchanged(now)&&
          v::inventory_grid_take_instance(stock,owner,bag,unique,tool_slot,now)==v::INVENTORY_STALE);
    now=gesture();CHECK(e::ecs_lock_structure(world.ecs));
    const auto locked_take=v::inventory_grid_take_instance(stock,owner,bag,unique,tool_slot,now);e::ecs_unlock_structure(world.ecs);
    CHECK(locked_take!=v::INVENTORY_OK&&unchanged(now)&&v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3&&rows[2].durability==78);
    // Actual unique direct handling is a single mixed ECS exchange, not
    // two successful-looking gestures through phantom temporary stock.
    now=gesture();CHECK(v::inventory_grid_drop_instance(stock,owner,bag,unique,tool_slot,now,0,0)==v::INVENTORY_TOOL&&unchanged(now));
    CHECK(v::inventory_grid_drop_instance(stock,owner,bag,unique,grip,now,0,0,v::InventoryGridMode::preview)==v::INVENTORY_OK&&unchanged(now));
    CHECK(e::ecs_lock_structure(world.ecs));
    const auto locked_drop_unique=v::inventory_grid_drop_instance(stock,owner,bag,unique,grip,now,0,0);e::ecs_unlock_structure(world.ecs);
    CHECK(locked_drop_unique!=v::INVENTORY_OK&&unchanged(now)&&!v::inventory_ground_view(stock,unique,&ground)&&v::inventory_integrity(stock));
    CHECK(v::inventory_grid_drop_instance(stock,owner,bag,unique,grip,now,0,0)==v::INVENTORY_OK&&
          v::inventory_ground_view(stock,unique,&ground)&&ground.item.durability==78&&v::world_identity(world,unique)==unique_id&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&v::inventory_integrity(stock));
    const auto exact_ground=ground.revision;now=gesture();
    CHECK(v::inventory_grid_pickup_instance(stock,owner,unique,exact_ground+1,bag,grip,now,{0,1,true})==v::INVENTORY_STALE&&unchanged(now)&&
          v::inventory_grid_pickup_instance(stock,owner,unique,exact_ground,bag,grip,now,{0,1,true},v::InventoryGridMode::preview)==v::INVENTORY_OK&&unchanged(now));
    CHECK(e::ecs_lock_structure(world.ecs));
    const auto locked_pickup_unique=v::inventory_grid_pickup_instance(stock,owner,unique,exact_ground,bag,grip,now,{0,1,true});e::ecs_unlock_structure(world.ecs);
    CHECK(locked_pickup_unique!=v::INVENTORY_OK&&unchanged(now)&&v::inventory_ground_view(stock,unique,&ground)&&ground.revision==exact_ground&&v::inventory_integrity(stock));
    CHECK(v::inventory_grid_pickup_instance(stock,owner,unique,exact_ground,bag,grip,now,{0,1,true})==v::INVENTORY_OK&&
          !v::inventory_ground_view(stock,unique,&ground)&&v::world_identity(world,unique)==unique_id&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3&&rows[2].identity==unique_id&&rows[2].durability==78&&v::inventory_integrity(stock));
    now=gesture();
    // Whole bag retains exact item, condition and placement when ownerless.
    CHECK(v::inventory_drop_instance(stock,owner,actor,bag,0,now.body_revision,0,0)==v::INVENTORY_OK&&
          v::inventory_ground_view(stock,bag,&ground)&&ground.mass_kg==2.5&&
          !v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&v::inventory_integrity(stock)&&
          v::inventory_read_revision(stock,owner,actor,&root_revision)&&
          v::inventory_pickup_instance(stock,owner,actor,bag,0,ground.revision,root_revision)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3&&rows[2].identity==unique_id&&rows[2].durability==78);
    CHECK(v::inventory_grid_take_instance(stock,owner,bag,unique,tool_slot,gesture(),v::InventoryGridMode::preview)==v::INVENTORY_OK&&
          v::inventory_grid_take_instance(stock,owner,bag,unique,tool_slot,gesture())==v::INVENTORY_OK&&
          v::inventory_instance_view(stock,unique,&unique_view)&&unique_view.container==actor&&unique_view.slot==2&&unique_view.durability==78&&
          v::world_identity(world,unique)==unique_id&&v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&v::inventory_integrity(stock));
    // Two actual worn bags, a completely full stack pool, one real empty
    // handling grip. Exact full relocation reuses the existing row/identity.
    CHECK(v::inventory_transfer_and_equip_instance(stock,owner,second_bag,actor,4)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&
          rows[0].amount.quantity==2&&rows[1].amount.quantity==1&&v::inventory_totals(stock,actor,&total)&&total.mass_kg==3);
    const auto older=rows[0].identity,newer=rows[1].identity;CHECK(older<newer);
    auto pair=[&](e::EcsEntity src,e::EcsEntity dst){v::InventoryGridTransferGesture g{};v::inventory_read_revision(stock,owner,actor,&g.body_revision);
        v::inventory_read_revision(stock,owner,src,&g.source_revision);v::inventory_read_revision(stock,owner,dst,&g.destination_revision);return g;};
    auto pair_unchanged=[&](v::InventoryGridTransferGesture g){const auto current=pair(bag,second_bag);
        return g.body_revision==current.body_revision&&g.source_revision==current.source_revision&&g.destination_revision==current.destination_revision;};
    const auto before=pair(bag,second_bag);
    CHECK(v::inventory_stats(stock).used_stacks==config.max_stacks&&
          v::inventory_grid_transfer(stock,foreign,bag,second_bag,grip,before,newer,1,{0,1,false})==v::INVENTORY_OWNER&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,before,newer,1,{0,1,false})==v::INVENTORY_STALE&&
          v::inventory_grid_transfer(stock,owner,bag,second_bag,tool_slot,before,newer,1,{0,1,false})==v::INVENTORY_TOOL&&
          v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,before,older,1,{0,1,false})==v::INVENTORY_LIMIT&&
          v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,before,newer,1,{0,1,false},0,v::InventoryGridMode::preview)==v::INVENTORY_OK&&pair_unchanged(before));
    CHECK(v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,before,newer,1,{0,1,false})==v::INVENTORY_OK&&
          !pair_unchanged(before)&&v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==1&&rows[0].identity==newer&&
          v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,before,older,2,{2,0,true})==v::INVENTORY_STALE);
    auto exact=pair(bag,second_bag);auto wrong_destination=exact;++wrong_destination.destination_revision;
    auto wrong_source=exact;++wrong_source.source_revision;
    CHECK(v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,wrong_destination,older,2,{2,0,true})==v::INVENTORY_STALE&&
          v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,wrong_source,older,2,{2,0,true})==v::INVENTORY_STALE&&pair_unchanged(exact)&&
          v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,exact,older,2,{0,1,false})==v::INVENTORY_CAPACITY&&pair_unchanged(exact)&&
          v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,exact,older,2,{2,0,true})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==2&&rows[0].identity==older&&rows[1].identity==newer&&
          v::inventory_stats(stock).used_stacks==config.max_stacks&&v::inventory_integrity(stock));
    CHECK(v::inventory_grid_transfer(stock,owner,second_bag,bag,grip,pair(second_bag,bag),newer,1,{0,0,false})==v::INVENTORY_OK&&
          v::inventory_grid_transfer(stock,owner,second_bag,bag,grip,pair(second_bag,bag),older,1,{0,0,false},newer)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==1&&rows[0].identity==older&&rows[0].amount.quantity==1&&
          v::inventory_grid_transfer(stock,owner,second_bag,bag,grip,pair(second_bag,bag),older,1,{0,0,false},newer)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].identity==newer&&rows[0].amount.quantity==3&&
          v::inventory_stats(stock).used_stacks==config.max_stacks-1&&v::inventory_integrity(stock));
    auto own=pair(bag,bag);
    CHECK(v::inventory_grid_transfer(stock,owner,bag,bag,grip,own,newer,1,{0,0,false},newer)==v::INVENTORY_INVALID&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,own,newer,1,{0,0,false})==v::INVENTORY_CAPACITY&&
          v::inventory_grid_transfer(stock,owner,bag,bag,tool_slot,own,newer,1,{0,1,false})==v::INVENTORY_TOOL&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,own,newer,1,{0,1,false},0,v::InventoryGridMode::preview)==v::INVENTORY_OK&&
          pair(bag,bag).body_revision==own.body_revision&&pair(bag,bag).source_revision==own.source_revision&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,own,newer,1,{0,1,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[0].identity==newer&&rows[0].amount.quantity==2&&
          rows[1].identity>newer&&rows[1].amount.quantity==1&&v::inventory_stats(stock).used_stacks==config.max_stacks&&
          v::inventory_totals(stock,actor,&total)&&total.mass_kg==3&&v::inventory_integrity(stock));
    const auto split=rows[1].identity;
    CHECK(v::inventory_grid_transfer(stock,owner,bag,bag,grip,own,newer,1,{2,0,false})==v::INVENTORY_STALE&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,pair(bag,bag),newer,1,{2,0,true})==v::INVENTORY_LIMIT&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,pair(bag,bag),newer,1,{0,1,false},split)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&rows[0].identity==newer&&rows[0].amount.quantity==1&&
          rows[1].identity==split&&rows[1].amount.quantity==2&&v::inventory_stats(stock).used_stacks==config.max_stacks&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,pair(bag,bag),split,2,{0,0,false},newer,v::InventoryGridMode::preview)==v::INVENTORY_OK&&
          v::inventory_grid_transfer(stock,owner,bag,bag,grip,pair(bag,bag),split,2,{0,0,false},newer)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].identity==newer&&rows[0].amount.quantity==3&&
          v::inventory_stats(stock).used_stacks==config.max_stacks-1&&v::inventory_integrity(stock));
    CHECK(v::inventory_grid_transfer(stock,owner,bag,second_bag,grip,pair(bag,second_bag),newer,1,{0,0,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==1&&rows[0].identity>newer&&rows[0].amount.quantity==1&&
          v::inventory_grid_stow_instance(stock,owner,tool_slot,bag,gesture(),unique,{2,0,false})==v::INVENTORY_OK);
    exact=pair(bag,second_bag);
    CHECK(v::inventory_grid_transfer_instance(stock,owner,bag,second_bag,{actor,3},exact,unique,{2,0,false})==v::INVENTORY_TOOL&&pair_unchanged(exact)&&
          v::inventory_grid_transfer_instance(stock,owner,bag,second_bag,grip,exact,unique,{0,0,false})==v::INVENTORY_CAPACITY&&pair_unchanged(exact)&&
          v::inventory_grid_transfer_instance(stock,owner,bag,second_bag,grip,exact,unique,{2,0,false},v::InventoryGridMode::preview)==v::INVENTORY_OK&&pair_unchanged(exact)&&
          v::inventory_grid_transfer_instance(stock,owner,bag,second_bag,grip,exact,unique,{2,0,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==2&&rows[1].instance&&rows[1].identity==unique_id&&rows[1].durability==78&&
          v::inventory_instance_view(stock,unique,&unique_view)&&unique_view.container==second_bag&&
          v::inventory_endpoint_quantity(stock,grip,ore,&q)&&q==0&&v::inventory_totals(stock,actor,&total)&&total.mass_kg==3&&v::inventory_integrity(stock));
    uint32_t visited=0;const auto visit=[](void *ctx,const v::InventorySaveNative &row){if(row.kind==v::save_grid_clock)++*static_cast<uint32_t *>(ctx);return true;};
    CHECK(v::inventory_save_visit(stock,world,visit,&visited)&&visited==1);
    v::inventory_destroy(stock);v::world_destroy(&world);
    // Full actual MatchRuntime route: obtain physical bag using normal
    // immediate command, gather real ore into grip, then use grid commands.
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&grid),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    const auto eh=request(assets,et,"grid-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"grid-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(raw&&cfg&&weather);
    auto *m=v::match_create(&content,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    stock=v::logistics_inventory(m->logistics);actor=m->initial_entities[0];owner=m->players[0].entity;foreign=m->players[1].entity;
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,owner,m->world.player));CHECK(player);
    warehouse=player->headquarters;
    CHECK(veinbash_test::reach_storage(*m,actor,warehouse));
    v::ItemInstanceView kit[4]{};CHECK(v::inventory_read_instances(stock,owner,warehouse,kit,4,&n)&&n==4);
    e::EcsEntity third_bag{};
    bag={};unique={};second_bag={};for(const auto &item:kit){if(item.resource==pack){if(!bag.generation)bag=item.entity;else if(!second_bag.generation)second_bag=item.entity;else third_bag=item.entity;}else if(item.resource==tool)unique=item.entity;}
    const auto id=v::world_identity(m->world,bag),tool_id=v::world_identity(m->world,unique),other_id=v::world_identity(m->world,second_bag),third_id=v::world_identity(m->world,third_bag);CHECK(id&&tool_id&&other_id&&third_id);
    const auto warehouse_id=v::world_identity(m->world,warehouse);
    uint64_t sr{},dr{};auto revisions=[&](){return v::inventory_read_revision(stock,owner,warehouse,&sr)&&v::inventory_read_revision(stock,owner,actor,&dr);};
    CHECK(warehouse_id&&revisions()&&v::match_storage_observable(*m,owner,actor,warehouse)&&!v::match_storage_observable(*m,foreign,actor,warehouse));
    const auto old_sr=sr,old_dr=dr;
    CHECK(v::match_storage_instance_transfer(m,owner,actor,warehouse_id,id,0,true,sr,dr,false)==v::INVENTORY_OK&&revisions()&&sr==old_sr&&dr==old_dr&&
          v::match_storage_instance_transfer(m,owner,actor,warehouse_id,id,2,true,sr,dr)==v::INVENTORY_TOOL&&revisions()&&sr==old_sr&&dr==old_dr&&
          v::match_storage_instance_transfer(m,foreign,actor,warehouse_id,id,0,true,sr,dr)!=v::INVENTORY_OK);
    CHECK(v::match_storage_instance_transfer(m,owner,actor,warehouse_id,id,0,true,sr,dr)==v::INVENTORY_OK&&revisions()&&
          v::match_storage_instance_transfer(m,owner,actor,warehouse_id,id,0,true,old_sr,old_dr)==v::INVENTORY_STALE);
    CHECK(v::match_storage_instance_transfer(m,owner,actor,warehouse_id,id,0,false,dr,sr,false)==v::INVENTORY_OK&&
          v::match_storage_instance_transfer(m,owner,actor,warehouse_id,id,0,false,dr,sr)==v::INVENTORY_OK&&revisions()&&
          v::match_storage_instance_transfer(m,owner,actor,warehouse_id,id,0,true,sr,dr)==v::INVENTORY_OK&&revisions()&&
          v::match_storage_instance_transfer(m,owner,actor,warehouse_id,tool_id,2,true,sr,dr)==v::INVENTORY_OK&&v::inventory_integrity(stock));
    const auto mine=v::logistics_deposit_entity(m->logistics,0);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,warehouse}));
    q=0;uint64_t left{};
    for(uint32_t t=0;t<4000&&!q;++t){
        CHECK(v::match_tick(m)&&v::inventory_endpoint_quantity(stock,{actor,1},ore,&q));
    }
    CHECK(q&&v::inventory_deposit_remaining(stock,mine,&left)&&left+q==8);
    now=gesture();CHECK(v::match_grid_stow(m,owner,actor,id,1,now,{ore,1},{0,0,false})==v::INVENTORY_INVALID&&unchanged(now));
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP}));
    now=gesture();
    CHECK(v::match_grid_stow(m,foreign,actor,id,1,now,{ore,1},{0,0,false})==v::INVENTORY_OWNER&&
          v::match_grid_stow(m,owner,m->initial_entities[1],id,1,now,{ore,1},{0,0,false})==v::INVENTORY_STALE&&unchanged(now)&&
          v::match_grid_stow(m,owner,actor,id,1,now,{ore,1},{0,0,false})==v::INVENTORY_OK);
    CHECK(v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].amount.quantity==1);
    CHECK(v::match_grid_reposition(m,owner,actor,id,rows[0].identity,gesture().bag_revision,{2,0,true})==v::INVENTORY_OK&&
          v::match_grid_take(m,owner,actor,id,1,gesture(),rows[0].identity,1)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&!n&&v::inventory_endpoint_quantity(stock,{actor,1},ore,&q)&&q+left==8&&v::inventory_integrity(stock));
    now=gesture();
    CHECK(v::match_grid_stow_instance(m,owner,actor,id,2,now,tool_id,{0,0,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].instance&&rows[0].identity==tool_id&&rows[0].durability==87&&
          v::match_grid_reposition_instance(m,owner,actor,id,tool_id,gesture().bag_revision,{0,0,true})==v::INVENTORY_OK&&
          v::match_grid_take_instance(m,owner,actor,id,2,gesture(),tool_id)==v::INVENTORY_OK&&
          v::inventory_instance_view(stock,unique,&unique_view)&&unique_view.slot==2&&unique_view.durability==87&&v::inventory_integrity(stock));
    // Actual V4 with two same-resource stacks, one retired highest stack
    // identity, and a unique item inside the actual ownerless grounded bag.
    if(q<3){
        CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,warehouse}));
        for(uint32_t t=0;t<4000&&q<3;++t)CHECK(v::match_tick(m)&&v::inventory_endpoint_quantity(stock,{actor,1},ore,&q));
        CHECK(q>=3&&veinbash_test::order(*m,actor,{v::ORDER_STOP}));
    }
    const auto actor_id=v::world_identity(m->world,actor),owner_id=v::world_identity(m->world,owner);
    const auto other_actor_id=v::world_identity(m->world,m->initial_entities[1]);CHECK(other_actor_id);
    CHECK(v::match_grid_stow(m,owner,actor,id,1,gesture(),{ore,1},{0,0,false})==v::INVENTORY_OK&&
          v::match_grid_stow(m,owner,actor,id,1,gesture(),{ore,1},{0,1,false})==v::INVENTORY_OK&&
          v::match_grid_stow(m,owner,actor,id,1,gesture(),{ore,1},{2,0,true})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3);
    const auto retired_stack=rows[2].identity;CHECK(retired_stack>rows[1].identity&&
          v::match_grid_take(m,owner,actor,id,1,gesture(),retired_stack,1)==v::INVENTORY_OK&&
          v::match_grid_stow_instance(m,owner,actor,id,2,gesture(),tool_id,{2,0,false})==v::INVENTORY_OK&&
          v::inventory_damage_instance(stock,owner,unique,9)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3&&rows[2].instance&&rows[2].durability==78);
    v::InventoryGridEntryView expected[3];memcpy(expected,rows,sizeof(expected));
    const auto *actor_pose=static_cast<const veingine::scene::Transform *>(e::ecs_get_const(m->world.ecs,actor,m->world.scene.local));CHECK(actor_pose);
    const float x=actor_pose->translation.x,z=actor_pose->translation.z;
    const auto pre_drop=gesture();
    CHECK(v::match_drop_item_instance(m,owner,actor,id,0,pre_drop.body_revision,x,z)==v::INVENTORY_OK&&v::inventory_ground_view(stock,bag,&ground)&&ground.mass_kg==2&&
          !v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&v::inventory_integrity(stock));
    // Active route is saved together with the actual dropped grid state.
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_MOVE,{},{},{},x+2.f,z})&&v::match_tick(m));
    v::OrderView active_move{};CHECK(v::orders_view(m->orders,actor,&active_move)&&active_move.active&&active_move.kind==v::ORDER_MOVE);
    const auto old_token=ground.revision;const uint64_t save_tick=m->tick;
    uint64_t old_body_revision{};CHECK(v::inventory_read_revision(stock,owner,actor,&old_body_revision));
    char path[]="/tmp/veinbash-grid-save-XXXXXX";const int fd=mkstemp(path);CHECK(fd>=0);
    const char sentinel[]="Existing save";CHECK(write(fd,sentinel,sizeof(sentinel))==ssize_t(sizeof(sentinel))&&close(fd)==0);
    constexpr uint64_t fingerprint=UINT64_C(0x891274543612);const v::MatchSaveLimits save_budget{4<<20,4<<20,2048};
    const auto *shape_binding=veingine::ecsdb::database_find(m->world.prefab_database,v::storage_footprint_schema.key);
    const auto *original_shape=v::prefab_storage_footprint(*content.resources[tool]);
    CHECK(shape_binding&&original_shape);
    auto wrong_shape=*original_shape;wrong_shape.width=2;
    CHECK(e::ecs_set(m->world.ecs,unique,shape_binding->component,&wrong_shape)==e::ECS_OK&&
          v::match_save_file(*m,path,fingerprint,save_budget,false)==v::MATCH_SAVE_UNSUPPORTED&&
          e::ecs_set(m->world.ecs,unique,shape_binding->component,original_shape)==e::ECS_OK);
    CHECK(v::match_save_file(*m,path,fingerprint,save_budget,true)==v::MATCH_SAVE_IO);
    FILE *f=fopen(path,"rb");char readback[sizeof(sentinel)]{};CHECK(f&&fread(readback,1,sizeof(readback),f)==sizeof(readback)&&memcmp(readback,sentinel,sizeof(sentinel))==0&&fgetc(f)==EOF);fclose(f);
    CHECK(v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
    f=fopen(path,"rb");CHECK(f&&fseek(f,0,SEEK_END)==0);const long bytes=ftell(f);CHECK(bytes>48&&fseek(f,0,SEEK_SET)==0);
    auto *original=static_cast<uint8_t *>(malloc(size_t(bytes))),*edit=static_cast<uint8_t *>(malloc(size_t(bytes)));
    CHECK(original&&edit&&fread(original,1,size_t(bytes),f)==size_t(bytes));fclose(f);
    CHECK(a::read_u32_le(original+8)==4);
    const auto read64=[](const uint8_t *p){return uint64_t(a::read_u32_le(p))|(uint64_t(a::read_u32_le(p+4))<<32);};
    const auto put64=[](uint8_t *p,uint64_t v){a::write_u32_le(p,uint32_t(v));a::write_u32_le(p+4,uint32_t(v>>32));};
    size_t cursor=48,section=0,wire_width{};CHECK(veingine::schema::schema_wire_size(v::grid_inventory_checkpoint_schema,&wire_width));
    for(uint32_t i=0;i<a::read_u32_le(original+12);++i){CHECK(cursor+24<=size_t(bytes));if(a::read_u32_le(original+cursor)==6){section=cursor;break;}cursor+=24+size_t(read64(original+cursor+16));}
    CHECK(section&&read64(original+section+16)==size_t(a::read_u32_le(original+section+4))*wire_width);
    auto reject=[&](size_t size){
        put64(edit+40,size);a::write_u32_le(edit+36,a::crc32c(edit+48,size-48));
        FILE *bad=fopen(path,"wb");if(!bad)return false;const bool ok=fwrite(edit,1,size,bad)==size;const bool closed=fclose(bad)==0;if(!ok||!closed)return false;
        auto *old=m;
        return v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_INVALID&&m==old&&m->tick==save_tick;
    };
    // Valid-CRC, valid-descriptor malformed rows: overlap, stack limit,
    // global identity water mark, and unique footprint overlap.
    for(uint32_t mutation=0;mutation<4;++mutation){
        memcpy(edit,original,size_t(bytes));bool changed=false;
        for(uint32_t i=0;i<a::read_u32_le(original+section+4);++i){
            auto *row=edit+section+24+size_t(i)*wire_width;v::InventoryCheckpointRow value{};
            CHECK(veingine::schema::schema_wire_decode(v::grid_inventory_checkpoint_schema,row,wire_width,&value));
            if(mutation==0&&value.kind==v::save_grid_stack&&value.stack_identity==expected[1].identity){value.x=0;value.y=0;changed=true;}
            if(mutation==1&&value.kind==v::save_grid_stack&&value.stack_identity==expected[0].identity){value.quantity=UINT64_MAX;changed=true;}
            if(mutation==2&&value.kind==v::save_grid_clock){value.quantity=0;changed=true;}
            if(mutation==3&&value.kind==v::save_grid_instance){value.x=0;value.y=0;changed=true;}
            if(changed){CHECK(veingine::schema::schema_wire_encode(v::grid_inventory_checkpoint_schema,&value,row,wire_width));break;}
        }
        CHECK(changed&&reject(size_t(bytes)));
    }
    // A missing clock descriptor row is corruption, not permission to
    // resurrect a previously retired semantic stack identity.
    memcpy(edit,original,size_t(bytes));v::InventoryCheckpointRow clock_row{};
    CHECK(veingine::schema::schema_wire_decode(v::grid_inventory_checkpoint_schema,edit+section+24,wire_width,&clock_row)&&clock_row.kind==v::save_grid_clock&&clock_row.quantity>=retired_stack);
    const size_t at=section+24;memmove(edit+at,edit+at+wire_width,size_t(bytes)-at-wire_width);
    a::write_u32_le(edit+section+4,a::read_u32_le(edit+section+4)-1);put64(edit+section+16,read64(edit+section+16)-wire_width);
    CHECK(reject(size_t(bytes)-wire_width));
    f=fopen(path,"wb");CHECK(f&&fwrite(original,1,size_t(bytes),f)==size_t(bytes)&&fclose(f)==0);
    auto *previous_match=m;CHECK(v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_OK&&m!=previous_match&&m->tick==save_tick);
    stock=v::logistics_inventory(m->logistics);actor=v::world_resolve_identity(m->world,actor_id);owner=v::world_resolve_identity(m->world,owner_id);
    bag=v::world_resolve_identity(m->world,id);unique=v::world_resolve_identity(m->world,tool_id);
    CHECK(actor.generation&&owner.generation&&bag.generation&&unique.generation&&v::inventory_ground_view(stock,bag,&ground)&&ground.mass_kg==2&&
          ground.revision!=old_token&&v::inventory_read_revision(stock,owner,actor,&root_revision)&&root_revision!=old_body_revision&&
          v::orders_view(m->orders,actor,&active_move)&&active_move.active&&active_move.kind==v::ORDER_MOVE&&
          !v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&v::inventory_integrity(stock));
    // The portable state must be independent of fresh native handles and
    // revisions: saving immediately after restoration is byte-identical.
    CHECK(v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
    f=fopen(path,"rb");CHECK(f&&fread(edit,1,size_t(bytes),f)==size_t(bytes)&&fgetc(f)==EOF&&memcmp(original,edit,size_t(bytes))==0);fclose(f);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&v::inventory_read_revision(stock,owner,actor,&root_revision)&&
          v::match_pickup_item_instance(m,owner,actor,id,0,old_token,root_revision)==v::INVENTORY_STALE&&
          v::match_pickup_item_instance(m,owner,actor,id,0,ground.revision,root_revision)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3&&
          v::match_grid_take(m,owner,actor,id,1,pre_drop,expected[0].identity,1)==v::INVENTORY_STALE);
    for(uint32_t i=0;i<n;++i)CHECK(rows[i].identity==expected[i].identity&&rows[i].instance==expected[i].instance&&
        rows[i].amount.resource==expected[i].amount.resource&&rows[i].amount.quantity==expected[i].amount.quantity&&
        rows[i].placement.x==expected[i].placement.x&&rows[i].placement.y==expected[i].placement.y&&rows[i].placement.rotated==expected[i].placement.rotated&&
        rows[i].durability==expected[i].durability&&rows[i].maximum==expected[i].maximum);
    CHECK(v::match_grid_take_instance(m,owner,actor,id,2,gesture(),tool_id)==v::INVENTORY_OK&&
          v::match_grid_stow(m,owner,actor,id,1,gesture(),{ore,1},{2,0,true})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==3&&rows[2].identity>retired_stack);
    for(uint32_t i=0;i<n;++i)CHECK(v::match_grid_take(m,owner,actor,id,1,gesture(),rows[i].identity,rows[i].amount.quantity)==v::INVENTORY_OK);
    CHECK(v::inventory_instance_view(stock,unique,&unique_view)&&unique_view.slot==2&&unique_view.durability==78&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&!n&&v::inventory_endpoint_quantity(stock,{actor,1},ore,&q)&&q>=3&&v::inventory_integrity(stock));
    // Direct ground/grid handling requires a real EMPTY compatible grip,
    // yet commits only once. No transient stock or fake body capacity.
    const auto *current_pose=static_cast<const veingine::scene::Transform *>(e::ecs_get_const(m->world.ecs,actor,m->world.scene.local));CHECK(current_pose);
    const float gx=current_pose->translation.x,gz=current_pose->translation.z;
    e::EcsEntity commodity_ground{},second_ground{};const auto original_held=q;
    CHECK(v::match_drop_stack(m,owner,actor,{actor,1},{ore,q},gesture().body_revision,gx,gz,&commodity_ground)==v::INVENTORY_OK);
    v::GroundStackView ground_stack{};CHECK(v::inventory_ground_stack_view(stock,commodity_ground,&ground_stack));
    const auto ground_id=v::world_identity(m->world,commodity_ground),stale_ground=ground_stack.revision;
    CHECK(v::match_grid_pickup_stack(m,owner,actor,ground_id,stale_ground,id,1,gesture(),2,{0,0,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].amount.quantity==2&&
          v::inventory_endpoint_quantity(stock,{actor,1},ore,&q)&&q==0&&
          v::inventory_ground_stack_view(stock,commodity_ground,&ground_stack)&&ground_stack.amount.quantity==original_held-2);
    const auto stack_id=rows[0].identity;now=gesture();
    CHECK(v::match_grid_pickup_stack(m,owner,actor,ground_id,stale_ground,id,1,now,1,{0,0,false},stack_id)==v::INVENTORY_STALE&&unchanged(now));
    CHECK(e::ecs_lock_structure(m->world.ecs));
    const auto locked_drop=v::match_grid_drop_stack(m,owner,actor,id,1,now,stack_id,1,gx,gz,&second_ground);e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked_drop!=v::INVENTORY_OK&&!second_ground.generation&&unchanged(now)&&v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&rows[0].amount.quantity==2);
    CHECK(v::match_grid_drop_stack(m,owner,actor,id,1,now,stack_id,1,gx,gz,&second_ground)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&rows[0].identity==stack_id&&rows[0].amount.quantity==1&&v::inventory_ground_stack_view(stock,second_ground,&ground_stack));
    const auto second_id=v::world_identity(m->world,second_ground),second_token=ground_stack.revision;
    now=gesture();CHECK(e::ecs_lock_structure(m->world.ecs));
    const auto locked_pickup=v::match_grid_pickup_stack(m,owner,actor,second_id,second_token,id,1,now,1,{0,0,false},stack_id);e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked_pickup!=v::INVENTORY_OK&&unchanged(now)&&v::inventory_ground_stack_view(stock,second_ground,&ground_stack));
    CHECK(v::match_grid_pickup_stack(m,owner,actor,second_id,second_token,id,1,now,1,{0,0,false},stack_id)==v::INVENTORY_OK&&
          !v::inventory_ground_stack_view(stock,second_ground,&ground_stack)&&v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&rows[0].amount.quantity==2);
    // Pick the actual remaining old ground with the same free grip, then
    // take exact stacked quantity back into the real hand.
    CHECK(v::inventory_ground_stack_view(stock,commodity_ground,&ground_stack));
    const auto remaining_quantity=ground_stack.amount.quantity;
    CHECK(v::match_grid_pickup_stack(m,owner,actor,ground_id,ground_stack.revision,id,1,gesture(),remaining_quantity,{0,1,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2&&v::inventory_integrity(stock));
    for(uint32_t i=0;i<n;++i)CHECK(v::match_grid_take(m,owner,actor,id,1,gesture(),rows[i].identity,rows[i].amount.quantity)==v::INVENTORY_OK);
    CHECK(v::inventory_endpoint_quantity(stock,{actor,1},ore,&q)&&q==original_held&&v::inventory_integrity(stock));
    free(edit);free(original);
    // Actual match two mounted containers, commands and portable V4. The
    // second bag comes from native HQ stock, never from a virtual UI pocket.
    warehouse=v::world_resolve_identity(m->world,warehouse_id);second_bag=v::world_resolve_identity(m->world,other_id);
    CHECK(warehouse.generation&&second_bag.generation&&veinbash_test::reach_storage(*m,actor,warehouse)&&revisions()&&q==3&&
          v::match_storage_instance_transfer(m,owner,actor,warehouse_id,other_id,3,true,sr,dr)==v::INVENTORY_OK&&
          v::match_grid_stow(m,owner,actor,id,1,gesture(),{ore,2},{0,0,false})==v::INVENTORY_OK&&
          v::match_grid_stow(m,owner,actor,id,1,gesture(),{ore,1},{0,1,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==2);
    const auto dual_stack=rows[0].identity;const auto pair_before=pair(bag,second_bag);
    CHECK(v::match_grid_transfer(m,owner,actor,id,other_id,1,pair_before,dual_stack,2,{0,0,false},0,v::InventoryGridMode::preview)==v::INVENTORY_OK&&pair_unchanged(pair_before)&&
          v::match_grid_transfer(m,m->players[1].entity,actor,id,other_id,1,pair_before,dual_stack,2,{0,0,false})==v::INVENTORY_OWNER&&
          v::match_grid_transfer(m,owner,v::world_resolve_identity(m->world,other_actor_id),id,other_id,1,pair_before,dual_stack,2,{0,0,false})==v::INVENTORY_STALE&&
          v::match_grid_transfer(m,owner,actor,id,other_id,1,pair_before,dual_stack,2,{0,0,false})==v::INVENTORY_OK&&
          v::match_grid_transfer(m,owner,actor,id,other_id,1,pair_before,dual_stack,1,{0,1,false})==v::INVENTORY_STALE&&
          v::match_grid_stow_instance(m,owner,actor,id,2,gesture(),tool_id,{2,0,false})==v::INVENTORY_OK&&
          v::match_grid_transfer_instance(m,owner,actor,id,other_id,1,pair(bag,second_bag),tool_id,{2,0,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==2&&rows[0].identity==dual_stack&&rows[0].amount.quantity==2&&
          rows[1].instance&&rows[1].identity==tool_id&&rows[1].durability==78&&
          v::inventory_totals(stock,actor,&total)&&total.mass_kg==3&&v::inventory_integrity(stock));
    const auto split_scope=pair(second_bag,second_bag);
    CHECK(v::match_grid_transfer(m,owner,actor,other_id,other_id,1,split_scope,dual_stack,1,{0,1,false})==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==3&&rows[0].identity==dual_stack&&rows[0].amount.quantity==1&&
          rows[1].amount.quantity==1&&rows[1].identity>dual_stack&&rows[2].identity==tool_id);
    const auto dual_split=rows[1].identity;
    const auto old_dual=pair(second_bag,bag);CHECK(v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
    f=fopen(path,"rb");CHECK(f&&fseek(f,0,SEEK_END)==0);const long dual_bytes=ftell(f);CHECK(dual_bytes>48&&fseek(f,0,SEEK_SET)==0);
    auto *dual_original=static_cast<uint8_t *>(malloc(size_t(dual_bytes))),*dual_copy=static_cast<uint8_t *>(malloc(size_t(dual_bytes)));
    CHECK(dual_original&&dual_copy&&fread(dual_original,1,size_t(dual_bytes),f)==size_t(dual_bytes)&&fclose(f)==0);
    CHECK(v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_OK&&
          v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
    f=fopen(path,"rb");CHECK(f&&fread(dual_copy,1,size_t(dual_bytes),f)==size_t(dual_bytes)&&fgetc(f)==EOF&&fclose(f)==0&&
          memcmp(dual_original,dual_copy,size_t(dual_bytes))==0);
    free(dual_original);free(dual_copy);
    printf("Actual dual mounted V4 exact save/re-save PASS (%ld bytes)\n",dual_bytes);
    stock=v::logistics_inventory(m->logistics);actor=v::world_resolve_identity(m->world,actor_id);owner=v::world_resolve_identity(m->world,owner_id);
    bag=v::world_resolve_identity(m->world,id);second_bag=v::world_resolve_identity(m->world,other_id);unique=v::world_resolve_identity(m->world,tool_id);
    warehouse=v::world_resolve_identity(m->world,warehouse_id);
    CHECK(v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&rows[0].amount.quantity==1&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==3&&rows[0].identity==dual_stack&&rows[0].amount.quantity==1&&
          rows[1].identity==dual_split&&rows[1].amount.quantity==1&&rows[2].identity==tool_id&&rows[2].durability==78&&v::inventory_integrity(stock)&&
          v::match_grid_transfer(m,owner,actor,other_id,other_id,1,split_scope,dual_split,1,{0,0,false},dual_stack)==v::INVENTORY_STALE&&
          v::match_grid_transfer(m,owner,actor,other_id,id,1,old_dual,dual_stack,1,{0,0,false})==v::INVENTORY_STALE&&
          v::match_grid_transfer(m,owner,actor,other_id,other_id,1,pair(second_bag,second_bag),dual_split,1,{0,0,false},dual_stack)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,second_bag,rows,3,&n)&&n==2&&rows[0].identity==dual_stack&&rows[0].amount.quantity==2&&v::inventory_integrity(stock));
#ifdef VEINBASH_GRID_UI_GL_FIXTURE
    CHECK(grid_compartment_popup_fixture(*m,actor,bag,second_bag,v::world_resolve_identity(m->world,third_id),ore,argv[2],argv[3]));
#endif
    v::InventoryGridGesture other_g{pair(second_bag,bag).body_revision,pair(second_bag,bag).source_revision};
    CHECK(v::match_grid_take(m,owner,actor,other_id,1,other_g,dual_stack,2)==v::INVENTORY_OK);
    other_g={pair(second_bag,bag).body_revision,pair(second_bag,bag).source_revision};
    CHECK(v::match_grid_take_instance(m,owner,actor,other_id,2,other_g,tool_id)==v::INVENTORY_OK&&
          revisions()&&v::match_storage_instance_transfer(m,owner,actor,warehouse_id,other_id,3,false,dr,sr)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==1&&v::match_grid_take(m,owner,actor,id,1,gesture(),rows[0].identity,1)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{actor,1},ore,&q)&&q==3&&v::inventory_integrity(stock));
    unlink(path);
#ifdef VEINBASH_GRID_UI_GL_FIXTURE
    if(q<3){
        CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,warehouse}));
        for(uint32_t t=0;t<4000&&q<3;++t)CHECK(v::match_tick(m)&&v::inventory_endpoint_quantity(stock,{actor,1},ore,&q));
        CHECK(q>=3&&veinbash_test::order(*m,actor,{v::ORDER_STOP}));
    }
    CHECK(v::match_grid_stow(m,owner,actor,id,1,gesture(),{ore,1},{0,0,false})==v::INVENTORY_OK&&
          grid_inventory_popup_fixture(*m,actor,bag,ore,argv[2],argv[3]));
#endif
    // Trusted atomic recipe output transaction in a real finished HQ.
    // The recipe scheduler will be wired separately outside structural queries.
    CHECK(v::inventory_endpoint_quantity(stock,{actor,1},ore,&q)&&q>=2&&
          v::inventory_transfer_endpoint(stock,owner,{actor,1},{warehouse,v::inventory_no_item},{ore,q})==v::INVENTORY_OK);
    uint64_t materials{};CHECK(v::inventory_quantity(stock,warehouse,ore,&materials)&&materials>=2&&pack<tool);
    const v::ResourceAmount inputs[]{{ore,2}},one_input[]{{ore,1}},unique_inputs[]{{pack,1}},outputs[]{{bar,1},{pack,1},{tool,1}};
    const v::ResourceAmount unavailable[]{{ore,materials+1}};uint64_t bar_before{};CHECK(v::inventory_quantity(stock,warehouse,bar,&bar_before));
    uint64_t native_revision{};CHECK(v::inventory_read_revision(stock,owner,warehouse,&native_revision));
    const auto stats_before=v::inventory_stats(stock);
    veingine::ecsdb::SnapshotEntity identity_rows[128]{};uint32_t identity_count{};uint64_t issued{};
    CHECK(v::world_identity_collect(m->world,identity_rows,128,&identity_count,&issued));
    auto craft_unchanged=[&](){uint64_t revision{},amount{},watermark{};uint32_t count{};
        return v::inventory_read_revision(stock,owner,warehouse,&revision)&&revision==native_revision&&
           v::inventory_quantity(stock,warehouse,ore,&amount)&&amount==materials&&v::inventory_stats(stock).used_instances==stats_before.used_instances&&
           v::inventory_stats(stock).used_stacks==stats_before.used_stacks&&v::world_identity_collect(m->world,identity_rows,128,&count,&watermark)&&
           count==identity_count&&watermark==issued&&v::inventory_integrity(stock);};
    CHECK(v::inventory_convert(stock,m->players[1].entity,warehouse,inputs,1,outputs,3)==v::INVENTORY_OWNER&&craft_unchanged()&&
          v::inventory_convert(stock,owner,warehouse,unique_inputs,1,outputs,3)==v::INVENTORY_INVALID&&craft_unchanged()&&
          v::inventory_convert(stock,owner,warehouse,unavailable,1,outputs,3)==v::INVENTORY_INSUFFICIENT&&craft_unchanged());
    CHECK(e::ecs_lock_structure(m->world.ecs));const auto locked_craft=v::inventory_convert(stock,owner,warehouse,inputs,1,outputs,3);e::ecs_unlock_structure(m->world.ecs);
    CHECK(locked_craft!=v::INVENTORY_OK&&craft_unchanged());
    // Capacity failure occurs after private output staging, not merely before
    // spawn: net units fit but the newly crafted item mass does not.
    CHECK(v::inventory_totals(stock,warehouse,&total));
    const auto original_capacity=total.capacity;
    const v::InventoryCapacity tight{total.units+2,total.mass_kg+.25};
    CHECK(e::ecs_set(m->world.ecs,warehouse,m->world.inventory_capacity,&tight)==e::ECS_OK&&
          v::inventory_convert(stock,owner,warehouse,one_input,1,outputs,3)==v::INVENTORY_CAPACITY&&craft_unchanged()&&
          e::ecs_set(m->world.ecs,warehouse,m->world.inventory_capacity,&original_capacity)==e::ECS_OK);
    const auto staged_bytes=v::inventory_stats(stock).allocated_bytes;
    const v::ResourceAmount excessive[]{{tool,8}};
    CHECK(v::inventory_convert(stock,owner,warehouse,one_input,1,excessive,1)==v::INVENTORY_LIMIT&&craft_unchanged());
    CHECK(v::inventory_convert(stock,owner,warehouse,inputs,1,outputs,3)==v::INVENTORY_OK&&
          v::inventory_quantity(stock,warehouse,ore,&q)&&q==materials-2&&v::inventory_quantity(stock,warehouse,bar,&q)&&q==bar_before+1&&
          v::inventory_stats(stock).allocated_bytes==staged_bytes&&v::inventory_stats(stock).used_instances==stats_before.used_instances+2&&v::inventory_integrity(stock));
    v::ItemInstanceView crafted[8]{};CHECK(v::inventory_read_instances(stock,owner,warehouse,crafted,8,&n));
    e::EcsEntity crafted_bag{},crafted_tool{};
    for(uint32_t i=0;i<n;++i)if(v::world_identity(m->world,crafted[i].entity)>issued){
        if(crafted[i].resource==pack)crafted_bag=crafted[i].entity;
        else if(crafted[i].resource==tool&&crafted[i].durability==87)crafted_tool=crafted[i].entity;
    }
    v::StorageGrid crafted_grid{};uint64_t crafted_revision{};
    CHECK(crafted_bag.generation&&crafted_tool.generation&&v::world_identity(m->world,crafted_bag)==issued+1&&v::world_identity(m->world,crafted_tool)==issued+2&&
          v::inventory_grid_layout(stock,owner,crafted_bag,&crafted_grid)&&crafted_grid.width==3&&crafted_grid.height==2&&
          v::inventory_grid_read(stock,owner,crafted_bag,rows,3,&n)&&!n&&v::inventory_read_revision(stock,owner,crafted_bag,&crafted_revision)&&crafted_revision&&v::inventory_integrity(stock));
    CHECK(v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK&&
          v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_OK);
    stock=v::logistics_inventory(m->logistics);owner=v::world_resolve_identity(m->world,owner_id);
    warehouse=v::world_resolve_identity(m->world,warehouse_id);
    crafted_bag=v::world_resolve_identity(m->world,issued+1);crafted_tool=v::world_resolve_identity(m->world,issued+2);
    CHECK(v::inventory_instance_view(stock,crafted_tool,&unique_view)&&unique_view.container==warehouse&&unique_view.durability==87&&
          v::inventory_instance_view(stock,crafted_bag,&unique_view)&&unique_view.container==warehouse&&
          v::inventory_grid_read(stock,owner,crafted_bag,rows,3,&n)&&!n&&v::inventory_read_revision(stock,owner,crafted_bag,&root_revision)&&root_revision!=crafted_revision&&
          v::inventory_quantity(stock,warehouse,bar,&q)&&q==bar_before+1&&v::inventory_integrity(stock));
    unlink(path);
    puts("Native mixed physical unique output transaction: true bag/tool, mass rollback after private spawn, identity watermark and structural lock PASS");
    // Grid profile must not pretend real worn bag slots are pooled carrier
    // stock. Use existing held/actual storage paths on an authored site.
    actor=v::world_resolve_identity(m->world,actor_id);bag=v::world_resolve_identity(m->world,id);
    uint32_t site_index{};e::EcsEntity site{};
    CHECK(v::content_find_building(content,"site",&site_index));
    const auto site_placement=v::match_snap_placement(*m,owner,site_index,0,-3.5f,false,3);
    fprintf(stderr,"Grid site snap x=%f z=%f status=%u\n",site_placement.x,site_placement.z,unsigned(site_placement.status));
    CHECK(site_placement.status==v::PLACEMENT_OK&&v::match_place_site(m,owner,site_index,site_placement.x,site_placement.z,&site)==v::CONSTRUCTION_OK);
    const auto site_id=v::world_identity(m->world,site);uint64_t before_bar{},before_ore{},held{},delivered{};
    CHECK(site_id&&v::inventory_quantity(stock,warehouse,bar,&before_bar)&&before_bar==bar_before+1&&
        v::inventory_quantity(stock,warehouse,ore,&before_ore));
    fprintf(stdout,"Physical grid haul initial warehouse: ore=%llu bar=%llu\n",(unsigned long long)before_ore,(unsigned long long)before_bar);
    CHECK(before_ore>0&&v::inventory_endpoint_quantity(stock,{actor,1},bar,&held)&&held==0&&
        v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&n==0&&veinbash_test::order(*m,actor,{v::ORDER_HAUL,warehouse,site,{bar,1}}));
    v::LogisticsTask haul{};
    for(uint32_t t=0;t<4000&&!held;++t){
        CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&haul)&&haul.carrier.endpoint.container==actor&&haul.carrier.endpoint.slot==1&&
              v::inventory_endpoint_quantity(stock,{actor,1},bar,&held));
    }
    CHECK(held==1&&haul.loaded==1&&!haul.delivered&&v::inventory_quantity(stock,site,bar,&delivered)&&!delivered&&
        v::inventory_quantity(stock,warehouse,bar,&q)&&q+held==before_bar&&v::inventory_integrity(stock));
    // V4 persists the exact physically loaded hand and pending delivery.
    CHECK(v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
    f=fopen(path,"rb");CHECK(f&&fseek(f,0,SEEK_END)==0);const long haul_bytes=ftell(f);CHECK(haul_bytes>48&&fseek(f,0,SEEK_SET)==0);
    auto *haul_original=static_cast<uint8_t *>(malloc(size_t(haul_bytes))),*haul_copy=static_cast<uint8_t *>(malloc(size_t(haul_bytes)));
    CHECK(haul_original&&haul_copy&&fread(haul_original,1,size_t(haul_bytes),f)==size_t(haul_bytes)&&fclose(f)==0);
    const auto read_haul64=[](const uint8_t *p){return uint64_t(a::read_u32_le(p))|(uint64_t(a::read_u32_le(p+4))<<32);};
    size_t cursor_haul=48,section_haul=0,haul_wire{};
    CHECK(veingine::schema::schema_wire_size(v::physical_logistics_checkpoint_schema,&haul_wire)&&a::read_u32_le(haul_original+8)==4);
    for(uint32_t i=0;i<a::read_u32_le(haul_original+12);++i){
        CHECK(cursor_haul+24<=size_t(haul_bytes));const auto width=read_haul64(haul_original+cursor_haul+16);
        CHECK(width<=size_t(haul_bytes)-cursor_haul-24);
        if(a::read_u32_le(haul_original+cursor_haul)==8){section_haul=cursor_haul;break;}
        cursor_haul+=24+size_t(width);
    }
    CHECK(section_haul&&a::read_u32_le(haul_original+section_haul+4)==1&&read_haul64(haul_original+section_haul+16)==haul_wire);
    auto write_haul=[&](const uint8_t *data){FILE *out=fopen(path,"wb");if(!out)return false;const bool ok=fwrite(data,1,size_t(haul_bytes),out)==size_t(haul_bytes);return fclose(out)==0&&ok;};
    for(uint32_t i=0;i<3;++i){
        memcpy(haul_copy,haul_original,size_t(haul_bytes));auto *row=haul_copy+section_haul+24;v::LogisticsCheckpointRow native{};
        CHECK(veingine::schema::schema_wire_decode(v::physical_logistics_checkpoint_schema,row,haul_wire,&native));
        if(!i)strcpy(native.grip_slot,"tool"); // does not supply a grip
        else if(i==1){native.requested=2;native.loaded=2;} // only one real bar
        else native.owner=v::world_identity(m->world,m->players[1].entity);
        CHECK(veingine::schema::schema_wire_encode(v::physical_logistics_checkpoint_schema,&native,row,haul_wire));
        a::write_u32_le(haul_copy+36,a::crc32c(haul_copy+48,size_t(haul_bytes)-48));CHECK(write_haul(haul_copy));
        auto *previous=m;const auto before_tick=m->tick;
        CHECK(v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_INVALID&&m==previous&&m->tick==before_tick&&v::inventory_integrity(stock));
    }
    CHECK(write_haul(haul_original));
    CHECK(v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_OK&&v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
    f=fopen(path,"rb");CHECK(f&&fread(haul_copy,1,size_t(haul_bytes),f)==size_t(haul_bytes)&&fgetc(f)==EOF&&fclose(f)==0&&memcmp(haul_original,haul_copy,size_t(haul_bytes))==0);
    free(haul_original);free(haul_copy);
    stock=v::logistics_inventory(m->logistics);actor=v::world_resolve_identity(m->world,actor_id);owner=v::world_resolve_identity(m->world,owner_id);
    bag=v::world_resolve_identity(m->world,id);warehouse=v::world_resolve_identity(m->world,warehouse_id);site=v::world_resolve_identity(m->world,site_id);
    CHECK(v::logistics_task(m->logistics,actor,&haul)&&haul.loaded==1&&!haul.delivered&&haul.carrier.endpoint.container==actor&&haul.carrier.endpoint.slot==1&&
        v::inventory_endpoint_quantity(stock,{actor,1},bar,&held)&&held==1);
    delivered=0;for(uint32_t t=0;t<4000&&!delivered;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,site,bar,&delivered));
    CHECK(delivered==1&&v::inventory_endpoint_quantity(stock,{actor,1},bar,&held)&&!held&&v::inventory_quantity(stock,warehouse,bar,&q)&&q+delivered==before_bar&&v::inventory_integrity(stock));
    // Replay the exact earlier state to exercise cancellation separately.
    CHECK(v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_OK);unlink(path);
    stock=v::logistics_inventory(m->logistics);actor=v::world_resolve_identity(m->world,actor_id);owner=v::world_resolve_identity(m->world,owner_id);
    bag=v::world_resolve_identity(m->world,id);warehouse=v::world_resolve_identity(m->world,warehouse_id);site=v::world_resolve_identity(m->world,site_id);
    // Stop preserves the physical load; no fake credit until at the site.
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&v::inventory_endpoint_quantity(stock,{actor,1},bar,&held)&&held==1&&
        v::inventory_quantity(stock,site,bar,&delivered)&&!delivered&&veinbash_test::reach_storage(*m,actor,site));
    CHECK(v::construction_deliver(m->construction,owner,actor,site,{bar,1})==v::CONSTRUCTION_OK&&
        v::inventory_endpoint_quantity(stock,{actor,1},bar,&held)&&!held&&v::inventory_quantity(stock,site,bar,&delivered)&&delivered==1);
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_HAUL,warehouse,site,{ore,1}}));
    held=0;for(uint32_t t=0;t<4000&&!held;++t)CHECK(v::match_tick(m)&&v::inventory_endpoint_quantity(stock,{actor,1},ore,&held));
    CHECK(held==1&&v::inventory_totals(stock,site,&total));
    const auto site_capacity=total.capacity;const v::InventoryCapacity filled_site{total.units,total.mass_kg};
    CHECK(e::ecs_set(m->world.ecs,site,m->world.inventory_capacity,&filled_site)==e::ECS_OK);
    for(uint32_t t=0;t<4000;++t){CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&haul));if(haul.phase==v::LOGISTICS_PAUSED)break;}
    CHECK(v::inventory_endpoint_quantity(stock,{actor,1},ore,&held)&&v::inventory_quantity(stock,site,ore,&delivered));
    fprintf(stderr,"Grid haul blocked phase=%u status=%u loaded=%llu held=%llu delivered=%llu actual=%llu\n",unsigned(haul.phase),unsigned(haul.status),(unsigned long long)haul.loaded,(unsigned long long)held,(unsigned long long)haul.delivered,(unsigned long long)delivered);
    CHECK(haul.phase==v::LOGISTICS_PAUSED&&haul.status==v::LOGISTICS_CAPACITY&&haul.loaded==1&&!haul.delivered&&held==1&&!delivered);
    CHECK(e::ecs_set(m->world.ecs,site,m->world.inventory_capacity,&site_capacity)==e::ECS_OK);
    v::OrderView queued{};
    CHECK(v::match_issue(m,owner,&actor,1,{v::ORDER_MOVE,{},{},{},-1.f,-2.f},true).accepted==1&&
        v::orders_view(m->orders,actor,&queued)&&queued.active&&queued.kind==v::ORDER_HAUL&&queued.pending==1&&
        v::match_retry_logistics(m,m->players[1].entity,actor)==v::LOGISTICS_OWNER);
    const auto retry_status=v::match_retry_logistics(m,owner,actor);
    fprintf(stderr,"Grid haul retry status=%u\n",unsigned(retry_status));
    CHECK(retry_status==v::LOGISTICS_OK&&v::orders_view(m->orders,actor,&queued)&&queued.active&&queued.kind==v::ORDER_HAUL&&queued.pending==1);
    delivered=0;for(uint32_t t=0;t<4000&&!delivered;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,site,ore,&delivered));
    CHECK(delivered==1&&v::inventory_quantity(stock,warehouse,ore,&q)&&q+delivered==before_ore&&
        v::inventory_endpoint_quantity(stock,{actor,1},ore,&held)&&!held&&v::inventory_grid_read(stock,owner,bag,rows,3,&n)&&!n&&
        veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::order(*m,actor,{v::ORDER_CONSTRUCT,{},site}));
    v::ConstructionTask construction{};bool saved_construction=false;
    for(uint32_t t=0;t<4000;++t){
        CHECK(v::match_tick(m)&&v::construction_task(m->construction,site,&construction));
        if(construction.phase==v::CONSTRUCTION_COMPLETE)break;
        if(!saved_construction&&construction.phase==v::CONSTRUCTION_WORKING&&construction.elapsed_ns>=m->economy.buildings[site_index]->construction_ns/2){
            v::LogisticsAccess work_point{},delivery_point{};
            const auto *worker_pose=static_cast<const veingine::scene::Transform *>(e::ecs_get_const(m->world.ecs,actor,m->world.scene.local));
            CHECK(worker_pose&&v::logistics_construction_access(m->logistics,owner,site,&work_point)&&v::logistics_building_access(m->logistics,owner,site,&delivery_point)&&
                hypot(worker_pose->translation.x-work_point.x,worker_pose->translation.z-work_point.z)<=work_point.range&&
                hypot(worker_pose->translation.x-delivery_point.x,worker_pose->translation.z-delivery_point.z)>delivery_point.range);
            saved_construction=true;const auto elapsed=construction.elapsed_ns;
            CHECK(v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
            f=fopen(path,"rb");CHECK(f&&fseek(f,0,SEEK_END)==0);const long count_bytes=ftell(f);CHECK(count_bytes>48&&fseek(f,0,SEEK_SET)==0);
            auto *prior=static_cast<uint8_t *>(malloc(size_t(count_bytes))),*copy=static_cast<uint8_t *>(malloc(size_t(count_bytes)));
            CHECK(prior&&copy&&fread(prior,1,size_t(count_bytes),f)==size_t(count_bytes)&&fclose(f)==0);
            CHECK(v::match_load_file(&m,path,fingerprint,save_budget,&content,raw,weather,*cfg)==v::MATCH_SAVE_OK&&v::match_save_file(*m,path,fingerprint,save_budget)==v::MATCH_SAVE_OK);
            f=fopen(path,"rb");CHECK(f&&fread(copy,1,size_t(count_bytes),f)==size_t(count_bytes)&&fgetc(f)==EOF&&fclose(f)==0&&memcmp(prior,copy,size_t(count_bytes))==0);
            free(prior);free(copy);unlink(path);
            stock=v::logistics_inventory(m->logistics);actor=v::world_resolve_identity(m->world,actor_id);owner=v::world_resolve_identity(m->world,owner_id);
            site=v::world_resolve_identity(m->world,site_id);
            CHECK(v::construction_task(m->construction,site,&construction)&&construction.phase==v::CONSTRUCTION_WORKING&&construction.elapsed_ns==elapsed&&construction.worker==actor&&
                v::inventory_quantity(stock,site,ore,&q)&&q==1&&v::inventory_quantity(stock,site,bar,&q)&&q==1);
        }
    }
    CHECK(saved_construction);
    CHECK(construction.phase==v::CONSTRUCTION_COMPLETE&&v::inventory_quantity(stock,site,ore,&q)&&!q&&
        v::inventory_quantity(stock,site,bar,&q)&&!q&&v::inventory_integrity(stock));
    puts("Actual grid carrier HQ->site timed Haul, V4 mid-cargo exact, Stop retains real material, manual site delivery and construction consumption PASS");
    v::match_destroy(m);a::asset_server_destroy(assets);
    v::content_destroy(&content);
    puts("Physical storage grid: actual authored bag, exact native stacks/grip, placement, rotation, mass, stale/foreign and conservation PASS");return 0;
}
