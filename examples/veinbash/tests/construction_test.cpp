#include "simulation/economy/construction.hpp"
#include "simulation/economy/construction_checkpoint.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/actors/movement_checkpoint.hpp"
#include "simulation/order_checkpoint.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/entity.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/assets/server.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool valid,const char *label,const char *error=""){
    if(!valid){fprintf(stderr,"Construction: %s (%s)\n",label,error);exit(1);}
}
constexpr char content[]=R"LUA(
local costs={} for i=1,144 do costs[i]=1 end
return {version=3,prefabs={{id='wood',components={identity={name='Wood'},item_mass={unit_mass=2}}},
{id='ore',components={identity={name='Ore'},item_mass={unit_mass=3}}},
{id='board',components={identity={name='Board'},item_mass={unit_mass=1}}},
{id='worker',components={inventory_capacity={units=10,mass_kg=50},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=100},motion={speed=2,radius=.35}}},
{id='hall',components={inventory_capacity={units=100,mass_kg=300},interaction_access={offset_x=2,offset_z=0,range=.4},identity={name='Hall'},mesh={key='hall.mesh'},footprint={width=2,depth=2}}},
{id='mill',components={inventory_capacity={units=20,mass_kg=60},interaction_access={offset_x=-2,offset_z=0,range=.4},identity={name='Mill'},mesh={key='mill.mesh'},footprint={width=2,depth=2}}}},
 map={columns=12,rows=12,cell_size=2,costs=costs,starts={{id='start',building='hall',x=-7,z=-1}}}}
)LUA";
constexpr char economy[]=R"LUA(
local mill={prefab='mill',
 construction={duration_ns=1000000000,inputs={{resource='wood',quantity=3},{resource='ore',quantity=2}}}}
