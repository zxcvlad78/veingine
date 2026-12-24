#include "assets.hpp"
#include "../../tests/support/combat_fixture.hpp"
#include "simulation/world/world_identity.hpp"
#include <math.h>
#include <stdio.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Typed combat line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char schema_key[]="jointed.human";
float field(const v::World &w,e::EcsEntity actor,const char *name){return veinbash_test::region_condition(w,actor,name,schema_key);}
bool head_state(const v::World &w,e::EcsEntity actor,v::AnatomyRegionState expected){
    v::ActorView av{};v::AnatomyRegionRef ref{};v::AnatomyRegionState actual{};
    return v::world_body_view(w,actor,&av)&&v::anatomy_region_resolve(w,av.definition,schema_key,"head",&ref)&&
           v::anatomy_region_state(w,actor,ref,&actual)&&actual==expected;
}
bool act(v::MatchRuntime &m,e::EcsEntity attacker,e::EcsEntity target){
    return veinbash_test::order(m,attacker,{v::ORDER_ATTACK,{},target});
}
bool wait_dead(v::MatchRuntime &m,e::EcsEntity target){
    for(uint64_t t=0;t<90000000000ULL/m.step_ns&&!v::world_corpse(m.world,target);++t)if(!v::match_tick(&m))return false;
    return v::world_corpse(m.world,target)&&!v::world_alive(m.world,target)&&v::world_health(m.world,target)==0;
}
}
int main(int argc,char **argv){
    CHECK(argc==3);
    s::Options opts{};opts.root=argv[1];opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";
    const char *selected[]{"typed_anatomy"};opts.mods=selected;opts.mod_count=1;
    volatile sig_atomic_t stop{};s::MatchSession session{};
    CHECK(s::session_open(&session,opts,&stop));
    auto &m=*session.match;auto &w=m.world;
    const auto blunt=veinbash_test::subject(m,"roadwarden",1),sever=veinbash_test::subject(m,"ash_wolf",1);
    const auto first=veinbash_test::subject(m,"roadwarden",0),second=veinbash_test::subject(m,"salvager",0);
    CHECK(blunt.generation&&sever.generation&&first.generation&&second.generation&&w.anatomy);
    const auto *weapon=v::world_attack(w,blunt);
    CHECK(weapon&&v::world_health(w,first)>weapon->damage);
    CHECK(act(m,blunt,first));
    if(!wait_dead(m,first)){
        v::CombatTask task{};const bool has=v::combat_task(m.combat,blunt,&task);
        fprintf(stderr,"Blunt failure: tick=%llu match_failed=%u hp=%.5f head=%.5f joint=%.5f task=%u phase=%u status=%u hits=%llu\n",
            static_cast<unsigned long long>(m.tick),unsigned(m.failed),double(v::world_health(w,first)),double(field(w,first,"head")),double(field(w,first,"head_joint")),
            unsigned(has),unsigned(task.phase),unsigned(task.status),static_cast<unsigned long long>(task.committed_hits));
        return 1;
    }
    // Real blunt impact kills critical head tissue but cannot sever the
    // intact connection. There is no inferred damage type from its name.
    CHECK(field(w,first,"head")==0&&field(w,first,"head_joint")==1&&head_state(w,first,v::ANATOMY_PRESENT));
    const auto *claw=v::world_attack(w,sever);const float hp=v::world_health(w,second),claw_damage=claw?claw->damage:0;
    CHECK(claw_damage>0&&claw_damage<10&&claw_damage*2>=10&&hp>claw_damage&&act(m,sever,second));
    const double expected=double(claw_damage)*.5;
    bool struck=false;
    for(uint64_t t=0;t<90000000000ULL/m.step_ns&&!struck;++t){
        CHECK(v::match_tick(&m)&&v::world_alive(w,second));
        if(v::world_health(w,second)<hp){
            v::CombatTask work{};CHECK(v::combat_task(m.combat,sever,&work)&&work.committed_hits==1);
            CHECK(fabs(double(hp-v::world_health(w,second))-expected)<1e-4&&field(w,second,"head")==1&&
                  fabs(double(field(w,second,"head_joint"))-(1-double(claw_damage)/10))<1e-6&&head_state(w,second,v::ANATOMY_PRESENT));
            struck=true;
        }
    }
    if(!struck){
        v::CombatTask task{};const bool has=v::combat_task(m.combat,sever,&task);
        const auto *aa=veinbash_test::position(w,sever),*bb=veinbash_test::position(w,second);
        fprintf(stderr,"Sever initial failure: tick=%llu hp=%.5f task=%u phase=%u status=%u pos=%.3f %.3f %.3f / %.3f %.3f %.3f reach=%.3f\n",
            static_cast<unsigned long long>(m.tick),double(v::world_health(w,second)),unsigned(has),unsigned(task.phase),unsigned(task.status),
            aa?double(aa->translation.x):0,aa?double(aa->translation.y):0,aa?double(aa->translation.z):0,
            bb?double(bb->translation.x):0,bb?double(bb->translation.y):0,bb?double(bb->translation.z):0,
            double(v::actor_collision_radius(w,sever)+v::actor_collision_radius(w,second)+v::world_attack(w,sever)->reach));
        return 1;
    }
    if(!wait_dead(m,second)){
        v::CombatTask task{};const bool has=v::combat_task(m.combat,sever,&task);
        fprintf(stderr,"Sever failure: tick=%llu match_failed=%u hp=%.5f head=%.5f joint=%.5f task=%u phase=%u status=%u hits=%llu\n",
            static_cast<unsigned long long>(m.tick),unsigned(m.failed),double(v::world_health(w,second)),double(field(w,second,"head")),double(field(w,second,"head_joint")),
            unsigned(has),unsigned(task.phase),unsigned(task.status),static_cast<unsigned long long>(task.committed_hits));
        return 1;
    }
    CHECK(field(w,second,"head")==1&&field(w,second,"head_joint")==0);
    CHECK(head_state(w,second,v::ANATOMY_CUT_BOUNDARY)&&v::anatomy_entity_valid(w,first)&&v::anatomy_entity_valid(w,second));
    const uint64_t ids[]{v::world_identity(w,first),v::world_identity(w,second)},tick=m.tick,fingerprint=session.authority_fingerprint;
    opts.save_on_stop=argv[2];CHECK(s::session_save(session,opts)==v::MATCH_SAVE_OK);s::session_close(&session);
    opts.save_on_stop=nullptr;opts.load_save=argv[2];
    CHECK(s::session_open(&session,opts,&stop)&&session.match->tick==tick&&session.authority_fingerprint==fingerprint);
    auto &restored=session.match->world;const auto a=v::world_resolve_identity(restored,ids[0]),b=v::world_resolve_identity(restored,ids[1]);
    CHECK(a.generation&&b.generation&&v::world_corpse(restored,a)&&v::world_corpse(restored,b)&&
          field(restored,a,"head")==0&&field(restored,a,"head_joint")==1&&field(restored,b,"head")==1&&field(restored,b,"head_joint")==0&&
          head_state(restored,a,v::ANATOMY_PRESENT)&&head_state(restored,b,v::ANATOMY_CUT_BOUNDARY));
    s::session_close(&session);
    printf("Actual typed combat: blunt fatal tissue remains connected; sever first residual vitality %.3f, then fatal head joint with intact tissue; exact one impact and save PASS\n",expected);
}
