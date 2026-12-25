#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/match/match_save.hpp"
#include "simulation/armor.hpp"
#include "simulation/combat_detail.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "support/file_bytes.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;namespace a=veingine::assets;namespace e=veingine::ecs;namespace schema=veingine::schema;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical armor line %d: %s (%s)\n",__LINE__,#test,error);return 1;}}while(0)
namespace {
struct Body {float torso,arm,arm_joint,hand,hand_joint;};
constexpr schema::Property fields[]{
    {"torso","Torso",schema::PropertyType::f32,offsetof(Body,torso),0},
    {"arm","Arm",schema::PropertyType::f32,offsetof(Body,arm),0},
    {"arm_joint","Arm connection",schema::PropertyType::f32,offsetof(Body,arm_joint),0},
    {"hand","Hand",schema::PropertyType::f32,offsetof(Body,hand),0},
    {"hand_joint","Hand connection",schema::PropertyType::f32,offsetof(Body,hand_joint),0}};
constexpr schema::Schema body{"fixture.anatomy","Fixture anatomy",fields,nullptr,{sizeof(Body),alignof(Body),e::ECS_ARCHETYPE},5,false};
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*16 do costs[i]=1 end
return {version=3,prefabs={
 {id='guard',components={instance_item={},item_mass={unit_mass=.5},storage_footprint={width=1,height=2,max_stack=1},durability={current=10,maximum=10},armor_profile={key='outer_guard'}}},
 {id='coat',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=2,mass_kg=1},storage_grid={width=2,height=1},storage_footprint={width=1,height=2,max_stack=1},durability={current=1,maximum=1},armor_profile={key='inner_coat'}}},
 {id='worker',components={physical_inventory={},body_lift={max_kg=6},locomotion_profile={key='burden'},motion={speed=2,radius=.2},vision={sight=8},health={hp=100},
  ['fixture.anatomy']={torso=1,arm=1,arm_joint=1,hand=1,hand_joint=1}}},
 {id='raider',components={motion={speed=2,radius=.2},vision={sight=8},health={hp=100},attack={damage=16,reach=2.8,period_ns=100000000,impact_ns=100000000},attack_damage_profile={key='sever'}}},
 {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=20,rows=16,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-4.5,z=-4.5},{id='b',building='hall',x=4.5,z=4.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='torso',items={'coat'}},{id='arm_guard',items={'guard'}}}}},
 deposits={},recipes={},construction_plans={},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='worker',owner='alpha',x=-3,z=-4.5},{definition='worker',owner='alpha',x=-2,z=-3.5},
         {definition='raider',owner='beta',x=-.5,z=-4.5},{definition='raider',owner='beta',x=-2,z=-5.7}},
 appearances={},tick_hz=60,max_entities=128,max_components=80,max_archetypes=112,
 actor_limit=6,body_limit=12,corpse_loot_range=1.5,ground_item_reach=2,route_count=4,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=8,inventory_ground_stacks=1,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,initial_instances={{owner='alpha',resource='guard',count=1},{owner='alpha',resource='coat',count=2}},
 locomotion_budget_kib=64,locomotion_profiles={{id='burden',load_curve={{load=0,speed=1},{load=1,speed=.8}}}},
 anatomy_budget_kib=64,anatomies={{version=2,component='fixture.anatomy',parts={
  {field='torso',capacity=10,hit_weight=1,attack_weight=1},
  {field='arm',parent='torso',capacity=10,hit_weight=1000000,attack_weight=1,joint={field='arm_joint',capacity=10,slots={'arm_guard'}}},
  {field='hand',parent='arm',capacity=10,hit_weight=1,attack_weight=1,joint={field='hand_joint',capacity=10,slots={}}}}}},
 damage={types={{key='sever',vitality=.1,tissue=0,joint=1}},profiles={{key='sever',terms={{type='sever',share=1000000}}}}},
 armor={budget_kib=64,profiles={
  {key='outer_guard',component='fixture.anatomy',slot='arm_guard',anchor='arm',layer=0,
   regions={{field='arm',coverage=1},{field='torso',coverage=.25}},responses={{type='sever',attenuation=.125,wear=1}}},
  {key='inner_coat',component='fixture.anatomy',slot='torso',anchor='torso',layer=1,
   regions={{field='arm',coverage=1}},responses={{type='sever',attenuation=.5,wear=1}}}}}})
)LUA";
bool region(const v::World &w,e::EcsEntity actor,const char *field,v::AnatomyRegionRef *ref){
    v::ActorView av{};return v::world_body_view(w,actor,&av)&&v::anatomy_region_resolve(w,av.definition,body.key,field,ref);
}
}
int main(int argc,char **argv){
    char error[512]{};CHECK(argc==2);v::ContentLimits limits{128,1<<20,2<<20,65536,1000000};limits.physical_inventory_profile=true;limits.storage_grid_profile=true;
    const schema::Schema *extra[]{&body};limits.additional_schemas=extra;limits.additional_schema_count=1;
    v::Content c{};CHECK(v::content_load(&c,scenario,sizeof(scenario)-1,limits,error,sizeof(error)));
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    a::AssetHandle eh{},mh{},wh{};
    CHECK(veinbash_test::request_ready_asset(assets,et,"physical-armor-economy.lua",economy,sizeof(economy)-1,5000,&eh)&&
          veinbash_test::request_ready_asset(assets,mt,"physical-armor-match.lua",match_source,sizeof(match_source)-1,5000,&mh)&&
          veinbash_test::request_ready_asset(assets,wt,"environment.lua",nullptr,0,5000,&wh));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));
    CHECK(raw&&cfg&&weather&&cfg->armor.count==2);
    // Cold refusal: profile must reference the actual dependency of its own
    // slot rather than the covered region, an ancestor or an unrelated part.
    auto invalid=*cfg;v::ArmorProfileDef profiles[]{cfg->armor.profiles[0],cfg->armor.profiles[1]};invalid.armor.profiles=profiles;
    const auto outer_index=strcmp(profiles[0].key,"outer_guard")?1u:0u;
    strcpy(profiles[outer_index].anchor,"torso");
    CHECK(!v::match_create(&c,raw,weather,invalid,{},error,sizeof(error))&&strstr(error,"armor fitting"));
    strcpy(profiles[outer_index].anchor,"hand");
    CHECK(!v::match_create(&c,raw,weather,invalid,{},error,sizeof(error))&&strstr(error,"armor fitting"));
    const auto inner_index=1u-outer_index;profiles[outer_index]=cfg->armor.profiles[outer_index];strcpy(profiles[inner_index].anchor,"arm");
    CHECK(!v::match_create(&c,raw,weather,invalid,{},error,sizeof(error))&&strstr(error,"armor fitting"));
    // A real anatomical support/replacement role is independent of ordinary
    // armor. Reject an item authored as both even if slot and anchor agree.
    invalid=*cfg;
    auto layout=cfg->anatomy.layouts[0];CHECK(layout.count==3);
    v::AnatomyPartDef parts[]{layout.parts[0],layout.parts[1],layout.parts[2]};
    const v::AnatomySupportDef support{"arm_guard","guard",.5f};
    for(auto &part:parts)if(!strcmp(part.field,"arm")){part.supports=&support;part.support_count=1;part.locomotion_weight=1;}
    layout.parts=parts;invalid.anatomy.layouts=&layout;
    CHECK(!v::match_create(&c,raw,weather,invalid,{},error,sizeof(error))&&strstr(error,"armor fitting"));
    for(auto &part:parts)if(!strcmp(part.field,"arm")){part.supports=nullptr;part.support_count=0;part.replacements=&support;part.replacement_count=1;}
    CHECK(!v::match_create(&c,raw,weather,invalid,{},error,sizeof(error))&&strstr(error,"armor fitting"));
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto &w=m->world;auto *stock=v::logistics_inventory(m->logistics);
    const auto actor=m->initial_entities[0],receiver=m->initial_entities[1],attacker=m->initial_entities[2],second_attacker=m->initial_entities[3],owner=m->players[0].entity;
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(w.ecs,owner,w.player));CHECK(player);const auto hq=player->headquarters;
    CHECK(veinbash_test::reach_storage(*m,actor,hq));
    uint32_t guard_resource{},coat_resource{};CHECK(v::content_find_resource(c,"guard",&guard_resource)&&v::content_find_resource(c,"coat",&coat_resource));
    const v::InventoryEquipmentSlot *slots{};uint32_t slot_count{};CHECK(v::inventory_equipment_layout(stock,actor,&slots,&slot_count)&&slot_count==2);
    uint32_t guard_slot=UINT32_MAX,coat_slot=UINT32_MAX;
    for(uint32_t i=0;i<slot_count;++i){if(!strcmp(slots[i].id,"arm_guard"))guard_slot=i;else if(!strcmp(slots[i].id,"torso"))coat_slot=i;}
    CHECK(guard_slot!=UINT32_MAX&&coat_slot!=UINT32_MAX);
    v::ItemInstanceView kit[3]{};uint32_t count{};CHECK(v::inventory_read_instances(stock,owner,hq,kit,3,&count)&&count==3);
    e::EcsEntity guard{},coat{},spare{};for(const auto &item:kit){
        if(item.resource==guard_resource)guard=item.entity;
        else if(item.resource==coat_resource){if(!coat.generation)coat=item.entity;else spare=item.entity;}
    }
    const auto gid=v::world_identity(w,guard),cid=v::world_identity(w,coat),sid=v::world_identity(w,spare),aid=v::world_identity(w,actor);
    CHECK(gid&&cid&&sid&&aid&&v::match_equip_item_instance(m,owner,actor,gid,guard_slot)==v::INVENTORY_OK&&v::match_equip_item_instance(m,owner,actor,cid,coat_slot)==v::INVENTORY_OK);
    v::AnatomyRegionRef arm{},torso{};uint32_t type{};v::AnatomyImpactPlan plan{};double residual{};bool fatal{};v::ItemInstanceView view{};
    CHECK(region(w,actor,"arm",&arm)&&region(w,actor,"torso",&torso)&&v::damage_type_find(m->combat->damage,"sever",&type));
    // Both layers absorb exactly 3 units. The outer item still has condition
    // and covers a second region, but must not protect after its staged anchor
    // is lost, even within the same batch before physical publication.
    CHECK(v::anatomy_plan_begin(w,actor,&plan)&&v::armor_begin(m->combat->armor,actor)&&
          v::armor_hit_begin(m->combat->armor,arm,&plan)&&v::armor_transmit(m->combat->armor,type,16,&residual)&&residual==13&&v::armor_hit_end(m->combat->armor)&&
          v::anatomy_plan_injure(w,plan,arm,0,residual)&&v::armor_hit_begin(m->combat->armor,torso,&plan)&&
          v::armor_transmit(m->combat->armor,type,16,&residual)&&residual==16&&v::armor_hit_end(m->combat->armor)&&
          v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&v::armor_preflight(m->combat->armor));
    // Abort staged custody and condition together; no live wear or loss.
    v::armor_abort(m->combat->armor);CHECK(v::anatomy_plan_abort(w,plan)&&v::inventory_instance_view(stock,guard,&view)&&view.durability==10&&v::inventory_instance_view(stock,coat,&view)&&view.durability==1&&v::inventory_integrity(stock));
    // Two actual attacks in the same fixed interval. First loses the arm;
    // the second can only select the present torso. No phantom guard coverage.
    const auto hp=v::world_health(w,actor);CHECK(veinbash_test::order(*m,attacker,{v::ORDER_ATTACK,{},actor})&&
          veinbash_test::order(*m,second_attacker,{v::ORDER_ATTACK,{},actor}));
    for(uint32_t t=0;t<4000&&v::world_health(w,actor)==hp;++t)CHECK(v::match_tick(m));
    v::GroundItemView dropped{};v::AnatomyRegionState lost{};uint64_t revision{};
    v::CombatTask first_hit{},second_hit{};
    CHECK(v::combat_task(m->combat,attacker,&first_hit)&&v::combat_task(m->combat,second_attacker,&second_hit)&&
          first_hit.committed_hits==1&&second_hit.committed_hits==1&&fabs(double(hp-v::world_health(w,actor))-2.9)<1e-5&&v::world_alive(w,actor)&&v::anatomy_region_state(w,actor,arm,&lost)&&lost==v::ANATOMY_CUT_BOUNDARY&&
          v::inventory_ground_view(stock,guard,&dropped)&&dropped.item.entity==guard&&dropped.item.durability==8&&dropped.revision&&v::world_identity(w,guard)==gid&&
          v::inventory_instance_view(stock,coat,&view)&&view.container==actor&&view.durability==0&&view.slot==coat_slot&&
          v::inventory_read_revision(stock,owner,actor,&revision)&&revision>dropped.revision&&v::inventory_integrity(stock)&&veinbash_test::order(*m,attacker,{v::ORDER_STOP})&&veinbash_test::order(*m,second_attacker,{v::ORDER_STOP}));
    // Equip an undamaged independent coat after the actual limb loss on a
    // different owner-controlled body; no synthetic sleeve damage on equip.
    CHECK(veinbash_test::reach_storage(*m,receiver,hq)&&region(w,receiver,"arm",&arm)&&v::anatomy_plan_begin(w,receiver,&plan)&&
          v::anatomy_plan_injure(w,plan,arm,0,10)&&v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&v::anatomy_plan_commit(w,plan)&&
          v::match_equip_item_instance(m,owner,receiver,sid,coat_slot)==v::INVENTORY_OK&&v::inventory_instance_view(stock,spare,&view)&&view.container==receiver&&view.durability==1&&
          !v::inventory_slot_accepts(stock,receiver,guard_slot,guard_resource)&&v::inventory_integrity(stock));
    char first[]="/tmp/vein-physical-armor-first-XXXXXX",second[]="/tmp/vein-physical-armor-second-XXXXXX";
    const int fd=mkstemp(first),fd2=mkstemp(second);CHECK(fd>=0&&fd2>=0&&close(fd)==0&&close(fd2)==0);
    constexpr uint64_t fp=UINT64_C(0xa12405d1);const v::MatchSaveLimits budget{4<<20,4<<20,2048};v::MatchRuntime *loaded=nullptr;
    CHECK(v::match_save_file(*m,first,fp,budget)==v::MATCH_SAVE_OK&&v::match_load_file(&loaded,first,fp,budget,&c,raw,weather,*cfg)==v::MATCH_SAVE_OK&&loaded);
    auto &lw=loaded->world;auto *ls=v::logistics_inventory(loaded->logistics);const auto la=v::world_resolve_identity(lw,aid),lg=v::world_resolve_identity(lw,gid),lc=v::world_resolve_identity(lw,cid),li=v::world_resolve_identity(lw,sid);
    CHECK(region(lw,la,"arm",&arm)&&v::anatomy_region_state(lw,la,arm,&lost)&&lost==v::ANATOMY_CUT_BOUNDARY&&
          v::inventory_ground_view(ls,lg,&dropped)&&dropped.item.durability==8&&v::inventory_instance_view(ls,lc,&view)&&view.container==la&&view.durability==0&&
          v::inventory_instance_view(ls,li,&view)&&view.durability==1&&v::inventory_integrity(ls)&&v::match_save_file(*loaded,second,fp,budget)==v::MATCH_SAVE_OK&&veinbash_test::files_equal(first,second));
    v::match_destroy(loaded);v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);unlink(first);unlink(second);
    puts("Physical armor: exact authored fitting, staged detached coverage refusal, actual simultaneous residual 13+16, ground guard condition 8, broken worn coat, late equip and exact V4 PASS");return 0;
}
