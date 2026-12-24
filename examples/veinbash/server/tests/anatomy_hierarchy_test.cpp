#include "assets.hpp"
#include "../../tests/support/combat_fixture.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Hierarchy line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char schema_key[]="jointed.human";
bool reference(const v::World &w,e::EcsEntity actor,const char *field,v::AnatomyRegionRef *out){
    v::ActorView av{};return v::world_body_view(w,actor,&av)&&v::anatomy_region_resolve(w,av.definition,schema_key,field,out);
}
bool state(const v::World &w,e::EcsEntity actor,const char *field,v::AnatomyRegionState expected){
    v::AnatomyRegionRef ref{};v::AnatomyRegionState actual{};
    return reference(w,actor,field,&ref)&&v::anatomy_region_state(w,actor,ref,&actual)&&actual==expected;
}
float value(const v::World &w,e::EcsEntity actor,const char *field){return veinbash_test::region_condition(w,actor,field,schema_key);}
bool injure(v::World &w,e::EcsEntity actor,const char *field,double tissue,double joint){
    v::AnatomyImpactPlan plan{};v::AnatomyRegionRef ref{};bool fatal{};
    const bool ok=reference(w,actor,field,&ref)&&v::anatomy_plan_begin(w,actor,&plan)&&plan.owner&&
        v::anatomy_plan_injure(w,plan,ref,tissue,joint)&&v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&v::anatomy_plan_commit(w,plan);
    if(!ok)v::anatomy_plan_abort(w,plan);
    return ok;
}
bool same(v::AnatomyRegionRef a,v::AnatomyRegionRef b){return a.owner==b.owner&&a.layout==b.layout&&a.part==b.part;}
bool wire(const v::World &w,e::EcsEntity actor,uint8_t *bytes,size_t size){
    const auto *binding=veingine::ecsdb::database_find(w.prefab_database,schema_key);
    const auto *payload=binding?e::ecs_get_const(w.ecs,actor,binding->component):nullptr;
    return payload&&veingine::schema::schema_wire_encode(*binding->schema,payload,bytes,size);
}
}
int main(int argc,char **argv){
    CHECK(argc==3||argc==4);
    s::Options opts{};opts.root=argv[1];opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";
    const char *selected[]{argc==4?argv[3]:"jointed_anatomy"};opts.mods=selected;opts.mod_count=1;
    volatile sig_atomic_t stop{};s::MatchSession session{};
    CHECK(s::session_open(&session,opts,&stop));
    auto &m=*session.match;auto &w=m.world;auto *stock=v::logistics_inventory(m.logistics);
    const auto first=veinbash_test::subject(m,"roadwarden",0),second=veinbash_test::subject(m,"salvager",0),wolf=veinbash_test::subject(m,"ash_wolf",1);
    CHECK(first.generation&&second.generation&&wolf.generation&&w.anatomy);
    const auto owner=v::world_owner(w,first);uint32_t pickaxe{},slot{},item{};uint64_t carried{},reserved{};
    CHECK(v::content_find_resource(*w.content,"pickaxe",&pickaxe)&&v::inventory_choose_slot(stock,first,pickaxe,&slot)&&
          v::inventory_slot_resource(stock,first,slot,&item)&&item==pickaxe);
    const float hp=v::world_health(w,first);
    CHECK(injure(w,first,"right_hand",100,0)&&value(w,first,"right_hand")==0&&value(w,first,"right_hand_joint")==1&&
          state(w,first,"right_hand",v::ANATOMY_PRESENT)&&v::inventory_slot_accepts(stock,first,slot,pickaxe)&&
          v::anatomy_attack_scale(w,first)<1&&v::world_health(w,first)==hp);
    // Preflight must reject an invalid owner before publishing any joint
    // change or releasing the real existing tool. Negative invariant only.
    v::AnatomyImpactPlan plan{};v::AnatomyRegionRef hand{};bool fatal{};
    CHECK(reference(w,first,"right_hand",&hand)&&v::anatomy_plan_begin(w,first,&plan)&&
          v::anatomy_plan_injure(w,plan,hand,0,10));
    const v::Owner absent{},restored_owner{owner};
    CHECK(e::ecs_set(w.ecs,first,w.owner,&absent)==e::ECS_OK&&
          !v::anatomy_plan_preflight(w,plan,&fatal)&&value(w,first,"right_hand_joint")==1&&
          v::inventory_slot_resource(stock,first,slot,&item)&&item==pickaxe&&
          e::ecs_set(w.ecs,first,w.owner,&restored_owner)==e::ECS_OK);
    v::anatomy_plan_abort(w,plan);
    CHECK(!v::anatomy_plan_commit(w,plan)&&injure(w,first,"right_hand",0,10)&&
          state(w,first,"right_hand",v::ANATOMY_CUT_BOUNDARY)&&state(w,first,"right_forearm",v::ANATOMY_PRESENT)&&
          state(w,first,"right_upper_arm",v::ANATOMY_PRESENT)&&
          v::inventory_slot_resource(stock,first,slot,&item)&&item==v::inventory_no_item&&
          v::inventory_quantity(stock,first,pickaxe,&carried)&&carried==1&&
          v::inventory_equipped_quantity(stock,first,pickaxe,&reserved)&&!reserved);
    CHECK(injure(w,first,"left_foot",0,10)&&state(w,first,"left_foot",v::ANATOMY_CUT_BOUNDARY)&&state(w,first,"left_shin",v::ANATOMY_PRESENT)&&
          state(w,first,"left_thigh",v::ANATOMY_PRESENT));
    CHECK(injure(w,first,"right_upper_arm",0,10)&&state(w,first,"right_upper_arm",v::ANATOMY_CUT_BOUNDARY)&&
          state(w,first,"right_forearm",v::ANATOMY_ANCESTOR_MISSING)&&state(w,first,"right_hand",v::ANATOMY_ANCESTOR_MISSING)&&
          value(w,first,"right_forearm_joint")==1&&value(w,first,"right_forearm")==1&&
          !v::inventory_slot_accepts(stock,first,slot,pickaxe));
    CHECK(injure(w,first,"left_thigh",0,10)&&state(w,first,"left_thigh",v::ANATOMY_CUT_BOUNDARY)&&
          state(w,first,"left_shin",v::ANATOMY_ANCESTOR_MISSING)&&state(w,first,"left_foot",v::ANATOMY_ANCESTOR_MISSING)&&
          value(w,first,"left_shin_joint")==1&&state(w,first,"right_foot",v::ANATOMY_PRESENT)&&v::world_health(w,first)==hp);
    // Loss of an ancestor propagates to the actual held-slot dependency even
    // if the hand joint is untouched and the hand's tissue remains healthy.
    uint32_t axe{},second_slot{};
    CHECK(v::content_find_resource(*w.content,"axe",&axe)&&v::inventory_choose_slot(stock,second,axe,&second_slot)&&
          v::inventory_slot_resource(stock,second,second_slot,&item)&&item==axe&&injure(w,second,"right_upper_arm",0,10)&&
          state(w,second,"right_hand",v::ANATOMY_ANCESTOR_MISSING)&&value(w,second,"right_hand_joint")==1&&
          v::inventory_slot_resource(stock,second,second_slot,&item)&&item==v::inventory_no_item&&
          v::inventory_quantity(stock,second,axe,&carried)&&carried==1&&v::inventory_integrity(stock));
    // Neck cut is fatal because its attached head becomes absent. Stage it
    // but do not publish death outside the sole combat Health writer.
    const char *absent_fields[]{"neck","head","right_upper_arm","right_forearm","right_hand","left_thigh","left_shin","left_foot"};
    v::AnatomyRegionRef absent_refs[sizeof(absent_fields)/sizeof(*absent_fields)]{};
    for(uint32_t i=0;i<sizeof(absent_refs)/sizeof(*absent_refs);++i)CHECK(reference(w,first,absent_fields[i],absent_refs+i));
    CHECK(v::anatomy_plan_begin(w,first,&plan)&&v::anatomy_plan_injure(w,plan,absent_refs[0],0,10));
    const auto attacker_id=v::world_identity(w,wolf),target_id=v::world_identity(w,first);
    for(uint64_t t=1;t<=512;++t){
        v::AnatomyRegionRef chosen{};CHECK(v::anatomy_plan_select(w,plan,attacker_id,target_id,t,&chosen)&&chosen.owner);
        for(const auto ref:absent_refs)CHECK(!same(chosen,ref));
    }
    CHECK(!v::anatomy_plan_injure(w,plan,absent_refs[1],1,1)&&v::anatomy_plan_preflight(w,plan,&fatal)&&fatal);
    v::anatomy_plan_abort(w,plan);
    CHECK(state(w,first,"head",v::ANATOMY_PRESENT)&&v::world_health(w,first)==hp);
    // Actual wolf hit: authored tiny head tissue capacity is fatal even if
    // full vitality would survive the ordinary scalar damage. Joint remains
    // connected; this is critical tissue damage, not a fictional decapitation.
    const float vitality=v::world_health(w,second);const auto *attack=v::world_attack(w,wolf);
    CHECK(attack&&vitality>attack->damage&&veinbash_test::scout(m,second,wolf)&&
          veinbash_test::order(m,wolf,{v::ORDER_ATTACK,{},second}));
    for(uint64_t t=0;t<90000000000ULL/m.step_ns&&!v::world_corpse(w,second);++t)CHECK(v::match_tick(&m));
    CHECK(v::world_corpse(w,second)&&!v::world_alive(w,second)&&v::world_health(w,second)==0&&
          value(w,second,"head")==0&&value(w,second,"head_joint")==1&&state(w,second,"head",v::ANATOMY_PRESENT)&&
          v::anatomy_entity_valid(w,first)&&v::anatomy_entity_valid(w,second));
    uint8_t before[2][29*sizeof(float)]{}; // fixture schema has 15 tissues + 14 joints
    CHECK(wire(w,first,before[0],sizeof(before[0]))&&wire(w,second,before[1],sizeof(before[1])));
    const uint64_t ids[]{v::world_identity(w,first),v::world_identity(w,second)},tick=m.tick,fingerprint=session.authority_fingerprint;
    opts.save_on_stop=argv[2];CHECK(s::session_save(session,opts)==v::MATCH_SAVE_OK);s::session_close(&session);
    opts.save_on_stop=nullptr;opts.load_save=argv[2];
    CHECK(s::session_open(&session,opts,&stop)&&session.match->tick==tick&&session.authority_fingerprint==fingerprint);
    auto &loaded=session.match->world;stock=v::logistics_inventory(session.match->logistics);
    const auto a=v::world_resolve_identity(loaded,ids[0]),b=v::world_resolve_identity(loaded,ids[1]);uint8_t after[sizeof(before[0])]{};
    CHECK(a.generation&&b.generation&&wire(loaded,a,after,sizeof(after))&&!memcmp(before[0],after,sizeof(after))&&
          wire(loaded,b,after,sizeof(after))&&!memcmp(before[1],after,sizeof(after))&&
          state(loaded,a,"right_hand",v::ANATOMY_ANCESTOR_MISSING)&&state(loaded,a,"left_thigh",v::ANATOMY_CUT_BOUNDARY)&&
          v::world_corpse(loaded,b)&&v::inventory_integrity(stock));
    s::session_close(&session);
    puts("Hierarchy: independent tissue/joint, hand vs arm, foot vs thigh, descendant slot release, no phantom hit, atomic failed preflight, fatal real combat lifecycle, exact portable save PASS");
}
