#include "simulation/combat.hpp"
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Combat: %s\n",label);exit(1);}}
static const v::ContentLimits limits{1000,1<<20,4<<20,8192,1000000};
static constexpr char source[]=
    "local costs={} for i=1,16*12 do costs[i]=1 end return {version=3,prefabs={{id='lancer',components={identity={name='Lancer'},mesh={key='lance"
    "r.mesh'},health={hp=14},motion={speed=2,radius=.2},vision={sight=9},attack={damage=7,reach=2.8,period_ns=200000000,impact_ns=impact or 20000"
    "0000}}},\n"
    "{id='worker',components={identity={name='Worker'},mesh={key='worker.mesh'},health={hp=14},motion={speed=2,radius=.2}}},\n"
    "{id='blocker',components={identity={name='Blocker'},mesh={key='worker.mesh'},health={hp=14},motion={speed=0,radius=.49}}},\n"
    "{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=16,rows=12,"
    "cell_size=1,costs=costs,starts={{id='start',building='hall',x=-6.5,z=-4.5}}}}";
struct Fixture {
    v::Content content{};
    v::World world{};
    v::Actors *actors{};
    v::Combat *combat{};
    e::EcsEntity owner{},enemy{},unit{},target{},friend_unit{},worker{};
};
static void fixture(Fixture &f,float x,float z,float tx,float tz,bool early=false,bool cluster=false,bool wide=false){
    char error[512]{};
    char authored[sizeof(source)+64]{};
    const int size=snprintf(authored,sizeof(authored),"local impact=%s %s",early?"120000000":"nil",source);
    check(size>0&&size<int(sizeof(authored))&&v::content_load(&f.content,authored,size_t(size),limits,error,sizeof(error)),"authored attack schema");
    uint32_t lancer{},worker{};
    check(v::content_find_actor(f.content,"lancer",&lancer)&&v::content_find_actor(f.content,"worker",&worker)&&
          prefab_attack_damage(*f.content.actors[lancer])==7&&prefab_attack_reach(*f.content.actors[lancer])==2.8f&&
          prefab_attack_period_ns(*f.content.actors[lancer])==200000000&&prefab_attack_impact_ns(*f.content.actors[lancer])==(early?120000000ULL:200000000ULL)&&prefab_attack_period_ns(*f.content.actors[worker])==0,
          "attack fields resolved and optional no-attack definition");
    check(v::world_create(&f.world,&f.content,{{32,32,32},1<<20}),"world");
    f.actors=v::actors_create(&f.world,{wide?16u:8u,8,1<<20,64,wide?4.f:0.f,wide?8.f:0.f});
    f.combat=v::combat_create(&f.world,f.actors,600000000);
    check(f.actors&&f.combat&&v::world_add_player(&f.world,0,&f.owner)==e::ECS_OK&&
          v::world_add_player(&f.world,0,&f.enemy)==e::ECS_OK,"runtime and owners");
    const v::ActorSpawn spawns[]{{f.owner,lancer,x,z},{f.enemy,lancer,tx,tz},
                                  {f.owner,lancer,cluster?tx:-6.5f,cluster?tz+1:-3.5f},{f.owner,worker,-6.5f,3.5f}};
    e::EcsEntity entities[4]{};
    check(v::actors_spawn(f.actors,spawns,4,entities)==v::ACTORS_OK,"spawn real actors");
    f.unit=entities[0];f.target=entities[1];f.friend_unit=entities[2];f.worker=entities[3];
}
static void shutdown(Fixture &f){
    v::combat_destroy(f.combat);v::actors_destroy(f.actors);
    v::world_destroy(&f.world);v::content_destroy(&f.content);
}
static float hp(const Fixture &f,e::EcsEntity entity){
    const auto *a=static_cast<const v::Health *>(e::ecs_get_const(f.world.ecs,entity,f.world.health));
    check(a,"actor HP");return a->hp;
}
static s::Vec3 pos(const Fixture &f,e::EcsEntity entity){
    const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(f.world.ecs,entity,f.world.scene.local));
    check(t,"actor transform");return t->translation;
}
static v::MoveOrder move(const Fixture &f,e::EcsEntity entity){
    const auto *m=static_cast<const v::MoveOrder *>(e::ecs_get_const(f.world.ecs,entity,f.world.movement));
    check(m,"actual actor route");return *m;
}
static v::CombatTask task(const Fixture &f,e::EcsEntity entity){
    v::CombatTask t{};check(v::combat_task(f.combat,entity,&t),"combat task");return t;
}
static bool visible(void *context,e::EcsEntity,e::EcsEntity){return *static_cast<const bool *>(context);}
static void tick(Fixture &f,uint64_t dt=100000000){
    const auto old=pos(f,f.unit);
    check(v::actors_tick(f.actors,float(double(dt)*1e-9))&&v::combat_tick(f.combat,dt),"fixed movement+combat");
    const auto next=pos(f,f.unit);
    check(hypotf(next.x-old.x,next.z-old.z)<=float(double(dt)*2e-9)+1e-5f,"no teleport");
}
static void timed_and_lifecycle(){
    Fixture f{};fixture(f,-.5f,-.5f,.5f,-.5f);
    check(v::actors_move(f.actors,f.owner,&f.unit,1,-2.5f,-.5f)==v::ACTORS_OK,"existing movement");
    const auto prior=move(f,f.unit).route;
    bool seen=false;
    check(v::combat_assign(f.combat,f.enemy,f.unit,f.target)==v::COMBAT_OWNER&&
          v::combat_assign(f.combat,f.owner,f.unit,f.friend_unit)==v::COMBAT_TARGET_LOST&&
          v::combat_assign(f.combat,f.owner,f.worker,f.target)==v::COMBAT_NO_ATTACK&&
          v::combat_assign(f.combat,f.owner,f.unit,f.target,visible,&seen)==v::COMBAT_TARGET_LOST,
          "unauthorized/friendly/unarmed/hidden attack rejected");
    check(move(f,f.unit).route.generation==prior.generation&&move(f,f.unit).route.index==prior.index,
          "rejection leaves prior order unchanged");
    seen=true;
    check(v::combat_assign(f.combat,f.owner,f.unit,f.target,visible,&seen)==v::COMBAT_OK&&
          move(f,f.unit).state==v::MOVE_IDLE,"valid order replaces movement");
    check(v::combat_tick(f.combat,100000000,visible,&seen)&&task(f,f.unit).phase==v::COMBAT_STRIKING&&
          hp(f,f.target)==14,"first in-range tick begins work, not instant hit");
    check(v::combat_tick(f.combat,199999999,visible,&seen)&&hp(f,f.target)==14,"before authored strike period");
    check(v::combat_tick(f.combat,1,visible,&seen)&&hp(f,f.target)==7,"one exact strike");
    // Make the target start a real movement order, but don't advance its
    // transform: the attack that kills must stop this residual route.
    check(v::actors_move(f.actors,f.enemy,&f.target,1,3.5f,-.5f)==v::ACTORS_OK,"target is moving");
    check(v::combat_tick(f.combat,200000000,visible,&seen)&&hp(f,f.target)==0&&
          task(f,f.unit).phase==v::COMBAT_COMPLETE&&move(f,f.target).state==v::MOVE_IDLE&&
          e::ecs_alive(f.world.ecs,f.target),"death stops real route and retains actor entity");
    const auto body=pos(f,f.target);
    check(v::actors_move(f.actors,f.enemy,&f.target,1,4.5f,-.5f)==v::ACTORS_INVALID,"dead direct move rejected");
    check(v::actors_move_formation(f.actors,f.enemy,&f.target,1,4.5f,-.5f)==v::ACTORS_INVALID,"dead formation move rejected");
    check(v::actors_move_access(f.actors,f.enemy,f.target,4.5f,-.5f,2)==v::ACTORS_INVALID,"dead access move rejected");
    for(unsigned i=0;i<5;++i)tick(f);
    check(hp(f,f.target)==0&&pos(f,f.target).x==body.x&&pos(f,f.target).z==body.z,"no further damage or corpse travel");
    shutdown(f);
}
static void pursuit_and_interruption(){
    Fixture f{};fixture(f,-4.5f,-.5f,4.5f,-.5f);
    check(v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK,"distant attack accepted");
    tick(f);
    check(task(f,f.unit).phase==v::COMBAT_PURSUING&&move(f,f.unit).route.generation&&
          hp(f,f.target)==14,"actual pursuit route, no distant damage");
    check(v::actors_move(f.actors,f.owner,&f.unit,1,-3.5f,1.5f)==v::ACTORS_OK,"replacement route");
    const auto replacement=move(f,f.unit).route;
    tick(f);
    check(task(f,f.unit).phase==v::COMBAT_PAUSED&&task(f,f.unit).status==v::COMBAT_INTERRUPTED&&
          move(f,f.unit).route.index==replacement.index&&move(f,f.unit).route.generation==replacement.generation,
          "combat never overwrites unrelated movement");
    check(v::combat_cancel(f.combat,f.enemy,f.unit)==v::COMBAT_OWNER&&
          v::combat_cancel(f.combat,f.owner,f.unit,false)==v::COMBAT_OK,"owner cancels old combat task");
    v::CombatTask ignored{};check(!v::combat_task(f.combat,f.unit,&ignored),"task removed");
    check(v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK,"restart attack");
    bool attacked=false;
    for(unsigned i=0;i<200&&hp(f,f.target)>0;++i){
        const auto old_hp=hp(f,f.target);tick(f);
        if(hp(f,f.target)<old_hp){
            const auto p=pos(f,f.unit),q=pos(f,f.target);
            check(hypotf(p.x-q.x,p.z-q.z)<=3.20001f,"damage exists only in physical attack reach");
            attacked=true;
        }
    }
    check(attacked&&hp(f,f.target)==0,"actual pursuit then kill");shutdown(f);
}
static void wall_and_hidden_target(){
    Fixture f{};fixture(f,-1.5f,-.5f,1.5f,-.5f);
    const auto cols=v::map_columns(f.world.map),rows=v::map_rows(f.world.map);
    uint32_t middle{};
    check(v::map_world_to_cell(f.world.map,.5f,-.5f,&middle),"wall column");
    const auto x=middle%cols;
    for(uint32_t z=0;z<rows;++z)check(v::map_set_cost(f.world.map,x+z*cols,0),"wall complete");
    check(v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK,"attack order at obstructed target");
    for(unsigned i=0;i<12;++i)tick(f);
    check(hp(f,f.target)==14&&task(f,f.unit).phase==v::COMBAT_WAITING&&
          task(f,f.unit).status==v::COMBAT_NO_PATH,"no strike through wall, blocked order waiting");
    check(v::map_set_cost(f.world.map,middle,1),"remove actual line obstruction");
    bool seen=true;
    for(unsigned i=0;i<3;++i)check(v::combat_tick(f.combat,100000000,visible,&seen),"resume while visible");
    check(hp(f,f.target)==7,"wall removed, actual attack interval elapsed");
    seen=false;
    check(v::combat_tick(f.combat,200000000,visible,&seen)&&hp(f,f.target)==7&&
          task(f,f.unit).phase==v::COMBAT_PAUSED&&task(f,f.unit).status==v::COMBAT_TARGET_LOST,
          "visibility loss aborts attack without further damage");
    shutdown(f);
}
static void malformed(){
    char bad[sizeof(source)]{};
    const char *damage=strstr(source,"damage=7");
    check(damage,"fixture damage");
    memcpy(bad,source,sizeof(source));bad[(damage-source)+7]='0';
    v::Content c{};char error[128]{};
    check(!v::content_load(&c,bad,sizeof(bad)-1,limits,error,sizeof(error))&&!c.actors,"zero attack damage rejected");
    memcpy(bad,source,sizeof(source));const char *period=strstr(source,"period_ns=200000000");
    check(period,"fixture period");bad[(period-source)+10]='-';
    check(!v::content_load(&c,bad,sizeof(bad)-1,limits,error,sizeof(error))&&!c.actors,"negative attack period rejected");
}
static void impact_phase(){
    Fixture f{};fixture(f,-.5f,-.5f,.5f,-.5f,true);
    check(v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK&&v::combat_tick(f.combat,100000000),"begin early hit cycle");
    check(v::combat_tick(f.combat,119999999)&&hp(f,f.target)==14,"windup does not damage");
    check(v::combat_tick(f.combat,1)&&hp(f,f.target)==7,"authored impact inside cycle");
    check(v::combat_tick(f.combat,199999999)&&hp(f,f.target)==7,"followthrough and next windup do not repeat hit");
    check(v::combat_tick(f.combat,1)&&hp(f,f.target)==0,"next impact exactly one authored period later");
    shutdown(f);
}
static void blocked_destination_recovery(){
    Fixture f{};fixture(f,-4.5f,-.5f,4.5f,-.5f);
    check(v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK,"distant attack with reserved destination");
    tick(f);
    const auto first=task(f,f.unit).reserved_slot;
    float x{},z{};
    uint32_t blocker_def{};
    check(first==move(f,f.unit).destination&&v::map_cell_center(f.world.map,first,&x,&z)&&
          v::content_find_actor(f.content,"blocker",&blocker_def),"actual selected access cell");
    const v::ActorSpawn spawn{f.owner,blocker_def,x,z};e::EcsEntity blocker{};
    check(v::actors_spawn(f.actors,&spawn,1,&blocker)==v::ACTORS_OK,"late stationary actor occupies reserved access");
    bool excluded=false,rerouted=false;
    for(unsigned i=0;i<240&&hp(f,f.target)>0;++i){
        const auto previous_hp=hp(f,f.target);
        tick(f);
        const auto t=task(f,f.unit);
        const auto m=move(f,f.unit);
        for(uint32_t n=0;n<t.failed_count;++n)if(t.failed_slots[n]==first)excluded=true;
        if(excluded&&m.route.generation&&m.destination!=first)rerouted=true;
        if(hp(f,f.target)<previous_hp){
            const auto p=pos(f,f.unit),q=pos(f,f.target);
            check(hypotf(p.x-q.x,p.z-q.z)<=3.20001f,"recovered access strikes only from actual reach");
        }
        check(pos(f,blocker).x==x&&pos(f,blocker).z==z,"replanning never displaces stationary blocker");
    }
    check(excluded&&rerouted&&hp(f,f.target)==0,"stalled first access excluded and alternate approach kills");
    shutdown(f);
}
// A legal attack access lies beyond a long stationary formation. Its
// shortest static flow path leads straight into the formation, so real
// pursuit must keep a local swept detour even while the global rank worsens.
static void sustained_detour_pursuit(){
    Fixture f{};fixture(f,-1.5f,.5f,4.5f,.5f,false,false,true);
    uint32_t blocker_def{};
    check(v::content_find_actor(f.content,"blocker",&blocker_def),"stationary line definition");
    v::ActorSpawn line[10]{};e::EcsEntity blockers[10]{};
    for(unsigned i=0;i<10;++i)line[i]={f.enemy,blocker_def,-.5f,float(i)-4.5f};
    check(v::actors_spawn(f.actors,line,10,blockers)==v::ACTORS_OK&&
          v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK,"attack behind actual stationary line");
    tick(f);
    const auto reserved=task(f,f.unit).reserved_slot;
    v::RouteProgress initial{};
    check(v::actors_route_progress(f.actors,f.unit,&initial),"initial global route");
    unsigned adverse_ticks=0;
    for(unsigned i=0;i<300&&hp(f,f.target)>0;++i){
        const auto previous_hp=hp(f,f.target);
        tick(f);
        const auto t=task(f,f.unit);
        v::RouteProgress progress{};
        if(v::actors_route_progress(f.actors,f.unit,&progress)){
            if(progress.detour_steps&&progress.rank>initial.rank)++adverse_ticks;
            check(t.reserved_slot==reserved&&t.failed_count==0,"genuine local progress retains original access despite worse global rank");
        }
        const auto p=pos(f,f.unit),q=pos(f,f.target);
        for(unsigned j=0;j<10;++j){
            const auto body=pos(f,blockers[j]);
            check(body.x==line[j].x&&body.z==line[j].z&&
                  hypotf(p.x-body.x,p.z-body.z)>=.69f-1e-6f,"physical line remains stationary and non-overlapping");
        }
        if(hp(f,f.target)<previous_hp)
            check(hypotf(p.x-q.x,p.z-q.z)<=3.20001f,"detour pursuit strikes only within real reach");
    }
    check(adverse_ticks>6&&hp(f,f.target)==0,"detour progresses against global rank longer than retry and lands attacks");
    shutdown(f);
}
static void simultaneous_lethal(bool reverse){
    Fixture f{};fixture(f,-.5f,-.5f,.5f,-.5f,true);
    const auto first=reverse?f.target:f.unit,second=reverse?f.unit:f.target;
    const auto first_owner=reverse?f.enemy:f.owner,second_owner=reverse?f.owner:f.enemy;
    check(v::combat_assign(f.combat,first_owner,first,second)==v::COMBAT_OK&&
          v::combat_assign(f.combat,second_owner,second,first)==v::COMBAT_OK,"mutual attack in either insertion order");
    check(v::combat_tick(f.combat,100000000)&&
          task(f,f.unit).phase==v::COMBAT_STRIKING&&task(f,f.target).phase==v::COMBAT_STRIKING,
          "both enter attack phase");
    check(v::combat_tick(f.combat,119999999)&&hp(f,f.unit)==14&&hp(f,f.target)==14,
          "both still in authored windup");
    check(v::combat_tick(f.combat,1)&&hp(f,f.unit)==7&&hp(f,f.target)==7,
          "same-tick nonlethal strikes both apply");
    check(v::combat_tick(f.combat,200000000)&&hp(f,f.unit)==0&&hp(f,f.target)==0,
          "mutual lethal impacts both apply in the same fixed tick");
    check(task(f,f.unit).phase==v::COMBAT_COMPLETE&&task(f,f.target).phase==v::COMBAT_COMPLETE&&
          move(f,f.unit).state==v::MOVE_IDLE&&move(f,f.target).state==v::MOVE_IDLE,
          "mutual kills complete both tasks and stop both routes");
    check(v::combat_tick(f.combat,1000000000)&&hp(f,f.unit)==0&&hp(f,f.target)==0,
          "terminal dead tasks never contribute new attacks");
    shutdown(f);
}
static void aggregated_lethal(bool reverse){
    Fixture f{};fixture(f,-.5f,-.5f,.5f,-.5f,true,true);
    const auto first=reverse?f.friend_unit:f.unit,second=reverse?f.unit:f.friend_unit;
    // The target's own order is inserted last: sequential damage used to
    // kill it before that order could execute its simultaneous impact.
    check(v::combat_assign(f.combat,f.owner,first,f.target)==v::COMBAT_OK&&
          v::combat_assign(f.combat,f.owner,second,f.target)==v::COMBAT_OK&&
          v::combat_assign(f.combat,f.enemy,f.target,f.unit)==v::COMBAT_OK,
          "two attackers and victim all issue real orders");
    check(v::combat_tick(f.combat,100000000)&&v::combat_tick(f.combat,120000000)&&
          hp(f,f.target)==0&&hp(f,f.unit)==7&&hp(f,f.friend_unit)==14,
          "two 7-HP hits aggregate lethally, victim's simultaneous 7-HP hit remains effective");
    check(task(f,f.unit).phase==v::COMBAT_COMPLETE&&task(f,f.friend_unit).phase==v::COMBAT_COMPLETE&&
          task(f,f.target).phase==v::COMBAT_PAUSED&&task(f,f.target).status==v::COMBAT_OWNER,
          "all surviving attackers targeting defeated actor complete; defeated actor's task terminates");
    check(v::combat_tick(f.combat,1000000000)&&hp(f,f.unit)==7&&hp(f,f.target)==0,
          "next tick has no residual hit from dead actor");
    shutdown(f);
}
static void deleted_owner(){
    Fixture f{};fixture(f,-4.5f,-.5f,4.5f,-.5f);
    check(v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK,"owner pursuit");
    tick(f);
    check(task(f,f.unit).phase==v::COMBAT_PURSUING&&move(f,f.unit).route.generation,"active pursuit");
    const auto previous=pos(f,f.unit);
    check(e::ecs_despawn(f.world.ecs,f.owner)==e::ECS_OK,"destroy owner while pursuing");
    // Combat can independently retire its task even before movement has
    // processed the generation invalidation. It may not issue Stop as a
    // defunct player or poison the simulation tick.
    check(v::combat_tick(f.combat,100000000)&&task(f,f.unit).phase==v::COMBAT_PAUSED&&
          task(f,f.unit).status==v::COMBAT_OWNER,"defunct owner cancels combat without fatal tick");
    tick(f);const auto after=pos(f,f.unit);
    check(previous.x==after.x&&previous.z==after.z&&move(f,f.unit).state==v::MOVE_STALE&&
          !move(f,f.unit).route.generation&&hp(f,f.target)==14,"defunct owner loses movement and combat authority");
    shutdown(f);
}
static void runtime_attack_capability(){
    Fixture f{};fixture(f,-.5f,-.5f,.5f,-.5f);
    check(e::ecs_remove(f.world.ecs,f.unit,f.world.attack)==e::ECS_OK&&
          v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_NO_ATTACK,
          "removing actual Attack disables authored attack capability");
    const v::Attack changed{3,2.8f,200000000,100000000};
    check(e::ecs_add(f.world.ecs,f.unit,f.world.attack,&changed)==e::ECS_OK&&
          v::combat_assign(f.combat,f.owner,f.unit,f.target)==v::COMBAT_OK&&
          v::combat_tick(f.combat,100000000)&&v::combat_tick(f.combat,100000000)&&hp(f,f.target)==11,
          "runtime Attack payload directly controls hit damage and timing");
    shutdown(f);
}
int main(){runtime_attack_capability();deleted_owner();impact_phase();
    malformed();timed_and_lifecycle();pursuit_and_interruption();wall_and_hidden_target();blocked_destination_recovery();sustained_detour_pursuit();
    simultaneous_lethal(false);simultaneous_lethal(true);
    aggregated_lethal(false);aggregated_lethal(true);
    puts("Combat: authored impact phase, timed HP, physical pursuit, walls, visibility, owner, simultaneous and aggregated lethal hits PASS");
}
