#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/match/match_save.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "support/file_bytes.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;namespace a=veingine::assets;namespace e=veingine::ecs;namespace schema=veingine::schema;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical anatomy line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
struct Body {float torso,arm,arm_joint,hand,hand_joint,other,other_joint;};
constexpr schema::Property fields[]{
    {"torso","Torso",schema::PropertyType::f32,offsetof(Body,torso),0},
    {"arm","Arm",schema::PropertyType::f32,offsetof(Body,arm),0},
    {"arm_joint","Arm connection",schema::PropertyType::f32,offsetof(Body,arm_joint),0},
    {"hand","Hand",schema::PropertyType::f32,offsetof(Body,hand),0},
    {"hand_joint","Hand connection",schema::PropertyType::f32,offsetof(Body,hand_joint),0},
    {"other","Other hand",schema::PropertyType::f32,offsetof(Body,other),0},
    {"other_joint","Other connection",schema::PropertyType::f32,offsetof(Body,other_joint),0}};
constexpr schema::Schema body{"fixture.anatomy","Fixture anatomy",fields,nullptr,{sizeof(Body),alignof(Body),e::ECS_ARCHETYPE},7,false};
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*16 do costs[i]=1 end
return {version=3,prefabs={
 {id='ore',components={item_mass={unit_mass=.5},storage_footprint={width=2,height=1,max_stack=3,rotatable=true}}},
 {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=8,mass_kg=6},storage_grid={width=3,height=2},storage_footprint={width=2,height=2,max_stack=1},durability={current=81,maximum=100}}},
 {id='tool',components={instance_item={},item_mass={unit_mass=.5},storage_footprint={width=1,height=2,max_stack=1},durability={current=67,maximum=100}}},
 {id='coat',components={instance_item={},item_mass={unit_mass=.5},storage_footprint={width=1,height=2,max_stack=1},durability={current=93,maximum=100}}},
 {id='worker',components={physical_inventory={},body_lift={max_kg=6},motion={speed=2,radius=.2},vision={sight=8},health={hp=100},
  ['fixture.anatomy']={torso=1,arm=1,arm_joint=1,hand=1,hand_joint=1,other=1,other_joint=1}}},
 {id='raider',components={motion={speed=2,radius=.2},vision={sight=8},health={hp=100},attack={damage=12,reach=2.8,period_ns=100000000,impact_ns=100000000},attack_damage_profile={key='sever'}}},
 {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=20,rows=16,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-4.5,z=-4.5},{id='b',building='hall',x=4.5,z=4.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='cargo',items={'ore'},grip={units=2,mass_kg=1}},
  {id='tool',items={'tool'},work={{resource='tool',slots={'cargo'}}}},{id='other_tool',items={'tool'}},{id='torso',items={'coat'}},{id='wrist',items={'pack'}}}}},
 deposits={{id='mine',resource='ore',quantity=8,x=-3,z=-1,interact_range=1,work_ns=100000000}},recipes={},construction_plans={},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='worker',owner='alpha',x=-3,z=-4.5},{definition='worker',owner='alpha',x=-2,z=-4.5},
         {definition='raider',owner='beta',x=-.5,z=-1},{definition='worker',owner='alpha',x=-5.5,z=-1}},
 appearances={},tick_hz=60,max_entities=128,max_components=80,max_archetypes=112,
 actor_limit=6,body_limit=12,corpse_loot_range=1.5,ground_item_reach=2,route_count=4,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=8,inventory_ground_stacks=1,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,initial_instances={{owner='alpha',resource='pack',count=1},{owner='alpha',resource='tool',count=3},{owner='alpha',resource='coat',count=1}},
 anatomy_budget_kib=64,anatomies={{version=2,component='fixture.anatomy',parts={
  {field='torso',capacity=10,hit_weight=1,attack_weight=1},
  {field='arm',parent='torso',capacity=10,hit_weight=1000000,attack_weight=1,joint={field='arm_joint',capacity=10,slots={'wrist'}}},
  {field='hand',parent='arm',capacity=10,hit_weight=1,attack_weight=1,joint={field='hand_joint',capacity=10,slots={'tool'}}},
  {field='other',parent='torso',capacity=1,hit_weight=1,attack_weight=1,joint={field='other_joint',capacity=10,slots={'cargo','other_tool'}}}}}},
 damage={types={{key='sever',vitality=.1,tissue=0,joint=1}},profiles={{key='sever',terms={{type='sever',share=1000000}}}}}})
)LUA";
bool state(const v::World &w,e::EcsEntity actor,const char *field,v::AnatomyRegionState expected){
    v::ActorView av{};v::AnatomyRegionRef ref{};v::AnatomyRegionState now{};
    return v::world_body_view(w,actor,&av)&&v::anatomy_region_resolve(w,av.definition,body.key,field,&ref)&&
           v::anatomy_region_state(w,actor,ref,&now)&&now==expected;
}
bool plan_injury(v::World &w,e::EcsEntity actor,const v::AnatomyImpactPlan &plan,const char *field,double tissue,double joint){
    v::ActorView av{};v::AnatomyRegionRef ref{};
    return v::world_body_view(w,actor,&av)&&v::anatomy_region_resolve(w,av.definition,body.key,field,&ref)&&v::anatomy_plan_injure(w,plan,ref,tissue,joint);
}
uint64_t issued(const v::World &w){
    veingine::ecsdb::SnapshotEntity rows[128]{};uint32_t count{};uint64_t id{};
    return v::world_identity_collect(w,rows,128,&count,&id)?id:0;
}
bool saturate_archetypes(v::World &w,const e::EcsComponent (&tags)[7]){
    const auto max=e::ecs_config(w.ecs).max_archetypes;
    for(uint32_t mask=1;mask<(1u<<7)&&e::ecs_stats(w.ecs).archetypes<max;++mask){
        e::EcsComponent ids[7]{};uint32_t count=0;
        for(uint32_t i=0;i<7;++i)if(mask&(1u<<i))ids[count++]=tags[i];
        if(e::ecs_reserve(w.ecs,{ids,count},0)!=e::ECS_OK)return false;
    }
    return e::ecs_stats(w.ecs).archetypes==max;
}
bool fixture_tags(v::World &w,e::EcsComponent (&tags)[7]){
    for(auto &id:tags)if(e::ecs_register(w.ecs,{0,1,e::ECS_ARCHETYPE},&id)!=e::ECS_OK)return false;
    return true;
}
}
int main(int argc,char **argv){
    CHECK(argc==2);v::ContentLimits limits{128,1<<20,2<<20,65536,1000000};limits.physical_inventory_profile=true;limits.storage_grid_profile=true;
    const schema::Schema *extra[]{&body};limits.additional_schemas=extra;limits.additional_schema_count=1;
    v::Content c{};char error[512]{};CHECK(v::content_load(&c,scenario,sizeof(scenario)-1,limits,error,sizeof(error)));
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    a::AssetHandle eh{},mh{},wh{};
    CHECK(veinbash_test::request_ready_asset(assets,et,"physical-anatomy-economy.lua",economy,sizeof(economy)-1,5000,&eh)&&
          veinbash_test::request_ready_asset(assets,mt,"physical-anatomy-match.lua",match_source,sizeof(match_source)-1,5000,&mh)&&
          veinbash_test::request_ready_asset(assets,wt,"environment.lua",nullptr,0,5000,&wh));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(raw&&cfg&&weather&&cfg->anatomy.count==1);
    // Compare identical authored matches, one without regional anatomy and
    // one genuinely configured at match_create (no late-bind bypass).
    auto fixture=*cfg;fixture.anatomy={};
    auto *baseline=v::match_create(&c,raw,weather,fixture,{},error,sizeof(error));CHECK(baseline);
    const size_t cold_bytes=v::inventory_stats(v::logistics_inventory(baseline->logistics)).allocated_bytes;
    const auto cold_live=e::ecs_entity_count(baseline->world.ecs);const auto cold_ids=issued(baseline->world);
    const auto cold_tables=e::ecs_stats(baseline->world.ecs).archetypes;
    v::match_destroy(baseline);
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto &w=m->world;auto *stock=v::logistics_inventory(m->logistics);
    CHECK(e::ecs_entity_count(w.ecs)==cold_live&&issued(w)==cold_ids&&e::ecs_stats(w.ecs).archetypes>cold_tables&&
          v::inventory_stats(stock).allocated_bytes>cold_bytes);
    printf("Cold physical custody: %u exact new tables, %zu owner-thread release bytes, no entities or IDs\n",
           e::ecs_stats(w.ecs).archetypes-cold_tables,v::inventory_stats(stock).allocated_bytes-cold_bytes);
    // Cold refusal when the archetype bound is already exhausted.
    auto *blocked=v::match_create(&c,raw,weather,fixture,{},error,sizeof(error));CHECK(blocked);
    auto &bw=blocked->world;auto *bs=v::logistics_inventory(blocked->logistics);
    const auto blocked_live=e::ecs_entity_count(bw.ecs);const auto blocked_ids=issued(bw);
    const auto blocked_bytes=v::inventory_stats(bs).allocated_bytes;
    e::EcsComponent blocked_tags[7]{};
    CHECK(fixture_tags(bw,blocked_tags)&&saturate_archetypes(bw,blocked_tags)&&
          v::anatomy_configure(bw,cfg->anatomy,blocked->economy)&&!v::anatomy_bind_inventory(bw,bs,blocked->economy)&&
          e::ecs_entity_count(bw.ecs)==blocked_live&&issued(bw)==blocked_ids&&
          v::inventory_stats(bs).allocated_bytes==blocked_bytes&&v::inventory_integrity(bs));
    v::match_destroy(blocked);
    // Even when every byte of the configured ledger is committed to native
    // stock, binding refuses before admitting anatomical custody.
    auto tight=fixture;tight.inventory.max_bytes=cold_bytes;
    auto *tight_match=v::match_create(&c,raw,weather,tight,{},error,sizeof(error));CHECK(tight_match);
    auto &tw=tight_match->world;auto *ts=v::logistics_inventory(tight_match->logistics);
    const auto tight_ids=issued(tw);const auto tight_live=e::ecs_entity_count(tw.ecs);
    CHECK(v::inventory_stats(ts).allocated_bytes==cold_bytes&&
          v::anatomy_configure(tw,cfg->anatomy,tight_match->economy)&&
          !v::anatomy_bind_inventory(tw,ts,tight_match->economy)&&v::inventory_stats(ts).allocated_bytes==cold_bytes&&
          issued(tw)==tight_ids&&e::ecs_entity_count(tw.ecs)==tight_live&&v::inventory_integrity(ts));
    v::match_destroy(tight_match);
    // Product entry point also refuses the same authored anatomy profile
    // before initial custody if the cold workspace cannot fit.
    tight.anatomy=cfg->anatomy;
    CHECK(!v::match_create(&c,raw,weather,tight,{},error,sizeof(error)));
    const auto actor=m->initial_entities[0],receiver=m->initial_entities[1],attacker=m->initial_entities[2],collector=m->initial_entities[3],owner=m->players[0].entity;
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(w.ecs,owner,w.player));CHECK(player);const auto hq=player->headquarters;
    CHECK(veinbash_test::reach_storage(*m,actor,hq));
    uint32_t ore{},tool_resource{},pack_resource{},coat_resource{};
    CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"tool",&tool_resource)&&v::content_find_resource(c,"pack",&pack_resource)&&v::content_find_resource(c,"coat",&coat_resource));
    const v::InventoryEquipmentSlot *slots{};uint32_t slot_count{};
    CHECK(v::inventory_equipment_layout(stock,actor,&slots,&slot_count)&&slot_count==5);
    uint32_t grip=UINT32_MAX,tool_slot=UINT32_MAX,other_tool_slot=UINT32_MAX,coat_slot=UINT32_MAX,pack_slot=UINT32_MAX;
    for(uint32_t i=0;i<slot_count;++i){if(!strcmp(slots[i].id,"cargo"))grip=i;else if(!strcmp(slots[i].id,"tool"))tool_slot=i;else if(!strcmp(slots[i].id,"other_tool"))other_tool_slot=i;else if(!strcmp(slots[i].id,"torso"))coat_slot=i;else if(!strcmp(slots[i].id,"wrist"))pack_slot=i;}
    CHECK(grip!=UINT32_MAX&&tool_slot!=UINT32_MAX&&other_tool_slot!=UINT32_MAX&&coat_slot!=UINT32_MAX&&pack_slot!=UINT32_MAX);
    v::ItemInstanceView kit[5]{};uint32_t n{};CHECK(v::inventory_read_instances(stock,owner,hq,kit,5,&n)&&n==5);
    e::EcsEntity bag{},tool{},other_tool{},coat{},spare{};
    for(const auto &item:kit){
        const auto id=v::world_identity(w,item.entity);
        if(item.resource==pack_resource){bag=item.entity;CHECK(v::match_equip_item_instance(m,owner,actor,id,pack_slot)==v::INVENTORY_OK);}
        else if(item.resource==tool_resource){
            if(!tool.generation){tool=item.entity;CHECK(v::match_equip_item_instance(m,owner,actor,id,tool_slot)==v::INVENTORY_OK);}
            else if(!other_tool.generation){other_tool=item.entity;CHECK(v::match_equip_item_instance(m,owner,actor,id,other_tool_slot)==v::INVENTORY_OK);}
            else spare=item.entity;
        }
        else if(item.resource==coat_resource){coat=item.entity;CHECK(v::match_equip_item_instance(m,owner,actor,id,coat_slot)==v::INVENTORY_OK);}
    }
    const auto bag_id=v::world_identity(w,bag),tool_id=v::world_identity(w,tool),other_tool_id=v::world_identity(w,other_tool),coat_id=v::world_identity(w,coat);
    CHECK(bag_id&&tool_id&&other_tool_id&&coat_id&&v::inventory_tool_usable(stock,actor,tool_resource,false)&&v::anatomy_slot_functional(w,actor,tool_slot)&&v::anatomy_slot_functional(w,actor,grip));
    // Present but biologically disabled supporting hand is not an empty
    // usable grip. Passive item attachment remains independent of function.
    v::AnatomyImpactPlan plan{};bool fatal{};
    const auto mine=v::logistics_deposit_entity(m->logistics,0);
    uint64_t q{};
    auto gather=[&](){
        if(!veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}))return false;
        for(uint32_t t=0;t<4000;++t){
            if(!v::match_tick(m)||!v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q))return false;
            if(q)return veinbash_test::order(*m,actor,{v::ORDER_STOP});
        }
        return false;
    };
    CHECK(gather()&&q==1&&v::inventory_stats(stock).reserved_grip_ground==1&&
          v::anatomy_slot_detachable(w,actor,grip)&&v::anatomy_slot_detachable(w,actor,tool_slot)&&
          !v::anatomy_slot_detachable(w,actor,coat_slot));
    v::InventoryGridGesture g{};CHECK(v::inventory_read_revision(stock,owner,actor,&g.body_revision)&&v::inventory_read_revision(stock,owner,bag,&g.bag_revision)&&
          v::match_grid_stow(m,owner,actor,bag_id,grip,g,{ore,1},{0,0,false})==v::INVENTORY_OK&&
          v::inventory_stats(stock).reserved_grip_ground==0&&gather());
    v::InventoryGridEntryView grid[4]{};CHECK(v::inventory_grid_read(stock,owner,bag,grid,4,&n)&&n==1&&grid[0].amount.quantity==1);
    const auto stack_id=grid[0].identity;
    CHECK(v::inventory_read_revision(stock,owner,actor,&g.body_revision)&&v::inventory_read_revision(stock,owner,bag,&g.bag_revision)&&
          v::match_grid_stow(m,owner,actor,bag_id,grip,g,{ore,1},{0,0,false},stack_id)==v::INVENTORY_OK&&
          v::inventory_stats(stock).reserved_grip_ground==0&&gather()&&q==1);
    CHECK(v::inventory_read_revision(stock,owner,actor,&g.body_revision)&&v::inventory_read_revision(stock,owner,bag,&g.bag_revision)&&
          v::match_grid_take(m,owner,actor,bag_id,grip,g,stack_id,1)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&q==2&&
          v::inventory_stats(stock).reserved_grip_ground==1);
    // Inject an actual extra native tag into an unmounted item. Its
    // ground signature differs from the canonical cold resource composition.
    // Once every table is reserved, admitting this item must fail first;
    // previously admitted canonical ground custody still works.
    e::EcsComponent tags[7]{};
    CHECK(spare.generation&&fixture_tags(w,tags)&&e::ecs_add(w.ecs,spare,tags[0],nullptr)==e::ECS_OK&&
          e::ecs_reserve(w.ecs,{&w.network_identity,1},0)==e::ECS_OK&&saturate_archetypes(w,tags));
    const auto saturated_ids=issued(w);const auto saturated_live=e::ecs_entity_count(w.ecs);
    v::ItemInstanceView spare_view{};uint64_t hq_revision{},receiver_revision{},tmp{};
    CHECK(v::inventory_read_revision(stock,owner,hq,&hq_revision)&&v::inventory_read_revision(stock,owner,receiver,&receiver_revision)&&
          v::inventory_transfer_and_equip_instance(stock,owner,spare,receiver,tool_slot)==v::INVENTORY_LIMIT&&
          v::inventory_instance_view(stock,spare,&spare_view)&&spare_view.container==hq&&
          v::inventory_read_revision(stock,owner,hq,&tmp)&&tmp==hq_revision&&
          v::inventory_read_revision(stock,owner,receiver,&tmp)&&tmp==receiver_revision&&
          e::ecs_entity_count(w.ecs)==saturated_live&&issued(w)==saturated_ids&&
          e::ecs_remove(w.ecs,spare,tags[0])==e::ECS_OK&&v::inventory_integrity(stock));
    const auto *at=veinbash_test::position(w,actor);CHECK(at);const auto where=at->translation;uint64_t revision{};
    // Fill the native entity pool through the same authoritative publication
    // path used by ordinary spawns. Only the promised custody handle remains.
    auto *fillers=static_cast<e::EcsEntity *>(calloc(w.max_entities,sizeof(e::EcsEntity)));CHECK(fillers);
    uint32_t filler_count=0;
    auto saturate=[&](){
        while(v::world_identity_prepare(w,1)){
            if(filler_count>=w.max_entities||e::ecs_spawn(w.ecs,{&w.network_identity,1},fillers+filler_count)!=e::ECS_OK||
               !v::world_identity_publish(w,fillers+filler_count,1))return false;
            ++filler_count;
        }
        return e::ecs_available_entities(w.ecs)==1&&v::world_identity_reserved(w)==1;
    };
    auto clear_fillers=[&](){
        while(filler_count)if(e::ecs_despawn(w.ecs,fillers[--filler_count])!=e::ECS_OK)return false;
        return true;
    };
    CHECK(saturate());
    e::EcsEntity ground{};const auto before_drop=issued(w);
    // One reserved ground slot cannot be consumed by an ordinary partial
    // drop. The native source, revisions and portable ID remain unchanged.
    CHECK(v::inventory_read_revision(stock,owner,actor,&revision)&&
          v::match_drop_stack(m,owner,actor,{actor,grip},{ore,1},revision,where.x,where.z,nullptr,false)==v::INVENTORY_LIMIT&&
          v::match_drop_stack(m,owner,actor,{actor,grip},{ore,2},revision,where.x,where.z,nullptr,false)==v::INVENTORY_OK&&
          v::match_drop_stack(m,owner,actor,{actor,grip},{ore,1},revision,where.x,where.z,&ground)==v::INVENTORY_LIMIT&&
          !ground.generation&&issued(w)==before_drop&&v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&q==2);
    // A full drop converts the exact reservation into one actual ground
    // stack. Partial pickup cannot introduce a second custody obligation.
    CHECK(v::match_drop_stack(m,owner,actor,{actor,grip},{ore,2},revision,where.x,where.z,&ground)==v::INVENTORY_OK&&
          v::inventory_stats(stock).used_ground_stacks==1&&v::inventory_stats(stock).reserved_grip_ground==0&&e::ecs_available_entities(w.ecs)==0);
    v::ItemInstanceView view{};v::GroundItemView dropped{};v::GroundStackView held_ground{};
    CHECK(v::inventory_ground_stack_view(stock,ground,&held_ground)&&v::inventory_read_revision(stock,owner,actor,&revision)&&
          v::match_pickup_stack(m,owner,actor,v::world_identity(w,ground),{actor,grip},1,held_ground.revision,revision,false)==v::INVENTORY_LIMIT&&
          v::match_pickup_stack(m,owner,actor,v::world_identity(w,ground),{actor,grip},2,held_ground.revision,revision,false)==v::INVENTORY_OK&&
          v::match_pickup_stack(m,owner,actor,v::world_identity(w,ground),{actor,grip},1,held_ground.revision,revision)==v::INVENTORY_LIMIT&&
          v::inventory_ground_stack_view(stock,ground,&held_ground)&&held_ground.amount.quantity==2&&
          v::inventory_stats(stock).reserved_grip_ground==0);
    // Neither finite extraction nor a grid take may steal committed ground
    // capacity while creating a new detachable grip.
    uint64_t remaining{};CHECK(v::inventory_deposit_remaining(stock,mine,&remaining));
    CHECK(v::inventory_extract_to_endpoint(stock,owner,actor,mine,{actor,grip},1)==v::INVENTORY_LIMIT&&
          v::inventory_read_revision(stock,owner,actor,&g.body_revision)&&v::inventory_read_revision(stock,owner,bag,&g.bag_revision)&&
          v::match_grid_take(m,owner,actor,bag_id,grip,g,stack_id,1)==v::INVENTORY_LIMIT);
    uint64_t untouched{};CHECK(v::inventory_deposit_remaining(stock,mine,&untouched)&&untouched==remaining);
    // A full pickup reuses the freed ground slot for the exact grip.
    CHECK(v::match_pickup_stack(m,owner,actor,v::world_identity(w,ground),{actor,grip},2,held_ground.revision,revision)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&q==2&&v::inventory_stats(stock).used_ground_stacks==0&&
          v::inventory_stats(stock).reserved_grip_ground==1&&e::ecs_available_entities(w.ecs)==1&&v::inventory_integrity(stock)&&clear_fillers());
    uint64_t other{};
    // Full grip-to-grip custody reuses the source reservation, partial
    // splitting requires additional capacity. Neither duplicates quantity.
    CHECK(v::inventory_transfer_endpoint(stock,owner,{actor,grip},{receiver,grip},{ore,1})==v::INVENTORY_LIMIT&&
          v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&q==2&&
          v::inventory_endpoint_quantity(stock,{receiver,grip},ore,&other)&&!other&&
          v::inventory_transfer_endpoint(stock,owner,{actor,grip},{receiver,grip},{ore,2})==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&!q&&
          v::inventory_endpoint_quantity(stock,{receiver,grip},ore,&other)&&other==2&&
          v::inventory_stats(stock).reserved_grip_ground==1&&
          v::inventory_transfer_endpoint(stock,owner,{receiver,grip},{actor,grip},{ore,2})==v::INVENTORY_OK);
    CHECK(v::anatomy_plan_begin(w,receiver,&plan)&&plan_injury(w,receiver,plan,"other",1,0)&&
          v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&v::anatomy_plan_commit(w,plan)&&
          state(w,receiver,"other",v::ANATOMY_PRESENT)&&!v::anatomy_slot_functional(w,receiver,grip)&&v::inventory_slot_accepts(stock,receiver,grip,ore));
    CHECK(v::inventory_transfer_endpoint(stock,owner,{actor,grip},{receiver,grip},{ore,2})==v::INVENTORY_TOOL&&
          v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&q==2&&v::inventory_stats(stock).reserved_grip_ground==1&&v::inventory_integrity(stock));
    const auto watermark=issued(w);CHECK(watermark);
    char first[]="/tmp/vein-anatomy-before-XXXXXX",after[]="/tmp/vein-anatomy-after-XXXXXX";
    const int fd=mkstemp(first),fd2=mkstemp(after);CHECK(fd>=0&&fd2>=0&&close(fd)==0&&close(fd2)==0);
    constexpr uint64_t fingerprint=UINT64_C(0xa12405d0);const v::MatchSaveLimits budget{4<<20,4<<20,2048};
    const size_t ledger_bytes=v::inventory_stats(stock).allocated_bytes;
    CHECK(v::match_save_file(*m,first,fingerprint,budget)==v::MATCH_SAVE_OK&&v::anatomy_plan_begin(w,actor,&plan)&&
          plan_injury(w,actor,plan,"arm",0,10)&&plan_injury(w,actor,plan,"other",0,10)&&v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&
          !v::inventory_ground_view(stock,bag,&dropped)&&v::inventory_instance_view(stock,bag,&view)&&view.container==actor&&
          v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&q==2&&
          v::inventory_stats(stock).allocated_bytes==ledger_bytes&&e::ecs_stats(w.ecs).archetypes==e::ecs_config(w.ecs).max_archetypes);
    // If a structural lock temporarily prevents rollback, the pending
    // custody records must not be freed or forgotten.
    CHECK(e::ecs_lock_structure(w.ecs)&&!v::anatomy_plan_abort(w,plan));
    e::ecs_unlock_structure(w.ecs);CHECK(v::anatomy_plan_abort(w,plan));
    CHECK(v::inventory_integrity(stock)&&issued(w)==watermark&&v::inventory_stats(stock).allocated_bytes==ledger_bytes&&v::inventory_stats(stock).reserved_grip_ground==1&&
          v::inventory_read_revision(stock,owner,actor,&revision)&&v::match_save_file(*m,after,fingerprint,budget)==v::MATCH_SAVE_OK&&veinbash_test::files_equal(first,after));
    // Actual configured V4 load reconstructs regional components, physical
    // mounted grids and the occupied detachable grip reservation.
    const auto actor_id=v::world_identity(w,actor),receiver_id=v::world_identity(w,receiver),collector_id=v::world_identity(w,collector);
    v::MatchRuntime *loaded=nullptr;
    CHECK(v::match_load_file(&loaded,first,fingerprint,budget,&c,raw,weather,*cfg)==v::MATCH_SAVE_OK&&loaded);
    {
        auto &lw=loaded->world;auto *ls=v::logistics_inventory(loaded->logistics);
        const auto la=v::world_resolve_identity(lw,actor_id),lr=v::world_resolve_identity(lw,receiver_id),lb=v::world_resolve_identity(lw,bag_id);
        const auto lo=loaded->players[0].entity;uint64_t held{};
        CHECK(la.generation&&lr.generation&&lb.generation&&v::inventory_stats(ls).reserved_grip_ground==1&&
              v::inventory_endpoint_quantity(ls,{la,grip},ore,&held)&&held==2&&
              v::inventory_grid_read(ls,lo,lb,grid,4,&n)&&n==1&&grid[0].identity==stack_id&&
              state(lw,la,"arm",v::ANATOMY_PRESENT)&&state(lw,lr,"other",v::ANATOMY_PRESENT)&&
              !v::anatomy_slot_functional(lw,lr,grip)&&v::inventory_integrity(ls)&&
              v::match_save_file(*loaded,after,fingerprint,budget)==v::MATCH_SAVE_OK&&veinbash_test::files_equal(first,after));
    }
    v::match_destroy(loaded);loaded=nullptr;
    // Structural lock refusal cannot consume a portable identity or change
    // either body or physical stock. The prior successful staged abort
    // exercises rollback of all created ground storage, not just validation.
    CHECK(v::anatomy_plan_begin(w,actor,&plan)&&plan_injury(w,actor,plan,"arm",0,10)&&e::ecs_lock_structure(w.ecs)&&
          !v::anatomy_plan_preflight(w,plan,&fatal));
    e::ecs_unlock_structure(w.ecs);v::anatomy_plan_abort(w,plan);
    CHECK(issued(w)==watermark&&v::inventory_stats(stock).allocated_bytes==ledger_bytes&&v::inventory_integrity(stock)&&
          v::match_save_file(*m,after,fingerprint,budget)==v::MATCH_SAVE_OK&&veinbash_test::files_equal(first,after));
    // A real intervening durability revision invalidates the prepared
    // release, but the independent wear survives the rollback.
    CHECK(v::anatomy_plan_begin(w,actor,&plan)&&plan_injury(w,actor,plan,"arm",0,10)&&
          v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&v::inventory_damage_instance(stock,owner,coat,1)==v::INVENTORY_OK&&
          !v::anatomy_plan_commit(w,plan));
    v::anatomy_plan_abort(w,plan);
    CHECK(issued(w)==watermark&&v::inventory_stats(stock).allocated_bytes==ledger_bytes&&v::inventory_integrity(stock)&&
          state(w,actor,"arm",v::ANATOMY_PRESENT)&&v::inventory_instance_view(stock,coat,&view)&&view.durability==92&&
          v::inventory_instance_view(stock,bag,&view)&&view.container==actor);
    // Negative invariant injection: an intervening pose edit cannot publish
    // items at the obsolete terrain contact. Restore the original pose after
    // explicitly proving stale refusal and rollback.
    CHECK(v::anatomy_plan_begin(w,actor,&plan)&&plan_injury(w,actor,plan,"arm",0,10)&&v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal);
    const auto original_pose=*veinbash_test::position(w,actor);auto changed_pose=original_pose;changed_pose.translation.x+=.125f;
    CHECK(e::ecs_set(w.ecs,actor,w.scene.local,&changed_pose)==e::ECS_OK&&!v::anatomy_plan_commit(w,plan)&&
          v::anatomy_plan_abort(w,plan)&&e::ecs_set(w.ecs,actor,w.scene.local,&original_pose)==e::ECS_OK&&
          issued(w)==watermark&&v::inventory_stats(stock).allocated_bytes==ledger_bytes&&v::inventory_integrity(stock));
    // Vertical changes at the same planar contact also invalidate a staged
    // release, even though the terrain height itself has not changed.
    CHECK(v::anatomy_plan_begin(w,actor,&plan)&&plan_injury(w,actor,plan,"arm",0,10)&&v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal);
    changed_pose=original_pose;changed_pose.translation.y+=.125f;
    CHECK(e::ecs_set(w.ecs,actor,w.scene.local,&changed_pose)==e::ECS_OK&&!v::anatomy_plan_commit(w,plan)&&
          v::anatomy_plan_abort(w,plan)&&e::ecs_set(w.ecs,actor,w.scene.local,&original_pose)==e::ECS_OK&&
          issued(w)==watermark&&v::inventory_stats(stock).allocated_bytes==ledger_bytes&&v::inventory_integrity(stock));
    // A conflicting native plan cannot abort someone else's staged custody.
    const auto select_tool=[](void *slot,uint32_t candidate){return candidate==*static_cast<uint32_t *>(slot);};
    CHECK(v::inventory_stage_physical_release(stock,owner,actor,select_tool,&tool_slot)==v::INVENTORY_OK&&
          v::anatomy_plan_begin(w,receiver,&plan)&&plan_injury(w,receiver,plan,"other",0,10)&&!v::anatomy_plan_preflight(w,plan,&fatal)&&
          v::anatomy_plan_abort(w,plan)&&v::inventory_commit_physical_release(stock,owner,receiver)==v::INVENTORY_OWNER&&
          v::inventory_abort_physical_release(stock)&&v::inventory_stats(stock).allocated_bytes==ledger_bytes&&v::inventory_integrity(stock));
    // Real typed combat selects the authored arm. It stages both equipment
    // objects before publication, and does not detach torso-anchored coat.
    CHECK(veinbash_test::order(*m,attacker,{v::ORDER_ATTACK,{},actor}));
    const auto *victim_contact=veinbash_test::position(w,actor);CHECK(victim_contact);
    const auto contact=victim_contact->translation;uint32_t blocked_cell{};float bx{},bz{},surface{};
    CHECK(v::map_world_to_cell(w.map,contact.x,contact.z,&blocked_cell)&&v::map_cell_center(w.map,blocked_cell,&bx,&bz)&&
          v::map_sample(w.map,contact.x,contact.z,&surface));
    const auto cell_size=v::map_cell_size(w.map);
    // Ordinary terrain occupancy can change while a living body is at its
    // actual surface contact. It must not erase the future dropped objects.
    CHECK(v::map_block_footprint(w.map,bx,bz,cell_size,cell_size,true));
    float no_walk{};CHECK(!v::map_sample_walkable(w.map,contact.x,contact.z,&no_walk)&&
          v::inventory_read_revision(stock,owner,actor,&revision)&&
          v::match_drop_stack(m,owner,actor,{actor,grip},{ore,2},revision,contact.x,contact.z,nullptr,false)==v::INVENTORY_INVALID&&
          v::match_drop_item_instance(m,owner,actor,tool_id,tool_slot,revision,contact.x,contact.z)==v::INVENTORY_INVALID&&
          v::inventory_instance_view(stock,tool,&view)&&view.container==actor);
    // The existing melee contact policy treats impassable terrain as a
    // blocked segment. Test forced release on that surface independently,
    // without weakening attack LOS or pretending a blocked strike occurred.
    CHECK(v::anatomy_plan_begin(w,actor,&plan)&&plan_injury(w,actor,plan,"arm",0,10)&&
          plan_injury(w,actor,plan,"other",0,10)&&v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&
          v::anatomy_plan_abort(w,plan)&&v::inventory_integrity(stock)&&issued(w)==watermark&&
          v::map_block_footprint(w.map,bx,bz,cell_size,cell_size,false));
    const auto hp=v::world_health(w,actor);
    for(uint32_t t=0;t<4000&&v::world_health(w,actor)==hp;++t)CHECK(v::match_tick(m));
    CHECK(v::world_health(w,actor)<hp&&v::world_alive(w,actor)&&state(w,actor,"arm",v::ANATOMY_CUT_BOUNDARY)&&
          state(w,actor,"hand",v::ANATOMY_ANCESTOR_MISSING)&&v::inventory_ground_view(stock,bag,&dropped)&&dropped.item.durability==81&&dropped.mass_kg==1&&
          v::inventory_ground_view(stock,tool,&dropped)&&dropped.item.durability==67&&
          dropped.x==contact.x&&dropped.z==contact.z&&dropped.y==surface&&v::world_identity(w,bag)==bag_id&&v::world_identity(w,tool)==tool_id&&
          v::inventory_instance_view(stock,coat,&view)&&view.container==actor&&view.durability==92&&v::world_identity(w,coat)==coat_id&&
          v::inventory_endpoint_quantity(stock,{actor,grip},ore,&q)&&q==2&&!v::inventory_tool_usable(stock,actor,tool_resource,false)&&v::inventory_integrity(stock));
    CHECK(veinbash_test::order(*m,attacker,{v::ORDER_STOP}));
    CHECK(v::map_block_footprint(w.map,bx,bz,cell_size,cell_size,true)&&
          !v::map_sample_walkable(w.map,contact.x,contact.z,&no_walk)&&saturate());const auto release_issued=issued(w);
    CHECK(v::anatomy_plan_begin(w,actor,&plan)&&plan_injury(w,actor,plan,"other",0,10)&&v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&
          v::anatomy_plan_commit(w,plan)&&state(w,actor,"other",v::ANATOMY_CUT_BOUNDARY)&&
          e::ecs_available_entities(w.ecs)==0&&v::inventory_ground_view(stock,other_tool,&dropped)&&
          dropped.x==contact.x&&dropped.z==contact.z&&dropped.y==surface&&dropped.item.durability==67&&
          v::world_identity(w,other_tool)==other_tool_id&&v::inventory_integrity(stock)&&clear_fillers());
    free(fillers);
    // Lost grip is no longer a usable endpoint; actual commodity entity
    // remains at the actor's terrain contact and retains exact quantity.
    e::EcsQuery query{};e::EcsBatch batch{};e::EcsStatus status{};const auto component=v::inventory_ground_component(stock);
    CHECK(e::ecs_query_begin(w.ecs,{&component,1},{},&query)==e::ECS_OK);
    uint32_t commodities=0;uint64_t ground_id=0;
    while((status=e::ecs_query_next(&query,&batch))==e::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
        if(v::inventory_ground_stack_view(stock,batch.entities[i],&held_ground)){++commodities;ground_id=v::world_identity(w,batch.entities[i]);CHECK(held_ground.amount.resource==ore&&held_ground.amount.quantity==2);}
    }
    CHECK(status==e::ECS_END&&commodities==1&&ground_id&&issued(w)==release_issued+1&&v::inventory_stats(stock).reserved_grip_ground==0&&v::inventory_stats(stock).used_ground_stacks==1&&v::inventory_integrity(stock)&&
          held_ground.x==contact.x&&held_ground.z==contact.z&&held_ground.y==surface);
    // An undamaged collector approaches the neighboring traversable cell.
    // The occupied surface is visible, in reach, and still owns the original
    // real objects; voluntary pickup must refuse until occupancy clears.
    const float approach_x=bx-cell_size,approach_z=bz;
    CHECK(v::map_sample_walkable(w.map,approach_x,approach_z,&no_walk)&&
          veinbash_test::order(*m,collector,{v::ORDER_MOVE,{},{},{},approach_x,approach_z}));
    for(uint32_t t=0;t<4000&&!v::match_can_change_equipment(*m,owner,collector);++t)CHECK(v::match_tick(m));
    CHECK(v::match_ground_observable(*m,owner,collector,held_ground.x,held_ground.y,held_ground.z)&&
          v::inventory_read_revision(stock,owner,collector,&revision)&&v::inventory_ground_view(stock,bag,&dropped));
    const auto ore_revision=held_ground.revision,bag_revision=dropped.revision;
    CHECK(v::match_pickup_stack(m,owner,collector,ground_id,{collector,grip},2,ore_revision,revision,false)==v::INVENTORY_INVALID&&
          v::match_pickup_stack(m,owner,collector,ground_id,{collector,grip},2,ore_revision,revision)==v::INVENTORY_INVALID&&
          v::match_pickup_item_instance(m,owner,collector,bag_id,pack_slot,bag_revision,revision)==v::INVENTORY_INVALID&&
          v::inventory_ground_stack_view(stock,v::world_resolve_identity(w,ground_id),&held_ground)&&held_ground.revision==ore_revision&&
          v::inventory_ground_view(stock,bag,&dropped)&&dropped.revision==bag_revision&&
          v::inventory_read_revision(stock,owner,collector,&other)&&other==revision&&v::inventory_integrity(stock));
    CHECK(v::map_block_footprint(w.map,bx,bz,cell_size,cell_size,false)&&
          v::map_sample_walkable(w.map,contact.x,contact.z,&no_walk)&&no_walk==surface&&
          v::match_pickup_stack(m,owner,collector,ground_id,{collector,grip},2,ore_revision,revision,false)==v::INVENTORY_OK&&
          v::match_pickup_stack(m,owner,collector,ground_id,{collector,grip},2,ore_revision,revision)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{collector,grip},ore,&q)&&q==2&&
          !v::world_resolve_identity(w,ground_id).generation&&v::inventory_integrity(stock));
    // Another actual owner-controlled body can pick up the loaded pack. Its
    // internal grid stack survives release with the exact id and placement.
    const auto *ground_pose=veinbash_test::position(w,bag);CHECK(ground_pose);const auto location=ground_pose->translation;
    CHECK(veinbash_test::order(*m,receiver,{v::ORDER_MOVE,{},{},{},location.x+.8f,location.z}));
    for(uint32_t t=0;t<4000&&!v::match_can_change_equipment(*m,owner,receiver);++t)CHECK(v::match_tick(m));
    CHECK(v::inventory_ground_view(stock,bag,&dropped)&&v::inventory_read_revision(stock,owner,receiver,&revision)&&
          v::match_pickup_item_instance(m,owner,receiver,bag_id,pack_slot,dropped.revision,revision)==v::INVENTORY_OK&&
          v::inventory_grid_read(stock,owner,bag,grid,4,&n)&&n==1&&grid[0].identity==stack_id&&grid[0].amount.quantity==1&&v::inventory_integrity(stock));
    const auto empty_bytes=v::inventory_stats(stock).allocated_bytes,empty_issued=issued(w);
    CHECK(v::anatomy_plan_begin(w,receiver,&plan)&&plan_injury(w,receiver,plan,"other",0,10)&&
          v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&v::inventory_stats(stock).allocated_bytes==empty_bytes&&
          v::anatomy_plan_commit(w,plan)&&state(w,receiver,"other",v::ANATOMY_CUT_BOUNDARY)&&issued(w)==empty_issued&&v::inventory_integrity(stock));
    // Actual configured V4 post-injury roundtrip: amputated regions, original
    // dropped tools, independent coat, loaded bag in receiver, real held ore
    // in collector with a freshly derived custody reservation.
    CHECK(v::match_save_file(*m,first,fingerprint,budget)==v::MATCH_SAVE_OK&&
          v::match_load_file(&loaded,first,fingerprint,budget,&c,raw,weather,*cfg)==v::MATCH_SAVE_OK&&loaded);
    {
        auto &lw=loaded->world;auto *ls=v::logistics_inventory(loaded->logistics);const auto lo=loaded->players[0].entity;
        const auto la=v::world_resolve_identity(lw,actor_id),lr=v::world_resolve_identity(lw,receiver_id),
                   lc=v::world_resolve_identity(lw,collector_id),lb=v::world_resolve_identity(lw,bag_id),
                   lt=v::world_resolve_identity(lw,tool_id),lot=v::world_resolve_identity(lw,other_tool_id),lcoat=v::world_resolve_identity(lw,coat_id);
        uint64_t held{};
        CHECK(state(lw,la,"arm",v::ANATOMY_CUT_BOUNDARY)&&state(lw,la,"hand",v::ANATOMY_ANCESTOR_MISSING)&&
              state(lw,la,"other",v::ANATOMY_CUT_BOUNDARY)&&state(lw,lr,"other",v::ANATOMY_CUT_BOUNDARY)&&
              v::inventory_instance_view(ls,lcoat,&view)&&view.container==la&&view.durability==92&&
              v::inventory_ground_view(ls,lt,&dropped)&&dropped.item.durability==67&&
              v::inventory_ground_view(ls,lot,&dropped)&&dropped.item.durability==67&&
              v::inventory_instance_view(ls,lb,&view)&&view.container==lr&&
              v::inventory_grid_read(ls,lo,lb,grid,4,&n)&&n==1&&grid[0].identity==stack_id&&grid[0].amount.quantity==1&&
              v::inventory_endpoint_quantity(ls,{lc,grip},ore,&held)&&held==2&&v::inventory_stats(ls).reserved_grip_ground==1&&
              v::inventory_integrity(ls)&&v::match_save_file(*loaded,after,fingerprint,budget)==v::MATCH_SAVE_OK&&veinbash_test::files_equal(first,after));
        const auto loaded_issued=issued(lw);
        CHECK(v::anatomy_plan_begin(lw,lc,&plan)&&plan_injury(lw,lc,plan,"other",0,10)&&
              v::anatomy_plan_preflight(lw,plan,&fatal)&&!fatal&&v::anatomy_plan_commit(lw,plan)&&
              state(lw,lc,"other",v::ANATOMY_CUT_BOUNDARY)&&issued(lw)==loaded_issued+1&&
              v::inventory_stats(ls).reserved_grip_ground==0&&v::inventory_stats(ls).used_ground_stacks==1&&v::inventory_integrity(ls));
    }
    v::match_destroy(loaded);
    unlink(first);unlink(after);v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Native physical support loss: capacity and private rollback byte-exact, real typed combat multi-item release, real dropped grip on obstructed surface, intact torso and configured V4 roundtrip PASS (local anatomy, armor/network gated)");return 0;
}
