#include "assets.hpp"
#include "transport.hpp"
#include "../../tests/support/combat_fixture.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <math.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Mobility line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
const auto &position(const v::World &w,e::EcsEntity actor){return veinbash_test::position(w,actor)->translation;}
v::MoveOrder move(const v::World &w,e::EcsEntity actor){return *static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs,actor,w.movement));}
bool equal(float a,float b){return fabsf(a-b)<1e-5f;}
bool injure(v::World &w,e::EcsEntity actor,const char *field,double tissue,double joint){
    v::ActorView av{};v::AnatomyRegionRef ref{};v::AnatomyImpactPlan plan{};bool fatal{};
    const bool ok=v::world_actor_view(w,actor,&av)&&v::anatomy_region_resolve(w,av.definition,"mobility.body",field,&ref)&&
        v::anatomy_plan_begin(w,actor,&plan)&&plan.owner&&v::anatomy_plan_injure(w,plan,ref,tissue,joint)&&
        v::anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&v::anatomy_plan_commit(w,plan);
    if(!ok)v::anatomy_plan_abort(w,plan);
    return ok;
}
double distance(const veingine::scene::Vec3 &a,const veingine::scene::Vec3 &b){return hypot(double(a.x)-b.x,double(a.z)-b.z);}
bool choose_move(v::MatchRuntime &m,e::EcsEntity actor){
    const auto at=position(m.world,actor);const auto owner=v::world_owner(m.world,actor);
    const float radius=v::actor_collision_radius(m.world,actor),cell=v::map_cell_size(m.world.map);
    // Actual authored map/occupancy; select an accessible target northward,
    // away from the adjacent bootstrap row, not an injected position.
    for(int z=3;z<=8;++z)for(int x=-2;x<=2;++x){
        const float tx=at.x+x*cell,tz=at.z+z*cell;
        if(!v::map_footprint_clear(m.world.map,tx,tz,2*radius,2*radius))continue;
        if(v::actors_move(m.actors,owner,&actor,1,tx,tz)==v::ACTORS_OK)return true;
    }
    return false;
}
}
int main(int argc,char **argv){
    CHECK(argc==3);
    const char *selected[]{"mobility_fixture"};s::Options opts{};
    opts.root=argv[1];opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";opts.mods=selected;opts.mod_count=1;
    volatile sig_atomic_t stop{};s::MatchSession session{};
    CHECK(s::session_open(&session,opts,&stop));
    const char *seat[]{session.match->players[0].id};uint16_t refused_port=123;
    CHECK(!s::transport_open(session.match,{0,seat,1,session.authority_fingerprint},&refused_port)&&refused_port==123);
    auto &m=*session.match;auto &w=m.world;auto *stock=v::logistics_inventory(m.logistics);
    const auto first=veinbash_test::subject(m,"roadwarden",0),legacy=veinbash_test::subject(m,"salvager",0);
    e::EcsEntity donor{};
    for(uint32_t i=0;i<m.initial_count;++i){const auto candidate=m.initial_entities[i];const auto *p=v::world_prefab(w,candidate);
        if(candidate!=first&&p&&!strcmp(p->id,"roadwarden")&&v::world_owner(w,candidate)==m.players[0].entity){donor=candidate;break;}}
    CHECK(first.generation&&donor.generation&&legacy.generation&&w.mobility);
    const auto owner=v::world_owner(w,first);const float base=v::world_motion(w,first)->speed;
    CHECK(equal(v::world_effective_speed(w,first),base)&&v::anatomy_locomotion_scale(w,first)==1&&
        !e::ecs_has(w.ecs,legacy,w.effective_motion)&&v::world_effective_speed(w,legacy)==v::world_motion(w,legacy)->speed);
    uint32_t stone{},brace{},slot{};
    CHECK(v::content_find_resource(*w.content,"stone",&stone)&&v::content_find_resource(*w.content,"gait_brace",&brace)&&
        v::inventory_choose_slot(stock,first,brace,&slot));
    e::EcsEntity original{},fresh{};
    CHECK(v::inventory_slot_instance(stock,first,slot,&original)&&original.generation&&
        v::inventory_slot_instance(stock,donor,slot,&fresh)&&fresh.generation&&original!=fresh);
    v::InventoryTotals initial{};CHECK(v::inventory_totals(stock,first,&initial)&&initial.mass_kg<12&&initial.instances==1);
    auto before=v::mobility_stats(w);CHECK(before.dirty==0&&before.recomputed>0);
    e::EcsEntity deposit{};for(uint32_t i=0;i<m.economy.deposit_count;++i)if(m.economy.deposits[i].resource==stone){deposit=v::logistics_deposit_entity(m.logistics,i);break;}
    CHECK(deposit.generation&&v::inventory_extract(stock,owner,first,deposit,1)==v::INVENTORY_OK&&
        v::mobility_stats(w).dirty==1&&v::mobility_stats(w).recomputed==before.recomputed);
    CHECK(v::inventory_transfer(stock,owner,first,donor,{stone,2})==v::INVENTORY_INSUFFICIENT&&v::mobility_stats(w).dirty==1);
    CHECK(v::mobility_flush(w)&&v::mobility_stats(w).recomputed==before.recomputed+1);
    v::InventoryTotals loaded{};CHECK(v::inventory_totals(stock,first,&loaded)&&loaded.units==initial.units+1&&fabs(loaded.mass_kg-initial.mass_kg-12)<1e-5);
    const float loaded_speed=float(base*(.8-loaded.mass_kg/loaded.capacity.mass_kg)/.5);
    CHECK(equal(v::world_effective_speed(w,first),loaded_speed)&&loaded_speed>0&&loaded_speed<base);
    CHECK(choose_move(m,first));
    bool walked=false;for(uint32_t i=0;i<60&&!walked;++i){
        const auto old=position(w,first);CHECK(v::match_tick(&m));const double step=distance(old,position(w,first));
        CHECK(step<=double(loaded_speed)*m.step_ns*1e-9+1e-4);
        walked=step>double(loaded_speed)*m.step_ns*1e-9*.95;
    }
    CHECK(walked);
    CHECK(v::inventory_extract(stock,owner,first,deposit,1)==v::INVENTORY_OK&&v::mobility_flush(w)&&v::mobility_immobile(w,first));
    const auto stopped=position(w,first);const auto route=move(w,first).route;CHECK(route.generation);
    v::RouteProgressTracker progress{};
    for(uint32_t i=0;i<120;++i){
        CHECK(v::match_tick(&m)&&distance(stopped,position(w,first))==0&&move(w,first).route==route&&
            !v::actors_route_stalled(m.actors,first,m.step_ns,2*m.step_ns,&progress)&&!progress.stalled_ns);
    }
    CHECK(v::inventory_transfer(stock,owner,first,donor,{stone,2})==v::INVENTORY_OK&&
          v::mobility_stats(w).dirty==2&&v::mobility_flush(w)&&equal(v::world_effective_speed(w,first),base)&&v::mobility_immobile(w,donor));
    for(uint32_t i=0;i<60&&distance(stopped,position(w,first))==0;++i)CHECK(v::match_tick(&m));
    CHECK(distance(stopped,position(w,first))>0);
    // Tissue and joint condition are independent. Exact worn brace supports
    // the joint only to its authored floor, not fictitious mass or vitality.
    CHECK(injure(w,first,"left_leg",3,0)&&v::mobility_flush(w)&&equal(v::world_effective_speed(w,first),base*.875f));
    CHECK(injure(w,first,"left_leg",0,5)&&v::mobility_flush(w)&&equal(v::world_effective_speed(w,first),base*.85f));
    // Both direct and staged durability writes share the same exact ledger
    // invalidation path. Preflight alone must not alter condition or dirty
    // the derived mobility cache; breaking the worn brace does both at commit.
    CHECK(v::inventory_damage_instance(stock,owner,original,1)==v::INVENTORY_OK&&v::mobility_stats(w).dirty==1&&
        v::mobility_flush(w)&&equal(v::world_effective_speed(w,first),base*.85f));
    v::ItemInstanceView wear_before{};v::InventoryWearWrite staged{};
    CHECK(v::inventory_instance_view(stock,original,&wear_before)&&wear_before.durability==99&&
        !v::inventory_preflight_wear(stock,m.players[1].entity,wear_before,0,&staged)&&
        v::inventory_preflight_wear(stock,owner,wear_before,0,&staged)&&v::mobility_stats(w).dirty==0);
    v::inventory_commit_wear(staged);
    CHECK(v::mobility_stats(w).dirty==1&&v::mobility_flush(w)&&equal(v::world_effective_speed(w,first),base*.75f));
    puts("Exact staged worn durability commit invalidates mobility, preflight/foreign unchanged PASS");
    CHECK(injure(w,first,"left_leg",12,0)&&injure(w,first,"right_leg",12,0)&&v::mobility_flush(w)&&v::mobility_immobile(w,first));
    CHECK(v::inventory_unequip_slot(stock,owner,first,slot)==v::INVENTORY_OK&&
        v::inventory_unequip_slot(stock,owner,donor,slot)==v::INVENTORY_OK&&
        v::inventory_transfer_instance(stock,owner,original,donor)==v::INVENTORY_OK&&
        v::inventory_transfer_and_equip_instance(stock,owner,fresh,first,slot)==v::INVENTORY_OK&&
        v::mobility_flush(w)&&equal(v::world_effective_speed(w,first),base*.35f));
    v::InventoryTotals repaired{};CHECK(v::inventory_totals(stock,first,&repaired)&&repaired.mass_kg==initial.mass_kg&&repaired.instances==1);
    // A real detached joint invalidates its brace slot, not the physical
    // identity/mass. The other leg has zero tissue function.
    CHECK(injure(w,first,"left_leg",0,10)&&v::mobility_flush(w)&&v::mobility_immobile(w,first));
    e::EcsEntity empty{};v::ItemInstanceView view{};
    CHECK(v::inventory_slot_instance(stock,first,slot,&empty)&&!empty.generation&&v::inventory_instance_view(stock,fresh,&view)&&
        view.container==first&&view.slot==v::inventory_no_item&&view.durability==100&&v::inventory_integrity(stock));
    // Exact portable restore derives speed from actual saved body+inventory,
    // not a cached value or local entity index. An active zero-speed route
    // remains intact; both worlds must continue identically.
    CHECK(v::match_tick(&m));
    // Deliberately leave a recycled native-index hole before a later actual
    // actor publication. The portable loader must rebuild its cache by prefab
    // and stable identity even though the destination handle differs.
    e::EcsEntity hole{},extra{};v::ActorView first_view{};
    CHECK(e::ecs_spawn(w.ecs,{},&hole)==e::ECS_OK&&v::world_actor_view(w,first,&first_view));
    const auto near=position(w,first);const float cell=v::map_cell_size(w.map);
    for(int z=2;z<=8&&!extra.generation;++z)for(int x=-3;x<=3&&!extra.generation;++x){
        const v::ActorSpawn spawn{owner,first_view.definition,near.x+x*cell,near.z+z*cell};
        v::actors_spawn(m.actors,&spawn,1,&extra);
    }
    CHECK(extra.generation&&v::logistics_register_recruited_actor(m.logistics,extra)==v::INVENTORY_OK&&
        e::ecs_despawn(w.ecs,hole)==e::ECS_OK&&v::mobility_flush(w)&&equal(v::world_effective_speed(w,extra),base));
    const auto extra_id=v::world_identity(w,extra);
    const auto id=v::world_identity(w,first),donor_id=v::world_identity(w,donor),tick=m.tick;
    const auto saved_pose=position(w,first);const auto fingerprint=session.authority_fingerprint;
    opts.save_on_stop=argv[2];CHECK(s::session_save(session,opts)==v::MATCH_SAVE_OK);
    opts.save_on_stop=nullptr;opts.load_save=argv[2];s::MatchSession restored{};
    CHECK(s::session_open(&restored,opts,&stop)&&restored.match->tick==tick&&restored.authority_fingerprint==fingerprint);
    auto &b=*restored.match;auto &bw=b.world;const auto other=v::world_resolve_identity(bw,id),other_donor=v::world_resolve_identity(bw,donor_id);
    const auto shifted=v::world_resolve_identity(bw,extra_id);
    CHECK(shifted.generation&&shifted!=extra&&equal(v::world_effective_speed(bw,shifted),base));
    auto *restored_stock=v::logistics_inventory(b.logistics);
    const auto restored_brace=v::world_resolve_identity(bw,v::world_identity(w,fresh));
    v::ItemInstanceView saved_brace{};v::InventoryTotals saved_stock{};
    CHECK(restored_brace.generation&&v::inventory_instance_view(restored_stock,restored_brace,&saved_brace)&&
        saved_brace.container==other&&saved_brace.slot==v::inventory_no_item&&saved_brace.durability==100&&
        v::inventory_totals(restored_stock,other,&saved_stock)&&saved_stock.instances==1&&saved_stock.mass_kg==initial.mass_kg);
    CHECK(other.generation&&other_donor.generation&&v::mobility_immobile(bw,other)&&
        v::world_effective_speed(bw,other_donor)==v::world_effective_speed(w,donor)&&
        distance(saved_pose,position(bw,other))==0);
    for(uint32_t i=0;i<20;++i)CHECK(v::match_tick(&m)&&v::match_tick(&b)&&distance(position(w,first),position(bw,other))==0);
    CHECK(v::inventory_integrity(v::logistics_inventory(b.logistics)));
    // No leg capability is needed for an actual hand action already within
    // the authored access circle. Start a real Gather through the match.
    e::EcsEntity home{},fiber_deposit{};uint32_t fiber{};
    CHECK(v::content_find_resource(*w.content,"fiber",&fiber)&&v::actors_stop(m.actors,owner,&first,1)==v::ACTORS_OK);
    CHECK(v::match_place_headquarters(&m,owner,m.players[0].start->x,m.players[0].start->z,&home)==v::PLACEMENT_OK);
    for(uint32_t i=0;i<m.economy.deposit_count;++i){
        const auto candidate=v::logistics_deposit_entity(m.logistics,i);
        const auto *p=v::world_prefab(w,candidate);if(p&&!strcmp(p->id,"gait_pile")){fiber_deposit=candidate;break;}
    }
    const auto still=position(w,first);uint64_t fiber_before{},fiber_after{};
    CHECK(fiber_deposit.generation&&v::inventory_quantity(stock,first,fiber,&fiber_before)&&
        veinbash_test::order(m,first,{v::ORDER_GATHER,fiber_deposit,home}));
    for(uint32_t i=0;i<120&&fiber_after<=fiber_before;++i){
        CHECK(v::match_tick(&m)&&v::inventory_quantity(stock,first,fiber,&fiber_after)&&
            v::mobility_immobile(w,first)&&distance(still,position(w,first))==0);
    }
    CHECK(fiber_after>fiber_before);
    printf("Mobility actual kg %.3f -> %.3f; base %.3f loaded %.3f; tissue/joint/unique brace, zero-route wait, in-range hand work, exact portable continuation PASS\n",
        initial.mass_kg,loaded.mass_kg,double(base),double(loaded_speed));
    s::session_close(&restored);s::session_close(&session);
}
