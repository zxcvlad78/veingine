#include "economy_fixture.hpp"
#include "simulation/orders.hpp"
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Orders: %s\n",label);exit(1);}}
static constexpr char source[]=
    "local costs={} for i=1,400 do costs[i]=1 end return {version=3,prefabs={{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}"
    "},\n"
    "{id='timber',components={identity={name='Timber'},item_mass={unit_mass=1}}},\n"
    "{id='worker',components={inventory_capacity={units=3,mass_kg=5},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=14},motion={speed=3,radius=.2},attack={damage=7,reach="
    "1.2,period_ns=200000000,impact_ns=200000000}}},\n"
    "{id='store',components={inventory_capacity={units=20,mass_kg=50},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Store'},mesh={key='store.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=20,rows="
    "20,cell_size=1,costs=costs,starts={{id='hall',building='store',x=-5.5,z=-5.5}}}}";
struct Fixture {
    v::Content c{};v::World w{};v::EconomyPrefab native[4]{};const v::EconomyPrefab *actor_def[1]{},*building_def[1]{};
    v::EconomyDeposit deposit[1]{};v::EconomyDefinitions economy{};
    v::Actors *actors{};v::Logistics *log{};v::Construction *construction{};v::Combat *combat{};v::Orders *orders{};
    e::EcsEntity owner{},enemy{},store{},opponent_store{},units[2]{},target{};
    uint32_t timber{},axe{};v::InventoryEquipmentSlot slot{};
};
static void setup(Fixture &f,uint32_t route_count=8){
    char error[256]{};const v::ContentLimits limits{4096,1<<20,4<<20,1<<16,1000000};
    check(v::content_load(&f.c,source,sizeof(source)-1,limits,error,sizeof(error)),"content");
    check(v::content_find_resource(f.c,"timber",&f.timber)&&v::content_find_resource(f.c,"axe",&f.axe),"authored resources");
    check(veinbash_test::economy_fixture(f.c,f.economy,f.native,f.actor_def,f.building_def),"native capabilities");
    f.slot={"held",&f.axe,1,f.axe};
    auto &equipment=f.native[f.c.actors[0]-f.c.prefabs];equipment.slots=&f.slot;equipment.slot_count=1;
    f.deposit[0]={f.timber,f.axe,5,400000000,3.5f,-5.5f,1.1f};
    f.economy.deposits=f.deposit;f.economy.deposit_count=1;
    f.economy.blocked_retry_ns=500000000;
    check(v::world_create(&f.w,&f.c,{{32,32,32},1<<20}),"world");
    f.actors=v::actors_create(&f.w,{8,route_count,1<<20,64,4,8});
    f.log=v::logistics_create(&f.w,f.actors,&f.economy,{64,4,1<<20});
    f.construction=v::construction_create(&f.w,f.actors,f.log,&f.economy,f.w.max_entities);
    f.combat=v::combat_create(&f.w,f.actors,f.economy.blocked_retry_ns);
    check(f.actors&&f.log&&f.construction&&f.combat,"authoritative systems");
    check(!v::orders_create(&f.w,f.actors,f.log,f.construction,f.combat,8,2,64,500000000),"reject undersized queue budget");
    f.orders=v::orders_create(&f.w,f.actors,f.log,f.construction,f.combat,8,2,1<<20,500000000);
    check(f.orders&&v::world_add_player(&f.w,0,&f.owner)==e::ECS_OK&&v::world_add_player(&f.w,0,&f.enemy)==e::ECS_OK,"queue runtime and owners");
    check(v::world_place_headquarters(&f.w,f.owner,-5.5f,-5.5f,&f.store)==v::PLACEMENT_OK&&
          v::world_place_headquarters(&f.w,f.enemy,-5.5f,5.5f,&f.opponent_store)==v::PLACEMENT_OK,"HQ");
    const v::ActorSpawn spawn[]{{f.owner,0,-1.5f,-5.5f},{f.owner,0,-1.5f,-3.5f},{f.enemy,0,4.5f,4.5f}};
    e::EcsEntity ids[3]{};
    check(v::actors_spawn(f.actors,spawn,3,ids)==v::ACTORS_OK,"spawn");
    f.units[0]=ids[0];f.units[1]=ids[1];f.target=ids[2];
    for(auto id:f.units)check(v::logistics_register_actor(f.log,id)==v::INVENTORY_OK,"actor stock");
    check(v::logistics_register_building(f.log,f.store)==v::INVENTORY_OK&&v::logistics_register_building(f.log,f.opponent_store)==v::INVENTORY_OK,"building stock");
    v::logistics_finish_bootstrap(f.log);
}
static void shutdown(Fixture &f){v::orders_destroy(f.orders);v::combat_destroy(f.combat);v::construction_destroy(f.construction);v::logistics_destroy(f.log);v::actors_destroy(f.actors);v::world_destroy(&f.w);v::content_destroy(&f.c);}
static v::OrderView view(Fixture &f,e::EcsEntity actor){
    v::OrderView q{};check(v::orders_view(f.orders,actor,&q),"queue view");return q;
}
static v::MoveOrder move(Fixture &f,e::EcsEntity actor){
    const auto *m=static_cast<const v::MoveOrder *>(e::ecs_get_const(f.w.ecs,actor,f.w.movement));check(m,"movement");return *m;
}
static s::Vec3 pos(Fixture &f,e::EcsEntity actor){
    const auto *m=static_cast<const s::Transform *>(e::ecs_get_const(f.w.ecs,actor,f.w.scene.local));check(m,"position");return m->translation;
}
static void tick(Fixture &f,v::CombatVisible visible=nullptr,void *context=nullptr){
    const auto p=pos(f,f.units[0]);
    check(v::actors_tick(f.actors,.1f)&&v::logistics_tick(f.log,100000000)&&v::construction_tick(f.construction,100000000)&&
          v::combat_tick(f.combat,100000000)&&v::orders_tick(f.orders,100000000,visible,context),"fixed authoritative systems + queue");
    const auto q=pos(f,f.units[0]);check(hypotf(q.x-p.x,q.z-p.z)<=.30002f,"no teleport");
}
static v::OrderResult issue(Fixture &f,v::OrderCommand c,bool append,uint32_t count=1){
    return v::orders_issue(f.orders,f.owner,f.units,count,c,append);
}
static void moves(){
    Fixture f{};setup(f);
    check(issue(f,{v::ORDER_MOVE,{},{},{},-1.5f,.5f},false,2).accepted==2,"shared direct formation");
    const auto original=move(f,f.units[0]).route;
    check(original.generation&&(original == move(f,f.units[1]).route),"initial shared tree");
    check(issue(f,{v::ORDER_MOVE,{},{},{},2.5f,.5f},true,2).accepted==2&&
          issue(f,{v::ORDER_MOVE,{},{},{},5.5f,.5f},true,2).accepted==2,"append two group commands");
    check(issue(f,{v::ORDER_MOVE,{},{},{},6.5f,.5f},true,2).status==v::ORDER_LIMIT,"queue full rejects atomically");
    check(issue(f,{v::ORDER_MOVE,{},{},{},100,100},false,2).status==v::ORDER_REJECTED&&
          (original == move(f,f.units[0]).route)&&view(f,f.units[0]).pending==2,"failed direct replacement preserves active route and FIFO");
    check(v::orders_issue(f.orders,f.enemy,f.units,1,{v::ORDER_STOP},false).status==v::ORDER_OWNER,"foreign stop rejected");
    bool saw_second=false,saw_third=false;
    for(unsigned i=0;i<300;++i){
        tick(f);const auto a=view(f,f.units[0]),b=view(f,f.units[1]);
        saw_second|=a.pending==1;saw_third|=a.pending==0&&a.active;
        if(!a.active&&!a.pending&&!b.active&&!b.pending)break;
    }
    check(saw_second&&saw_third&&view(f,f.units[0]).last==v::ORDER_COMPLETED&&view(f,f.units[1]).last==v::ORDER_COMPLETED&&
          pos(f,f.units[0]).x>4&&pos(f,f.units[1]).x>4,"all queued moves finish in FIFO");
    check(issue(f,{v::ORDER_MOVE,{},{},{},-.5f,.5f},false,2).accepted==2&&
          issue(f,{v::ORDER_MOVE,{},{},{},-3.5f,.5f},true,2).accepted==2&&issue(f,{v::ORDER_STOP},false).accepted==1&&
          !view(f,f.units[0]).active&&!view(f,f.units[0]).pending&&view(f,f.units[1]).pending==1&&
          move(f,f.units[0]).state==v::MOVE_IDLE,"Stop clears selected only");
    shutdown(f);
}
static void gather_attack(){
    Fixture f{};setup(f);
    const auto dep=v::logistics_deposit_entity(f.log,0);
    check(issue(f,{v::ORDER_GATHER,dep,f.store},false).accepted==1&&
          issue(f,{v::ORDER_ATTACK,{},f.target},true).accepted==1,"gather then attack queued");
    bool gathered=false,attacked=false;
    for(unsigned i=0;i<1000;++i){
        tick(f);uint64_t left{},stock{};
        check(v::inventory_deposit_remaining(v::logistics_inventory(f.log),dep,&left)&&
              v::inventory_quantity(v::logistics_inventory(f.log),f.store,f.timber,&stock),"finite stock");
        v::CombatTask attack{};
        if(v::combat_task(f.combat,f.units[0],&attack)){
            check(left==0&&stock==5,"queued attack waits until all gather cargo delivered");
            gathered=true;
            if(attack.phase==v::COMBAT_COMPLETE){attacked=true;break;}
        }
    }
    check(gathered&&attacked&&view(f,f.units[0]).last==v::ORDER_COMPLETED,"finite repeated gather finishes then real combat");
    shutdown(f);
}
static void stale_target(){
    Fixture f{};setup(f);
    check(issue(f,{v::ORDER_MOVE,{},{},{},-.5f,.5f},false).accepted==1&&
          issue(f,{v::ORDER_ATTACK,{},f.target},true).accepted==1&&
          issue(f,{v::ORDER_MOVE,{},{},{},3.5f,.5f},true).accepted==1,"queue stale target between valid moves");
    const auto old=f.target;const auto where=pos(f,old);
    // Fixture target has no ledger container or active route. Test actual
    // generation reuse rather than inventing a gameplay despawn mechanism.
    check(e::ecs_despawn(f.w.ecs,old)==e::ECS_OK,"despawn isolated stale target fixture");
    const v::ActorSpawn replacement{f.enemy,0,where.x,where.z};
    check(v::actors_spawn(f.actors,&replacement,1,&f.target)==v::ACTORS_OK&&
          f.target.index==old.index&&f.target.generation!=old.generation,"reused stale target generation");
    bool rejected=false;
    for(unsigned i=0;i<250;++i){tick(f);const auto q=view(f,f.units[0]);rejected|=q.last==v::ORDER_REJECTED;
        if(!q.active&&!q.pending)break;}
    const auto *victim=static_cast<const v::Health *>(e::ecs_get_const(f.w.ecs,f.target,f.w.health));
    check(rejected&&view(f,f.units[0]).last==v::ORDER_COMPLETED&&pos(f,f.units[0]).x>2&&victim&&victim->hp==14,
          "stale target skipped; reused entity untouched and next move starts");
    shutdown(f);
}
static void temporary_limit(){
    Fixture f{};setup(f,1);
    check(issue(f,{v::ORDER_MOVE,{},{},{},7.5f,-5.5f},false).accepted==1,"one route occupied");
    check(v::orders_issue(f.orders,f.owner,f.units+1,1,{v::ORDER_MOVE,{},{},{},3.5f,3.5f},true).accepted==1,"queued independent command");
    tick(f);
    check(view(f,f.units[1]).last==v::ORDER_WAITING&&view(f,f.units[1]).pending==1&&!view(f,f.units[1]).active,
          "temporary route cache exhaustion waits with queue head");
    check(issue(f,{v::ORDER_STOP},false).accepted==1,"release first active route");
    for(unsigned i=0;i<4;++i){tick(f);check(view(f,f.units[1]).pending==1&&!view(f,f.units[1]).active,"retry not before authored interval");}
    tick(f);
    check(view(f,f.units[1]).active&&!view(f,f.units[1]).pending,"retry starts after route available");
    shutdown(f);
}
static void ownership_and_reissue(){
    Fixture f{};setup(f);
    check(issue(f,{v::ORDER_MOVE,{},{},{},.5f,.5f},false).accepted==1&&
          issue(f,{v::ORDER_MOVE,{},{},{},3.5f,.5f},true).accepted==1,"old owner's queue");
    const auto previous=pos(f,f.units[0]);
    auto *a=static_cast<v::Owner *>(e::ecs_get(f.w.ecs,f.units[0],f.w.owner));check(a,"actor");a->owner=f.enemy;
    tick(f);const auto after=pos(f,f.units[0]);
    check(!view(f,f.units[0]).active&&!view(f,f.units[0]).pending&&move(f,f.units[0]).state==v::MOVE_IDLE&&
          previous.x==after.x&&previous.z==after.z,"ownership invalidates old queue before physical movement");
    check(issue(f,{v::ORDER_STOP},false).status==v::ORDER_OWNER&&
          v::orders_issue(f.orders,f.enemy,f.units,1,{v::ORDER_MOVE,{},{},{},.5f,2.5f},true).accepted==1,
          "new legitimate owner can append after interruption");
    tick(f);check(view(f,f.units[0]).active&&!view(f,f.units[0]).pending,"new order starts after ownership transfer");
    shutdown(f);
}
static void transfer_during_pursuit(){
    Fixture f{};setup(f);
    check(issue(f,{v::ORDER_ATTACK,{},f.target},false).accepted==1&&
          issue(f,{v::ORDER_MOVE,{},{},{},3.5f,.5f},true).accepted==1,"old owner's attack+pending move");
    for(unsigned i=0;i<4;++i)tick(f);
    v::CombatTask attack{};
    check(v::combat_task(f.combat,f.units[0],&attack)&&attack.phase==v::COMBAT_PURSUING&&move(f,f.units[0]).route.generation,
          "actual active pursuit before ownership transfer");
    const auto previous=pos(f,f.units[0]);
    auto *a=static_cast<v::Owner *>(e::ecs_get(f.w.ecs,f.units[0],f.w.owner));check(a,"actor");a->owner=f.enemy;
    tick(f);const auto after=pos(f,f.units[0]);
    const auto *victim=static_cast<const v::Health *>(e::ecs_get_const(f.w.ecs,f.target,f.w.health));
    check(previous.x==after.x&&previous.z==after.z&&move(f,f.units[0]).state==v::MOVE_IDLE&&
          !v::combat_task(f.combat,f.units[0],&attack)&&!view(f,f.units[0]).active&&!view(f,f.units[0]).pending&&
          victim&&victim->hp==14,"ownership change clears matching pursuit/task without old attack or move");
    check(v::orders_issue(f.orders,f.enemy,f.units,1,{v::ORDER_MOVE,{},{},{},.5f,2.5f},true).accepted==1,
          "new owner queues new movement after stale combat removed");
    tick(f);check(view(f,f.units[0]).active&&!view(f,f.units[0]).pending,"new owner movement accepted");
    shutdown(f);
}
static void stale_player(){
    Fixture f{};setup(f);
    check(issue(f,{v::ORDER_MOVE,{},{},{},.5f,.5f},false).accepted==1&&
          issue(f,{v::ORDER_MOVE,{},{},{},3.5f,.5f},true).accepted==1,"old player route and pending command");
    const auto previous=pos(f,f.units[0]);
    const auto old=f.owner;
    // A surviving actor's owner handle must not silently authorize commands
    // after the owner has been destroyed and its entity index reused.
    check(e::ecs_despawn(f.w.ecs,old)==e::ECS_OK,"despawn old player");
    e::EcsEntity replacement{};
    check(v::world_add_player(&f.w,0,&replacement)==e::ECS_OK&&replacement.index==old.index&&
          replacement.generation!=old.generation,"new player reuses old index");
    tick(f);
    const auto after=pos(f,f.units[0]);const auto q=view(f,f.units[0]);
    check(previous.x==after.x&&previous.z==after.z&&move(f,f.units[0]).state==v::MOVE_STALE&&
          !move(f,f.units[0]).route.generation&&!q.active&&!q.pending&&q.last==v::ORDER_INTERRUPTED,
          "stale player loses physical route and queued authority");
    check(v::orders_issue(f.orders,replacement,f.units,1,{v::ORDER_STOP},false).status==v::ORDER_OWNER,
          "index reuse gives no authority over old actor");
    shutdown(f);
}
static void storage_group(bool crowded){
    Fixture f{};setup(f);v::LogisticsAccess access{};
    if(crowded){auto native=*v::world_interaction_access(f.w,f.store);native.range=.3f;check(e::ecs_set(f.w.ecs,f.store,f.w.interaction_access,&native)==e::ECS_OK,"actual contracted access");}
    check(v::logistics_building_access(f.log,f.owner,f.store,&access),"actual storage access range");
    e::EcsEntity blocker{};
    if(crowded){const v::ActorSpawn spawn{f.owner,0,access.x,access.z};check(v::actors_spawn(f.actors,&spawn,1,&blocker)==v::ACTORS_OK,"only access slot physically occupied");}
    check(issue(f,{v::ORDER_STORAGE_MOVE,{},f.store},false,2).accepted==2,"group storage order accepted with physical reservations/waiting");
    if(!crowded)check(move(f,f.units[0]).destination!=move(f,f.units[1]).destination,"distinct storage access slots, not shared exact point");
    check(issue(f,{v::ORDER_MOVE,{},{},{},2.5f,-.5f},true,2).accepted==2,"append successor to each storage order");
    bool done[2]{};uint32_t finished=0;
    for(uint32_t frame=0;frame<250;++frame){
        tick(f);finished=0;
        for(uint32_t i=0;i<2;++i){const auto q=view(f,f.units[i]);
            if(q.terminal_valid&&q.terminal_kind==v::ORDER_STORAGE_MOVE&&!done[i]){
                done[i]=true;
                if(crowded)check(q.terminal_status==v::ORDER_REJECTED,"permanently occupied access terminates visibly");
                else {const auto p=pos(f,f.units[i]);check(q.terminal_status==v::ORDER_COMPLETED&&hypotf(p.x-access.x,p.z-access.z)<=access.range,"real arrival before next queued order starts");}
            }
            finished+=!q.active&&!q.pending&&q.last==v::ORDER_COMPLETED&&pos(f,f.units[i]).x>1;
        }
        if(finished==2)break;
    }
    check(done[0]&&done[1]&&finished==2,"all storage orders terminate and queued successors proceed");
    shutdown(f);
}
static bool test_visibility(void *context,e::EcsEntity,e::EcsEntity){return *static_cast<bool *>(context);}
static void gather_visibility(){
    Fixture f{};setup(f);bool visible=false;const auto source=v::logistics_deposit_entity(f.log,0);
    const v::OrderCommand gather{v::ORDER_GATHER,source,f.store},attack_building{v::ORDER_ATTACK,{},f.opponent_store};
    check(v::orders_issue(f.orders,f.owner,f.units,1,gather,false,test_visibility,&visible).status==v::ORDER_REJECTED&&
          v::orders_issue(f.orders,f.owner,f.units,1,gather,true,test_visibility,&visible).status==v::ORDER_REJECTED,"hidden gather rejected on direct and queued submission");
    visible=true;check(v::orders_issue(f.orders,f.owner,f.units,1,attack_building,true,test_visibility,&visible).status==v::ORDER_REJECTED,"stationary building is not eligible for current mobile combat");
    check(v::orders_issue(f.orders,f.owner,f.units,1,gather,true,test_visibility,&visible).accepted==1,"visible resource queued");visible=false;
    for(uint32_t i=0;i<400;++i){tick(f,test_visibility,&visible);const auto q=view(f,f.units[0]);if(!q.active&&!q.pending)break;}
    uint64_t remaining{};check(v::inventory_deposit_remaining(v::logistics_inventory(f.log),source,&remaining)&&remaining==0&&view(f,f.units[0]).last==v::ORDER_COMPLETED,"accepted exploration-authorized gather persists after loss of sight");
    shutdown(f);
}
static uint64_t ns_now(){timespec t{};check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"monotonic clock");return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;}
static void group_access_batch(){
    // Distinct independently controlled 32 real units, two owned structures,
    // actual finite resource and enemy. Task components insert/remove between
    // access commands while the same generation-bearing snapshot is reused.
    constexpr char data[]="local costs={} for i=1,4096 do costs[i]=1 end return {version=3,prefabs={"
        "{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}},"
        "{id='timber',components={identity={name='Timber'},item_mass={unit_mass=1}}},"
        "{id='worker',components={inventory_capacity={units=8,mass_kg=8},health={hp=14},motion={speed=3,radius=.2},attack={damage=7,reach=1.2,period_ns=200000000,impact_ns=200000000}}},"
        "{id='hq',components={inventory_capacity={units=128,mass_kg=128},interaction_access={offset_x=0,offset_z=0,range=6},health={hp=100},footprint={width=1,depth=1}}},"
        "{id='warehouse',components={inventory_capacity={units=128,mass_kg=128},interaction_access={offset_x=0,offset_z=0,range=6},health={hp=100},footprint={width=1,depth=1}}}},"
        "map={columns=64,rows=64,cell_size=1,costs=costs,starts={{id='hall',building='hq',x=-16.5,z=-8.5}}}}";
    v::Content c{};v::World w{};char error[256]{};
    const v::ContentLimits lim{4096,1<<20,4<<20,1<<16,1000000};
    check(v::content_load(&c,data,sizeof(data)-1,lim,error,sizeof(error)),error);
    uint32_t wood{},axe{},hq{},warehouse{},worker{};
    check(v::content_find_resource(c,"timber",&wood)&&v::content_find_resource(c,"axe",&axe)&&
          v::content_find_building(c,"hq",&hq)&&v::content_find_building(c,"warehouse",&warehouse)&&v::content_find_actor(c,"worker",&worker),"group content ids");
    v::EconomyPrefab native[5]{};const v::EconomyPrefab *actor_defs[1]{},*building_defs[2]{};
    const v::EconomyDeposit deposit{wood,axe,128,400000000,12.5f,8.5f,6};
    v::EconomyDefinitions economy{};check(veinbash_test::economy_fixture(c,economy,native,actor_defs,building_defs),"native group capabilities");
    const v::InventoryEquipmentSlot slot{"held",&axe,1,axe};
    auto &equipment=native[c.actors[worker]-c.prefabs];equipment.slots=&slot;equipment.slot_count=1;
    economy.deposits=&deposit;economy.deposit_count=1;economy.blocked_retry_ns=500000000;
    check(v::world_create(&w,&c,{{96,32,32},1<<20}),"group world");
    auto *actors=v::actors_create(&w,{40,2,1<<20,64,4,8});auto *log=v::logistics_create(&w,actors,&economy,{128,4,1<<20});
    auto *construction=v::construction_create(&w,actors,log,&economy,w.max_entities);auto *combat=v::combat_create(&w,actors,economy.blocked_retry_ns);
    auto *orders=v::orders_create(&w,actors,log,construction,combat,40,2,1<<20,economy.blocked_retry_ns);
    e::EcsEntity owner{},enemy{},store{},dest{},target{},ids[32]{};
    check(actors&&log&&construction&&combat&&orders&&v::world_add_player(&w,hq,&owner)==e::ECS_OK&&v::world_add_player(&w,hq,&enemy)==e::ECS_OK,"group systems");
    check(v::world_place_headquarters(&w,owner,-16.5f,-8.5f,&store)==v::PLACEMENT_OK&&
          v::world_place_building(&w,owner,warehouse,16.5f,-8.5f,&dest)==v::PLACEMENT_OK,"group actual storages");
    v::ActorSpawn spawn[33]{};for(uint32_t i=0;i<32;++i)spawn[i]={owner,worker,-8.5f+float(i%8),-.5f+float(i/8)};
    spawn[32]={enemy,worker,20.5f,20.5f};
    check(v::actors_spawn(actors,spawn,32,ids)==v::ACTORS_OK&&v::actors_spawn(actors,spawn+32,1,&target)==v::ACTORS_OK,"group real units");
    for(auto id:ids)check(v::logistics_register_actor(log,id)==v::INVENTORY_OK,"group actor stock");
    check(v::logistics_register_building(log,store)==v::INVENTORY_OK&&v::logistics_register_building(log,dest)==v::INVENTORY_OK&&
          v::inventory_seed(v::logistics_inventory(log),owner,store,{wood,96})==v::INVENTORY_OK,"group initial warehouse stock");
    v::logistics_finish_bootstrap(log);const auto dep=v::logistics_deposit_entity(log,0);
    auto advance=[&](v::OrderCommand c,bool append,uint64_t expected){
        const auto before=v::actors_stats(actors).access_snapshot_builds;const auto start=ns_now();
        check(v::orders_issue(orders,owner,ids,32,c,append).accepted==32,"all group commands accepted");
        if(append)check(v::orders_tick(orders,100000000),"queued ticket launches ready group");
        const auto duration=ns_now()-start;
        check(v::actors_stats(actors).access_snapshot_builds-before==expected,"one copied snapshot per real access command batch");
        for(uint32_t i=0;i<32;++i){v::OrderView q{};check(v::orders_view(orders,ids[i],&q)&&q.kind==c.kind&&q.active==(c.kind!=v::ORDER_STOP),"real authoritative queue state");
            if(c.kind==v::ORDER_GATHER||c.kind==v::ORDER_HAUL){v::LogisticsTask t{};check(v::logistics_task(log,ids[i],&t)&&t.route.generation,"actual installed travel");
                const auto *m=static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs,ids[i],w.movement));check(m&&m->route==t.route&&m->destination!=UINT32_MAX,"task owns exact reservation");
                for(uint32_t j=0;j<i;++j){const auto *other=static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs,ids[j],w.movement));check(other&&m->destination!=other->destination,"distinct group access destinations");}
            }
            if(c.kind==v::ORDER_ATTACK){v::CombatTask t{};v::LogisticsTask old{};check(v::combat_task(combat,ids[i],&t)&&t.target==target&&!v::logistics_task(log,ids[i],&old),"real combat task replaces logistics structurally");}
        }
        return duration;
    };
    const auto gather=advance({v::ORDER_GATHER,dep,store},false,1);
    const auto attack=advance({v::ORDER_ATTACK,{},target},false,0);
    const auto haul=advance({v::ORDER_HAUL,store,dest,{wood,1}},false,1);
    advance({v::ORDER_STOP},false,0);advance({v::ORDER_GATHER,dep,store},true,1);
    printf("32-command actual group dispatch: gather %.3fms, attack %.3fms, haul %.3fms; direct and queued snapshot reuse\n",double(gather)/1e6,double(attack)/1e6,double(haul)/1e6);
    v::orders_destroy(orders);v::combat_destroy(combat);v::construction_destroy(construction);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&c);
}
static void registered_commands(){
    Fixture f{};setup(f);v::OrderView q{};
    const auto before=e::ecs_stats(f.w.ecs);
    for(uint32_t i=0;i<=v::ORDER_STOP;++i){const auto candidate=static_cast<v::OrderKind>(i);v::OrderKind resolved{};
        check(v::order_key(candidate)&&v::order_kind(v::order_key(candidate),&resolved)&&resolved==candidate,"every registered key round trips");}
    v::OrderKind kind{};check(v::order_kind("order.move",&kind)&&kind==v::ORDER_MOVE&&v::order_key(kind)&&
          !v::order_kind("unknown.command",&kind)&&!v::order_key(static_cast<v::OrderKind>(255)),"stable key resolution");
    check(v::orders_issue_key(f.orders,f.owner,f.units,1,"unknown.command",{},false).status==v::ORDER_INVALID&&
          issue(f,{static_cast<v::OrderKind>(255)},false).status==v::ORDER_INVALID&&
          issue(f,{v::ORDER_MOVE,{},{},{},100,100},true).status==v::ORDER_REJECTED&&
          !v::orders_view(f.orders,f.units[0],&q)&&e::ecs_stats(f.w.ecs).allocated_bytes==before.allocated_bytes,
          "unknown key/ordinal and invalid queue do not allocate or adopt rows");
    const v::OrderCommand preview{v::ORDER_MOVE,{},{},{},2.5f,.5f};
    check(v::orders_can_issue(f.orders,f.owner,f.units[0],preview)&&
          !v::orders_can_issue(f.orders,f.enemy,f.units[0],preview)&&
          !v::orders_can_issue(f.orders,f.owner,f.units[0],{static_cast<v::OrderKind>(255)})&&
          !v::orders_can_issue(f.orders,f.owner,f.units[0],{v::ORDER_MOVE,{},{},{},100,100})&&
          !v::orders_view(f.orders,f.units[0],&q)&&e::ecs_stats(f.w.ecs).allocated_bytes==before.allocated_bytes,
          "registered read-only preflight accepts only owned valid commands without allocating or adopting rows");
    const v::OrderCommand move_payload{v::ORDER_STOP,{},{},{},2.5f,.5f};
    check(v::orders_issue_key(f.orders,f.enemy,f.units,2,"order.move",move_payload,true).status==v::ORDER_OWNER&&
          v::orders_issue_key(f.orders,f.owner,f.units,2,"order.move",move_payload,false).accepted==2,
          "same owned group formation through registered key");
    check(move(f,f.units[0]).route==move(f,f.units[1]).route&&move(f,f.units[0]).route.generation,"actual shared route");
    check(v::orders_issue_key(f.orders,f.owner,f.units,2,"order.move",move_payload,true).accepted==2&&
          v::orders_issue_key(f.orders,f.owner,f.units,1,"order.stop",{},true).accepted==1&&
          !view(f,f.units[0]).active&&!view(f,f.units[0]).pending&&view(f,f.units[1]).pending==1&&
          move(f,f.units[0]).state==v::MOVE_IDLE,"registered stop overrides append, only selected worker");
    shutdown(f);
}
int main(){registered_commands();group_access_batch();storage_group(false);storage_group(true);gather_visibility();moves();gather_attack();stale_target();temporary_limit();ownership_and_reissue();transfer_during_pursuit();stale_player();puts("ECS orders: budget, owner, shared FIFO, transactional rejection, selected Stop, full gather and attack, stale target PASS");}