return {version=2,blocked_retry_ns=2000000000,equipment_layouts={},
 construction_plans={mill},deposits={{id='forest',resource='wood',x=7,z=7,interact_range=1,quantity=10,work_ns=100}},
 recipes={{id='saw',building='mill',duration_ns=1000000000,inputs={{resource='wood',quantity=1}},outputs={{resource='board',quantity=1}}}}}
)LUA";
constexpr v::ContentLimits limits{4096,1<<20,4<<20,1<<16,1000000};
static uint64_t qty(const v::InventoryLedger *l,e::EcsEntity container,uint32_t resource){
    uint64_t n{};check(v::inventory_quantity(l,container,resource,&n),"inventory quantity");return n;
}
static const v::ConstructionState *building(const v::World &w,e::EcsEntity entity){
    const auto *b=static_cast<const v::ConstructionState *>(e::ecs_get_const(w.ecs,entity,w.construction_state));check(b,"construction ECS state");return b;
}
static v::ConstructionTask job(const v::Construction *c,e::EcsEntity site){
    v::ConstructionTask t{};check(v::construction_task(c,site,&t),"construction task");return t;
}
static v::MoveState movement(const v::World &w,e::EcsEntity worker){
    const auto *m=static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs,worker,w.movement));
    check(m,"worker movement");return m->state;
}
static s::Vec3 position(const v::World &w,e::EcsEntity worker){
    const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(w.ecs,worker,w.scene.local));
    check(t,"worker position");return t->translation;
}
static void tick(v::Actors *actors,v::Logistics *log,v::Construction *c,uint64_t ns){
    check(v::actors_tick(actors,float(double(ns)*1e-9))&&v::logistics_tick(log,ns)&&
          v::construction_tick(c,ns),"fixed simulation tick");
}
static void haul(v::Actors *actors,v::Logistics *log,v::Construction *c,e::EcsEntity owner,e::EcsEntity worker,
                 e::EcsEntity source,e::EcsEntity site,v::ResourceAmount amount){
    check(v::logistics_haul(log,owner,worker,source,site,amount)==v::LOGISTICS_OK,"physical haul assignment");
    v::LogisticsTask t{};
    for(unsigned i=0;i<200;++i){
        tick(actors,log,c,200000000);
        check(v::logistics_task(log,worker,&t),"haul task");
        if(t.phase==v::LOGISTICS_COMPLETE)break;
        check(t.phase!=v::LOGISTICS_PAUSED,"haul did not pause");
    }
    check(t.phase==v::LOGISTICS_COMPLETE&&t.delivered==amount.quantity,"actual finite material delivery");
}
static void checkpoint(v::Content &content_data,const v::EconomyDefinitions &defs,uint32_t hall,uint32_t mill,uint32_t wood,uint32_t ore,bool working){
    struct Runtime {v::World world{};v::Actors *actors{};v::Logistics *log{};v::Construction *construction{};v::Combat *combat{};v::Orders *orders{};e::EcsEntity owner{},hq{},worker{},site{};} runs[2]{};
    for(uint32_t side=0;side<2;++side){
        auto &f=runs[side];check(v::world_create(&f.world,&content_data,{{32,32,32},1<<20,1<<20}),"checkpoint world");
        if(side){e::EcsEntity dummy{};check(e::ecs_spawn(f.world.ecs,{},&dummy)==e::ECS_OK,"shift candidate handles");}
        f.actors=v::actors_create(&f.world,{8,8,1<<20,64});
        f.log=v::logistics_create(&f.world,f.actors,&defs,{64,16,1<<20});
        f.construction=v::construction_create(&f.world,f.actors,f.log,&defs,2);
        f.combat=v::combat_create(&f.world,f.actors,2000000000);
        f.orders=v::orders_create(&f.world,f.actors,f.log,f.construction,f.combat,8,2,1<<20,2000000000);
        check(f.actors&&f.log&&f.construction&&f.combat&&f.orders,"checkpoint actual runtimes");
        check(v::world_add_player(&f.world,hall,&f.owner)==e::ECS_OK&&
              v::world_place_headquarters(&f.world,f.owner,-7,-1,&f.hq)==v::PLACEMENT_OK&&
              v::logistics_register_building(f.log,f.hq)==v::INVENTORY_OK,"checkpoint HQ");
        const v::ActorSpawn spawn{f.owner,0,-5,-1};
        check(v::actors_spawn(f.actors,&spawn,1,&f.worker)==v::ACTORS_OK&&
              (side?v::logistics_checkpoint_attach_inventory(f.log,f.worker):v::logistics_register_actor(f.log,f.worker))==v::INVENTORY_OK,"checkpoint worker");
        if(side)check(v::world_place_building(&f.world,f.owner,mill,3,-1,&f.site)==v::PLACEMENT_OK&&
                      v::logistics_register_building(f.log,f.site)==v::INVENTORY_OK,"candidate actual unfinished occupancy with no task");
        else {
            check(v::construction_place(f.construction,f.owner,mill,3,-1,&f.site)==v::CONSTRUCTION_OK,"source actual construction site");
            auto *stock=v::logistics_inventory(f.log);
            check(v::inventory_seed(stock,f.owner,f.site,{wood,4})==v::INVENTORY_OK&&v::inventory_seed(stock,f.owner,f.site,{ore,2})==v::INVENTORY_OK,"authored material stock");
            v::logistics_finish_bootstrap(f.log);
        }
    }
    auto &a=runs[0],&b=runs[1];check(a.worker!=b.worker&&v::world_identity(a.world,a.worker)==v::world_identity(b.world,b.worker),"different actual handles");
    check(v::orders_issue(a.orders,a.owner,&a.worker,1,{v::ORDER_CONSTRUCT,{},a.site},false).accepted==1&&
          v::orders_issue(a.orders,a.owner,&a.worker,1,{v::ORDER_MOVE,{},{},{},-5,3},true).accepted==1,"construction order and queued successor");
    auto step=[](Runtime &f){tick(f.actors,f.log,f.construction,200000000);check(v::combat_tick(f.combat,200000000)&&v::orders_tick(f.orders,200000000),"actual order dispatch tick");};
    if(working){
        for(unsigned i=0;i<100&&job(a.construction,a.site).phase!=v::CONSTRUCTION_WORKING;++i)step(a);
        step(a);check(job(a.construction,a.site).elapsed_ns==200000000,"actual partially elapsed physical work");
    }else{step(a);check(job(a.construction,a.site).phase==v::CONSTRUCTION_TO_SITE,"actual route to construction");}
    const auto *tr=static_cast<const s::Transform *>(e::ecs_get_const(a.world.ecs,a.worker,a.world.scene.local));
    check(tr&&e::ecs_set(b.world.ecs,b.worker,b.world.scene.local,tr)==e::ECS_OK,"restore actual worker transform");
    v::InventoryCheckpointRow stock[32]{};v::MovementCheckpointRow movement_rows[8]{};v::ConstructionCheckpointRow rows[4]{};v::OrderCheckpointRow orders[8]{};
    uint32_t sc{},mc{},cc{},remaining{},tc{},rc{},oc{};uint64_t serial{},saved_tick{},ticket{};
    check(v::inventory_checkpoint_collect(v::logistics_inventory(a.log),a.world,stock,32,&sc)&&
          v::movement_checkpoint_collect(a.actors,movement_rows,8,&mc,&serial)&&
          v::logistics_checkpoint_collect(a.log,nullptr,0,&tc,nullptr,0,&rc,&saved_tick)&&
          v::construction_checkpoint_collect(a.construction,rows,4,&cc,&remaining)&&cc==1&&remaining==1&&
          v::order_checkpoint_collect(a.orders,orders,8,&oc,&ticket),"actual construction snapshot");
    uint8_t bytes[2048]{};size_t wire{};v::ConstructionCheckpointRow decoded{};
    check(veingine::schema::schema_wire_size(v::construction_checkpoint_schema,&wire)&&wire<=sizeof(bytes)&&
          veingine::schema::schema_wire_encode(v::construction_checkpoint_schema,rows,bytes,wire)&&
          veingine::schema::schema_wire_decode(v::construction_checkpoint_schema,bytes,wire,&decoded),"canonical construction wire");
    rows[0]=decoded;
    check(v::inventory_checkpoint_restore(v::logistics_inventory(b.log),b.world,stock,sc,1<<20)&&
          v::movement_checkpoint_restore(b.actors,movement_rows,mc,serial,1<<20)&&
          v::logistics_checkpoint_restore(b.log,nullptr,0,nullptr,0,saved_tick,1<<20),"candidate real prerequisite state");
    v::ConstructionTask absent{};
    check(!v::order_checkpoint_restore(b.orders,orders,oc,ticket,1<<20),"queue may not invent construction task");
    check(!v::construction_checkpoint_restore(b.construction,nullptr,0,remaining,1<<20)&&
          !v::construction_task(b.construction,b.site,&absent)&&v::construction_remaining(b.construction)==2,"missing site rejects all");
    auto bad=rows[0];bad.elapsed_ns=UINT64_MAX;
    check(!v::construction_checkpoint_restore(b.construction,&bad,1,remaining,1<<20)&&
          !v::construction_task(b.construction,b.site,&absent)&&v::construction_remaining(b.construction)==2,"invented work rejected");
    check(!v::construction_checkpoint_restore(b.construction,rows,1,3,1<<20),"lifetime placement budget cannot grow");
    check(v::construction_checkpoint_restore(b.construction,rows,cc,remaining,1<<20)&&
          v::order_checkpoint_restore(b.orders,orders,oc,ticket,1<<20),"restore actual construction and queue");
    for(unsigned i=0;i<150;++i){
        step(a);step(b);const auto ta=job(a.construction,a.site),tb=job(b.construction,b.site);
        const auto pa=position(a.world,a.worker),pb=position(b.world,b.worker);v::OrderView qa{},qb{};
        check(v::orders_view(a.orders,a.worker,&qa)&&v::orders_view(b.orders,b.worker,&qb)&&
              pa.x==pb.x&&pa.z==pb.z&&ta.phase==tb.phase&&ta.elapsed_ns==tb.elapsed_ns&&qa.active==qb.active&&qa.pending==qb.pending&&
              qty(v::logistics_inventory(a.log),a.site,wood)==qty(v::logistics_inventory(b.log),b.site,wood)&&
              qty(v::logistics_inventory(a.log),a.site,ore)==qty(v::logistics_inventory(b.log),b.site,ore),"exact next tick work/stock/order continuation");
        if(!qa.active&&!qa.pending)break;
    }
    uint32_t final_count{},final_remaining{};
    check(building(b.world,b.site)->finished&&job(b.construction,b.site).phase==v::CONSTRUCTION_COMPLETE&&
          qty(v::logistics_inventory(b.log),b.site,wood)==1&&qty(v::logistics_inventory(b.log),b.site,ore)==0&&
          position(b.world,b.worker).x==-5&&position(b.world,b.worker).z==3&&
          v::construction_checkpoint_collect(b.construction,rows,4,&final_count,&final_remaining)&&!final_count&&final_remaining==1,
          "actual construction consumes once, completes, queue moves, no duplicate completed task");
    for(auto &f:runs){v::orders_destroy(f.orders);v::combat_destroy(f.combat);v::construction_destroy(f.construction);v::logistics_destroy(f.log);v::actors_destroy(f.actors);v::world_destroy(&f.world);}
}
int main(){
    v::Content content_data{};char error[512]{};
    check(v::content_load(&content_data,content,strlen(content),limits,error,sizeof(error)),"content schema",error);
    auto *server=a::asset_server_create({nullptr,8,2,2,1,128,limits.max_source_bytes,limits.max_host_bytes*4,4096});
    a::AssetTypeId type{};a::AssetHandle handle{};a::AssetInfo info{};
    check(server&&a::asset_register(server,v::economy_content_asset_loader(&limits),&type)==a::ASSET_OK&&
          a::asset_request_memory(server,type,"construction.lua",0,economy,strlen(economy),&handle)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,handle,&info,5000)&&info.state==a::ASSET_READY,"construction schema asset");
    const auto *raw=a::asset_get(server,a::TypedAssetHandle<v::EconomyContent>{handle,type});
    v::EconomyDefinitions defs{};
    check(raw&&v::economy_resolve(*raw,content_data,&defs,limits.max_host_bytes,error,sizeof(error)),"construction resolve",error);
    uint32_t hall{},mill{},wood{},ore{},board{};
    check(v::content_find_building(content_data,"hall",&hall)&&v::content_find_building(content_data,"mill",&mill)&&
          v::content_find_resource(content_data,"wood",&wood)&&v::content_find_resource(content_data,"ore",&ore)&&
          v::content_find_resource(content_data,"board",&board),"stable references");
    checkpoint(content_data,defs,hall,mill,wood,ore,false);checkpoint(content_data,defs,hall,mill,wood,ore,true);
    const auto &build=*defs.buildings[mill];
    check(!defs.buildings[hall]->construction_ns&&build.construction_ns==1000000000&&
          build.construction_input_count==2&&build.construction_inputs[0].resource==ore&&
          build.construction_inputs[1].resource==wood,"sorted dense construction terms");
    v::World world{};
    check(v::world_create(&world,&content_data,{{32,32,32},1<<20}),"actual world");
    auto *actors=v::actors_create(&world,{8,8,1<<20,64});
    auto *log=v::logistics_create(&world,actors,&defs,{64,16,1<<20});
    auto *c=v::construction_create(&world,actors,log,&defs,1);
    check(actors&&log&&c,"construction runtime");
    e::EcsEntity owner{},enemy{},hq{},worker{},site{};
    check(v::world_add_player(&world,hall,&owner)==e::ECS_OK&&v::world_add_player(&world,hall,&enemy)==e::ECS_OK&&
          v::world_place_headquarters(&world,owner,-7,-1,&hq)==v::PLACEMENT_OK&&
          v::logistics_register_building(log,hq)==v::INVENTORY_OK&&building(world,hq)->finished&&
          v::world_alive(world,hq)&&!e::ecs_has(world.ecs,hq,world.health),"healthless HQ is finished and usable");
    const v::ActorSpawn spawn{owner,0,-5,-1};
    check(v::actors_spawn(actors,&spawn,1,&worker)==v::ACTORS_OK&&
          v::logistics_register_actor(log,worker)==v::INVENTORY_OK,"actual worker");
    auto *stock=v::logistics_inventory(log);
    check(v::inventory_seed(stock,owner,hq,{wood,10})==v::INVENTORY_OK&&
          v::inventory_seed(stock,owner,hq,{ore,10})==v::INVENTORY_OK,"authored test stock");
    v::logistics_finish_bootstrap(log);
    check(v::construction_place(c,enemy,mill,3,-1,&site)==v::CONSTRUCTION_OWNER&&
          v::construction_place(c,owner,hall,3,-1,&site)==v::CONSTRUCTION_INVALID&&
          v::construction_place(c,owner,mill,7,7,&site)==v::CONSTRUCTION_PLACEMENT&&!site.generation,
          "reject unauthorized/free/deposit-covered sites");
    check(v::construction_place(c,owner,mill,3,-1,&site)==v::CONSTRUCTION_OK&&
          !building(world,site)->finished&&v::world_alive(world,site)&&!e::ecs_has(world.ecs,site,world.health)&&
          qty(stock,site,wood)==0&&qty(stock,site,ore)==0,
          "actual empty unfinished site");
    e::EcsEntity rejected{};
    check(v::construction_remaining(c)==0 &&
          v::construction_place(c,owner,mill,-1,4,&rejected)==v::CONSTRUCTION_LIMIT && !rejected.generation,
          "placement budget is authoritative, rejected previous attempts did not spend it");
    check(v::construction_assign(c,owner,worker,site)==v::CONSTRUCTION_INSUFFICIENT&&
          v::logistics_recipe_start(log,owner,site,0)!=v::LOGISTICS_OK,"no labor or production without materials/finish");
    check(v::construction_deliver(c,owner,worker,site,{wood,1})==v::CONSTRUCTION_BLOCKED,
          "no remote delivery");
    check(v::logistics_assign(log,owner,worker,v::logistics_deposit_entity(log,0),hq)==v::LOGISTICS_OK,
          "existing physical gather order before invalid build click");
    v::LogisticsTask preceding{},after{};
    check(v::logistics_task(log,worker,&preceding)&&
          v::construction_assign(c,owner,worker,site,true)==v::CONSTRUCTION_INSUFFICIENT&&
          v::logistics_task(log,worker,&after)&&after.route.generation==preceding.route.generation&&
          after.route.index==preceding.route.index,"rejected replacement preserves real gather route");
    check(v::logistics_cancel(log,owner,worker)==v::LOGISTICS_OK,"cancel subsequent fixture gather");
    haul(actors,log,c,owner,worker,hq,site,{wood,4});
    check(qty(stock,hq,wood)==6&&qty(stock,site,wood)==4&&!building(world,site)->finished,"physical wood, no auto finish");
    haul(actors,log,c,owner,worker,hq,site,{ore,2});
    check(qty(stock,hq,ore)==8&&qty(stock,site,ore)==2,"physical ore");
    check(v::actors_move(actors,owner,&worker,1,-5,-1)==v::ACTORS_OK,"worker leaves site");
    for(unsigned i=0;i<100&&movement(world,worker)!=v::MOVE_ARRIVED;++i)tick(actors,log,c,200000000);
    check(movement(world,worker)==v::MOVE_ARRIVED&&position(world,worker).x==-5,"actual away worker");
    check(v::construction_assign(c,owner,worker,site)==v::CONSTRUCTION_OK&&job(c,site).phase==v::CONSTRUCTION_TO_SITE,
          "assign owned construction worker, route to site");
    tick(actors,log,c,200000000);
    check(job(c,site).elapsed_ns==0&&!building(world,site)->finished,"travel not labor");
    // A real actor temporarily blocks the sole reserved access after the
    // worker has already committed. Do not pause construction on its first
    // blocked movement tick; the blocker receives an actual clearing order.
    e::EcsEntity blocker{};const v::ActorSpawn blocking{owner,0,1,-1};
    check(v::actors_spawn(actors,&blocking,1,&blocker)==v::ACTORS_OK,"temporary construction access blocker");
    bool blocked_tick=false;
    for(unsigned i=0;i<80&&job(c,site).phase==v::CONSTRUCTION_TO_SITE;++i){
        tick(actors,log,c,200000000);
        if(movement(world,worker)==v::MOVE_BLOCKED){blocked_tick=true;break;}
    }
    check(blocked_tick&&job(c,site).phase==v::CONSTRUCTION_TO_SITE,"transient physical access blockage keeps construction route");
    check(v::actors_move(actors,owner,&blocker,1,1,5)==v::ACTORS_OK,"blocker physically clears access");
    for(unsigned i=0;i<100&&job(c,site).phase==v::CONSTRUCTION_TO_SITE;++i)tick(actors,log,c,200000000);
    check(job(c,site).phase==v::CONSTRUCTION_WORKING&&job(c,site).elapsed_ns==0,"arrival interval not work");
    tick(actors,log,c,400000000);
    check(job(c,site).elapsed_ns==400000000&&qty(stock,site,wood)==4&&qty(stock,site,ore)==2,
          "partial work retains original materials");
    check(v::construction_cancel(c,owner,site)==v::CONSTRUCTION_OK&&job(c,site).elapsed_ns==400000000&&
          job(c,site).phase==v::CONSTRUCTION_PAUSED,"cancel keeps physical stock and progress");
    check(v::construction_assign(c,owner,worker,site)==v::CONSTRUCTION_OK,"resume on site");
    // Simulate an authorized worker physically taking one stored unit at the
    // access point. No partial consumption on the following failed work tick.
    check(v::inventory_transfer(stock,owner,site,worker,{ore,1})==v::INVENTORY_OK,"withdraw one input");
    tick(actors,log,c,600000000);
    check(job(c,site).phase==v::CONSTRUCTION_PAUSED&&job(c,site).status==v::CONSTRUCTION_INSUFFICIENT&&
          job(c,site).elapsed_ns==400000000&&!building(world,site)->finished&&qty(stock,site,wood)==4&&
          qty(stock,site,ore)==1&&qty(stock,worker,ore)==1,"missing material pauses atomically");
    check(v::construction_deliver(c,owner,worker,site,{ore,1})==v::CONSTRUCTION_OK&&
          v::construction_assign(c,owner,worker,site)==v::CONSTRUCTION_OK,"restore actual input");
    tick(actors,log,c,599999999);
    check(!building(world,site)->finished&&job(c,site).elapsed_ns==999999999,"duration exact");
    tick(actors,log,c,1);
    check(building(world,site)->finished&&job(c,site).phase==v::CONSTRUCTION_COMPLETE&&
          job(c,site).elapsed_ns==1000000000&&!job(c,site).worker.generation&&
          qty(stock,site,wood)==1&&qty(stock,site,ore)==0,"consume all required inputs once, preserve extra stock");
    check(v::logistics_recipe_start(log,owner,site,0)==v::LOGISTICS_OK,"finished workshop can produce");
    tick(actors,log,c,1000000000);
    check(qty(stock,site,wood)==0&&qty(stock,site,board)==1&&v::inventory_integrity(stock),"real recipe after construction");
    v::construction_destroy(c);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&world);
    v::economy_definitions_destroy(&defs);
    check(a::asset_release(server,handle)==a::ASSET_OK&&!a::asset_stats(server).payload_bytes,"asset reclaim");
    a::asset_server_destroy(server);v::content_destroy(&content_data);
    puts("Construction: real hauled materials, unfinished production gate, timed labor, pause/restore, atomic completion passed.");
}
