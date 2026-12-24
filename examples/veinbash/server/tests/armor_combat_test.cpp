#include "assets.hpp"
#include "transport.hpp"
#include "../../tests/support/combat_fixture.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/armor.hpp"
#include "simulation/combat_detail.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <math.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Armor combat line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char component[]="jointed.human";
float field(const v::World &w,e::EcsEntity actor,const char *name){return veinbash_test::region_condition(w,actor,name,component);}
bool region(const v::World &w,e::EcsEntity actor,v::AnatomyRegionRef *out){
    v::ActorView av{};return v::world_body_view(w,actor,&av)&&v::anatomy_region_resolve(w,av.definition,component,"right_hand",out);
}
bool state(const v::World &w,e::EcsEntity actor,v::AnatomyRegionState expected){
    v::AnatomyRegionRef ref{};v::AnatomyRegionState actual{};return region(w,actor,&ref)&&v::anatomy_region_state(w,actor,ref,&actual)&&actual==expected;
}
struct Gear {uint32_t slot;uint64_t id;v::ItemInstanceView before;};
bool gear(v::MatchRuntime &m,e::EcsEntity actor,const char *slot,Gear *out){
    auto *stock=v::logistics_inventory(m.logistics);const v::InventoryEquipmentSlot *slots{};uint32_t n{};
    if(!v::inventory_equipment_layout(stock,actor,&slots,&n))return false;
    for(uint32_t i=0;i<n;++i)if(!strcmp(slots[i].id,slot)){e::EcsEntity item{};v::ItemInstanceView view{};
        if(!v::inventory_slot_instance(stock,actor,i,&item)||!v::inventory_instance_view(stock,item,&view))return false;
        *out={i,v::world_identity(m.world,item),view};return out->id&&view.slot==i;}
    return false;
}
bool verify(v::MatchRuntime &m,e::EcsEntity actor,const Gear &g,uint32_t wear,uint32_t slot){
    auto *stock=v::logistics_inventory(m.logistics);v::ItemInstanceView now{};
    return v::inventory_instance_view(stock,v::world_resolve_identity(m.world,g.id),&now)&&now.container==actor&&
        now.resource==g.before.resource&&now.maximum==g.before.maximum&&now.durability==wear&&now.slot==slot;
}
bool order(v::MatchRuntime &m,e::EcsEntity a,e::EcsEntity target){return veinbash_test::order(m,a,{v::ORDER_ATTACK,{},target});}
bool stop(v::MatchRuntime &m,e::EcsEntity a){return veinbash_test::order(m,a,{v::ORDER_STOP});}
bool first_hit(v::MatchRuntime &m,e::EcsEntity target,float hp){
    for(uint64_t t=0;t<90000000000ULL/m.step_ns;++t){if(!v::match_tick(&m)||!v::world_alive(m.world,target))return false;if(v::world_health(m.world,target)<hp)return true;}
    return false;
}
}
int main(int argc,char **argv){
    CHECK(argc==3);s::Options opts{};opts.root=argv[1];opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";
    const char *selected[]{"armor_anatomy"};opts.mods=selected;opts.mod_count=1;volatile sig_atomic_t stop_flag{};s::MatchSession session{};
    CHECK(s::session_open(&session,opts,&stop_flag));
    const char *seat[]{session.match->players[0].id};uint16_t refused_port=123;
    CHECK(!s::transport_open(session.match,{0,seat,1,session.authority_fingerprint},&refused_port)&&refused_port==123);
    auto &m=*session.match;auto &w=m.world;auto *stock=v::logistics_inventory(m.logistics);
    CHECK(m.initial_count==5&&m.combat->armor);
    const auto first=m.initial_entities[0],wolf1=m.initial_entities[1],wolf2=m.initial_entities[2],second=m.initial_entities[3],blunt=m.initial_entities[4];
    const auto owner=v::world_owner(w,first);CHECK(owner==m.players[0].entity&&v::world_owner(w,second)==owner);
    Gear outer{},inner{},other_outer{},other_inner{};
    CHECK(gear(m,first,"torso",&outer)&&gear(m,first,"inner_torso",&inner)&&gear(m,second,"torso",&other_outer)&&gear(m,second,"inner_torso",&other_inner)&&
          outer.before.durability==2&&inner.before.durability==3&&outer.id!=inner.id);
    // Stage real absorbed wear, invalidate exact owner before preflight,
    // verify there is no live item mutation or biological mutation.
    v::AnatomyRegionRef ref{};uint32_t type{};double residual{};
    CHECK(region(w,first,&ref)&&v::damage_type_find(m.combat->damage,"sever",&type)&&v::armor_begin(m.combat->armor,first)&&
          v::armor_hit_begin(m.combat->armor,ref)&&v::armor_transmit(m.combat->armor,type,8,&residual)&&residual==3&&v::armor_hit_end(m.combat->armor));
    const v::Owner foreign{m.players[1].entity},right{owner};
    CHECK(e::ecs_set(w.ecs,first,w.owner,&foreign)==e::ECS_OK&&!v::armor_preflight(m.combat->armor)&&
          e::ecs_set(w.ecs,first,w.owner,&right)==e::ECS_OK);
    v::armor_abort(m.combat->armor);
    CHECK(verify(m,first,outer,2,outer.slot)&&verify(m,first,inner,3,inner.slot)&&field(w,first,"right_hand_joint")==1);
    // Two actual eligible wolves in the same fixed interval. First absorbs
    // five units across both layers; second observes both staged breaks.
    const float hp=v::world_health(w,first);
    CHECK(order(m,wolf1,first)&&order(m,wolf2,first)&&first_hit(m,first,hp));
    v::CombatTask a{},b{};
    CHECK(v::combat_task(m.combat,wolf1,&a)&&v::combat_task(m.combat,wolf2,&b)&&a.committed_hits==1&&b.committed_hits==1&&
          fabs(double(hp-v::world_health(w,first))-5.5)<1e-5&&field(w,first,"right_hand")==1&&field(w,first,"right_hand_joint")==0&&state(w,first,v::ANATOMY_CUT_BOUNDARY)&&
          verify(m,first,outer,0,outer.slot)&&verify(m,first,inner,0,inner.slot)&&stop(m,wolf1)&&stop(m,wolf2));
    // Broken armor remains worn and cannot protect. Ordinary gear may be
    // equipped after loss if its actual attachment anchor is still present.
    // Use the second actor's intact coat, unequip it before the cut and equip
    // exactly that physical item afterwards (no damage from absent anatomy).
    CHECK(v::match_unequip_slot(&m,owner,second,other_outer.slot)==v::INVENTORY_OK&&verify(m,second,other_outer,2,UINT32_MAX));
    v::AnatomyImpactPlan cut{};bool fatal{};CHECK(region(w,second,&ref)&&v::anatomy_plan_begin(w,second,&cut)&&
          v::anatomy_plan_injure(w,cut,ref,0,10)&&v::anatomy_plan_preflight(w,cut,&fatal)&&!fatal&&v::anatomy_plan_commit(w,cut)&&
          state(w,second,v::ANATOMY_CUT_BOUNDARY)&&v::match_equip_item_instance(&m,owner,second,other_outer.id,other_outer.slot)==v::INVENTORY_OK&&
          verify(m,second,other_outer,2,other_outer.slot)&&verify(m,second,other_inner,3,other_inner.slot)&&v::inventory_integrity(stock));
    // Blunt actual combat targets the enemy's still-present hand from the
    // local second actor; its attack remains physically impaired by loss,
    // so check computed incident rather than a hardcoded raw magnitude.
    const double strength=v::anatomy_attack_scale(w,second);CHECK(strength>0&&strength<1);
    const float enemy_hp=v::world_health(w,blunt);Gear enemy_outer{},enemy_inner{};
    CHECK(gear(m,blunt,"torso",&enemy_outer)&&gear(m,blunt,"inner_torso",&enemy_inner)&&order(m,second,blunt)&&first_hit(m,blunt,enemy_hp));
    const double incident=v::world_attack(w,second)->damage*strength;
    const double absorb_outer=fmin(incident*.25,2.0),absorb_inner=fmin((incident-absorb_outer)*.5,3.0);
    const double damage=incident-absorb_outer-absorb_inner;
    CHECK(fabs(double(enemy_hp-v::world_health(w,blunt))-damage*.25)<1e-4&&
          fabs(double(field(w,blunt,"right_hand"))-(1-damage/12))<1e-6&&field(w,blunt,"right_hand_joint")==1&&
          verify(m,blunt,enemy_outer,2-uint32_t(ceil(absorb_outer)),enemy_outer.slot)&&
          verify(m,blunt,enemy_inner,3-uint32_t(ceil(absorb_inner)),enemy_inner.slot)&&stop(m,second));
    const uint64_t ids[]{v::world_identity(w,first),v::world_identity(w,second),v::world_identity(w,blunt)},tick=m.tick,fingerprint=session.authority_fingerprint;
    opts.save_on_stop=argv[2];CHECK(s::session_save(session,opts)==v::MATCH_SAVE_OK);s::session_close(&session);
    opts.save_on_stop=nullptr;opts.load_save=argv[2];CHECK(s::session_open(&session,opts,&stop_flag)&&session.authority_fingerprint==fingerprint&&session.match->tick==tick);
    auto &restored=*session.match;const auto aa=v::world_resolve_identity(restored.world,ids[0]),bb=v::world_resolve_identity(restored.world,ids[1]),cc=v::world_resolve_identity(restored.world,ids[2]);
    CHECK(state(restored.world,aa,v::ANATOMY_CUT_BOUNDARY)&&state(restored.world,bb,v::ANATOMY_CUT_BOUNDARY)&&
          verify(restored,aa,outer,0,outer.slot)&&verify(restored,aa,inner,0,inner.slot)&&verify(restored,bb,other_outer,2,other_outer.slot)&&
          verify(restored,bb,other_inner,3,other_inner.slot)&&verify(restored,cc,enemy_outer,2-uint32_t(ceil(absorb_outer)),enemy_outer.slot)&&
          verify(restored,cc,enemy_inner,3-uint32_t(ceil(absorb_inner)),enemy_inner.slot)&&v::inventory_integrity(v::logistics_inventory(restored.logistics)));
    s::session_close(&session);
    printf("Armor actual native: two simultaneous hits residual vitality5.5, exact layered break, stale preflight untouched, retained worn/late equip, blunt residual %.5f, save PASS\n",damage);
}
