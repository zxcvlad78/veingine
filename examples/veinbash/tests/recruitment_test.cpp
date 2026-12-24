#include "simulation/economy/recruitment.hpp"
#include "simulation/economy/recruitment_checkpoint.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/actors/movement_checkpoint.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/entity.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/assets/server.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace a=veingine::assets;
namespace s=veingine::scene;
static void check(bool valid,const char *label,const char *error=""){
    if(!valid){fprintf(stderr,"Recruitment: %s (%s)\n",label,error);exit(1);}
}
constexpr char content[]=R"LUA(
local costs={} for i=1,144 do costs[i]=1 end
return {version=3,prefabs={{id='wood',components={identity={name='Wood'},item_mass={unit_mass=2}}},
{id='ore',components={identity={name='Ore'},item_mass={unit_mass=3}}},
{id='board',components={identity={name='Board'},item_mass={unit_mass=1}}},
{id='metal',components={identity={name='Metal'},item_mass={unit_mass=3}}},
{id='axe',components={identity={name='Axe'},item_mass={unit_mass=3}}},
{id='pick',components={identity={name='Pick'},item_mass={unit_mass=9}}},
{id='worker',components={inventory_capacity={units=8,mass_kg=10},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=100},motion={speed=2,radius=.35},appearance={race='human',scale_min=.9,scale_max=1.1}}},
{id='hall',components={inventory_capacity={units=100,mass_kg=300},interaction_access={offset_x=2,offset_z=0,range=.4},identity={name='Hall'},mesh={key='hall.mesh'},footprint={width=2,depth=2}}},
{id='mill',components={inventory_capacity={units=20,mass_kg=60},interaction_access={offset_x=-2,offset_z=0,range=.4},identity={name='Mill'},mesh={key='mill.mesh'},health={hp=100},footprint={width=2,depth=2}}}},
 map={columns=12,rows=12,cell_size=2,costs=costs,starts={{id='start',building='hall',x=-7,z=-1}}}}
)LUA";
constexpr char economy[]=R"LUA(
local cost={{resource='wood',quantity=2},{resource='board',quantity=1}}
return {version=2,
 equipment_layouts={{prefab='worker',slots={{id='held',items={'axe','pick'},initial='axe'}}}},
 construction_plans={{prefab='mill',
             construction={duration_ns=1000000000,inputs={{resource='wood',quantity=1}}}}},
 deposits={{id='forest',resource='wood',required_tool='axe',x=-1,z=3,interact_range=.4,quantity=10,work_ns=100000000}},
 recipes={{id='cut',building='hall',duration_ns=100000000,inputs={{resource='wood',quantity=1}},outputs={{resource='board',quantity=2}}},
          {id='smelt',building='hall',duration_ns=100000000,inputs={{resource='ore',quantity=1}},outputs={{resource='metal',quantity=1}}},
          {id='axe',building='hall',duration_ns=100000000,inputs={{resource='board',quantity=1},{resource='metal',quantity=1}},outputs={{resource='axe',quantity=1}}},
          {id='pick',building='hall',duration_ns=100000000,inputs={{resource='board',quantity=1},{resource='metal',quantity=1}},outputs={{resource='pick',quantity=1}}}},
 recruitments={{id='recruit',building='hall',actor='worker',duration_ns=1000000000,inputs=cost},
               {id='train',building='mill',actor='worker',duration_ns=2000000000,inputs=cost}}}
)LUA";
constexpr v::ContentLimits limits{4096,1<<20,4<<20,1<<16,1000000};
static uint64_t qty(const v::InventoryLedger *l,e::EcsEntity c,uint32_t resource){
    uint64_t n{};check(v::inventory_quantity(l,c,resource,&n),"quantity");return n;
}
static v::RecruitmentTask task(const v::Recruitment *r,e::EcsEntity facility){
    v::RecruitmentTask t{};check(v::recruitment_task(r,facility,&t),"task state");return t;
}
static void run_recipe(v::Logistics *log,e::EcsEntity owner,e::EcsEntity facility,uint32_t recipe){
    check(v::logistics_recipe_start(log,owner,facility,recipe)==v::LOGISTICS_OK&&
          v::logistics_tick(log,100000000),"real recipe work");
    v::RecipeTask t{};check(v::logistics_recipe_task(log,facility,&t)&&t.phase==v::RECIPE_COMPLETE,"recipe completion");
}
static void relocate(v::Actors *actors,const v::World &w,e::EcsEntity owner,e::EcsEntity actor,float x,float z){
    check(v::actors_move(actors,owner,&actor,1,x,z)==v::ACTORS_OK,"move worker away from entrance");
    for(unsigned i=0;i<100;++i){
        check(v::actors_tick(actors,.1f),"actor tick");
        const auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs,actor,w.movement));
        if(move&&move->state==v::MOVE_ARRIVED)return;
    }
    check(false,"actor reached separate cell");
}
static void checkpoint(v::Content &c,const v::EconomyDefinitions &defs,uint32_t hall,uint32_t worker,uint32_t wood,uint32_t board,bool waiting){
    struct Runtime {v::World w{};v::Actors *actors{};v::Logistics *log{};v::Recruitment *recruit{};e::EcsEntity owner{},hq{},blocker{};} runs[2]{};
    for(unsigned side=0;side<2;++side){
        auto &f=runs[side];check(v::world_create(&f.w,&c,{{32,32,32},1<<20,1<<20}),"checkpoint world");
        if(side){e::EcsEntity dummy{};check(e::ecs_spawn(f.w.ecs,{},&dummy)==e::ECS_OK,"shift candidate handles");}
        f.actors=v::actors_create(&f.w,{4,8,1<<20,64});f.log=v::logistics_create(&f.w,f.actors,&defs,{32,8,1<<20});
        f.recruit=v::recruitment_create(&f.w,f.actors,f.log,&defs);check(f.actors&&f.log&&f.recruit,"checkpoint recruitment runtime");
        check(v::world_add_player(&f.w,hall,&f.owner)==e::ECS_OK&&
              v::world_place_headquarters(&f.w,f.owner,-7,-1,&f.hq)==v::PLACEMENT_OK&&
              v::logistics_register_building(f.log,f.hq)==v::INVENTORY_OK,"checkpoint HQ");
        if(waiting){
            const v::ActorSpawn spawn{f.owner,worker,-5,-1};
            check(v::actors_spawn(f.actors,&spawn,1,&f.blocker)==v::ACTORS_OK&&
                  (side?v::logistics_checkpoint_attach_inventory(f.log,f.blocker):v::logistics_register_actor(f.log,f.blocker))==v::INVENTORY_OK,"real access blocker");
        }
        if(!side){
            check(v::inventory_seed(v::logistics_inventory(f.log),f.owner,f.hq,{wood,2})==v::INVENTORY_OK&&
                  v::inventory_seed(v::logistics_inventory(f.log),f.owner,f.hq,{board,1})==v::INVENTORY_OK,"actual training materials");
            v::logistics_finish_bootstrap(f.log);
        }
    }
    auto &a=runs[0],&b=runs[1];check(a.hq!=b.hq&&v::world_identity(a.w,a.hq)==v::world_identity(b.w,b.hq),"different local facility handles");
    check(v::recruitment_start(a.recruit,a.owner,a.hq,0)==v::RECRUITMENT_OK&&
          v::recruitment_tick(a.recruit,waiting?1000000000:400000000),"actual source training");
    check(task(a.recruit,a.hq).phase==(waiting?v::RECRUITMENT_WAITING:v::RECRUITMENT_TRAINING),"source correct phase");
    v::InventoryCheckpointRow stock[32]{};v::MovementCheckpointRow movement[8]{};v::RecruitmentCheckpointRow rows[4]{};
    uint32_t sc{},mc{},rc{},tc{},recipe_count{};uint64_t serial{},saved_tick{};
    check(v::inventory_checkpoint_collect(v::logistics_inventory(a.log),a.w,stock,32,&sc)&&
          v::movement_checkpoint_collect(a.actors,movement,8,&mc,&serial)&&
          v::logistics_checkpoint_collect(a.log,nullptr,0,&tc,nullptr,0,&recipe_count,&saved_tick)&&
          v::recruitment_checkpoint_collect(a.recruit,rows,4,&rc)&&rc==1,"actual training checkpoint");
    uint8_t bytes[1024]{};size_t wire{};v::RecruitmentCheckpointRow decoded{};
    check(veingine::schema::schema_wire_size(v::recruitment_checkpoint_schema,&wire)&&wire<=sizeof(bytes)&&
          veingine::schema::schema_wire_encode(v::recruitment_checkpoint_schema,rows,bytes,wire)&&
          veingine::schema::schema_wire_decode(v::recruitment_checkpoint_schema,bytes,wire,&decoded),"canonical training wire");
    rows[0]=decoded;
    check(v::inventory_checkpoint_restore(v::logistics_inventory(b.log),b.w,stock,sc,1<<20)&&
          v::movement_checkpoint_restore(b.actors,movement,mc,serial,1<<20)&&
          v::logistics_checkpoint_restore(b.log,nullptr,0,nullptr,0,saved_tick,1<<20),"candidate prerequisites");
    auto bad=rows[0];strcpy(bad.recruitment,"unknown");v::RecruitmentTask absent{};
    check(!v::recruitment_checkpoint_restore(b.recruit,&bad,1,1<<20)&&!v::recruitment_task(b.recruit,b.hq,&absent),"unknown authored option rejects whole candidate");
    bad=rows[0];bad.elapsed_ns=UINT64_MAX;
    check(!v::recruitment_checkpoint_restore(b.recruit,&bad,1,1<<20)&&!v::recruitment_task(b.recruit,b.hq,&absent),"invalid elapsed rejected");
    check(v::recruitment_checkpoint_restore(b.recruit,rows,rc,1<<20),"restore actual training task");
    if(waiting){
        check(v::recruitment_tick(a.recruit,1000000000)&&v::recruitment_tick(b.recruit,1000000000)&&
              task(b.recruit,b.hq).phase==v::RECRUITMENT_WAITING&&qty(v::logistics_inventory(b.log),b.hq,wood)==2,"waiting does not spawn or consume");
        relocate(a.actors,a.w,a.owner,a.blocker,-3,-5);relocate(b.actors,b.w,b.owner,b.blocker,-3,-5);
        check(v::recruitment_start(a.recruit,a.owner,a.hq,0)==v::RECRUITMENT_OK&&
              v::recruitment_start(b.recruit,b.owner,b.hq,0)==v::RECRUITMENT_OK,"resume previously completed work at newly free access");
    }else{
        check(v::recruitment_tick(a.recruit,500000000)&&v::recruitment_tick(b.recruit,500000000)&&
              task(b.recruit,b.hq).elapsed_ns==900000000&&qty(v::logistics_inventory(b.log),b.hq,wood)==2,"partial time and no premature material charge");
    }
    const uint64_t dt=waiting?1:100000000;
    check(v::recruitment_tick(a.recruit,dt)&&v::recruitment_tick(b.recruit,dt),"actual training completes");
    const auto ta=task(a.recruit,a.hq),tb=task(b.recruit,b.hq);
    check(ta.phase==v::RECRUITMENT_COMPLETE&&tb.phase==ta.phase&&tb.spawned!=ta.spawned&&
          v::world_identity(a.w,ta.spawned)==v::world_identity(b.w,tb.spawned)&&
          v::world_prefab(b.w,tb.spawned)==c.actors[worker]&&qty(v::logistics_inventory(b.log),b.hq,wood)==0&&
          qty(v::logistics_inventory(b.log),b.hq,board)==0,"exact newborn identity and single consumption");
    v::InventoryTotals totals{};check(v::inventory_totals(v::logistics_inventory(b.log),tb.spawned,&totals)&&!totals.units,"newborn actual empty inventory");
    check(v::recruitment_checkpoint_collect(b.recruit,rows,4,&rc)&&rc==1&&rows[0].spawned==v::world_identity(b.w,tb.spawned)&&
          v::recruitment_tick(b.recruit,UINT64_MAX)&&task(b.recruit,b.hq).spawned==tb.spawned,"committed spawn recorded; no repeated tick spawn");
    if(!waiting){
        Runtime final{};check(v::world_create(&final.w,&c,{{32,32,32},1<<20,1<<20}),"completed checkpoint candidate");
        e::EcsEntity dummy{};check(e::ecs_spawn(final.w.ecs,{},&dummy)==e::ECS_OK,"shift completed candidate handles");
        final.actors=v::actors_create(&final.w,{4,8,1<<20,64});final.log=v::logistics_create(&final.w,final.actors,&defs,{32,8,1<<20});
        final.recruit=v::recruitment_create(&final.w,final.actors,final.log,&defs);
        check(final.actors&&final.log&&final.recruit&&v::world_add_player(&final.w,hall,&final.owner)==e::ECS_OK&&
              v::world_place_headquarters(&final.w,final.owner,-7,-1,&final.hq)==v::PLACEMENT_OK&&
              v::logistics_register_building(final.log,final.hq)==v::INVENTORY_OK,"completed candidate HQ");
        const auto *tr=static_cast<const s::Transform *>(e::ecs_get_const(b.w.ecs,tb.spawned,b.w.scene.local));
        const auto *appearance=static_cast<const v::IndividualAppearance *>(e::ecs_get_const(b.w.ecs,tb.spawned,b.w.appearance));
        e::EcsEntity newborn{};check(tr&&appearance,"actual newborn persistent fields");
        const v::ActorSpawn spawn{final.owner,worker,tr->translation.x,tr->translation.z,tr->scale.x,appearance->appearance_seed,appearance->appearance_code};
        check(v::actors_spawn(final.actors,&spawn,1,&newborn)==v::ACTORS_OK&&
              v::logistics_checkpoint_attach_inventory(final.log,newborn)==v::INVENTORY_OK&&
              v::world_identity(final.w,newborn)==rows[0].spawned,"existing newborn recreated from stable ECS composition");
        check(v::inventory_checkpoint_collect(v::logistics_inventory(b.log),b.w,stock,32,&sc)&&
              v::movement_checkpoint_collect(b.actors,movement,8,&mc,&serial)&&
              v::inventory_checkpoint_restore(v::logistics_inventory(final.log),final.w,stock,sc,1<<20)&&
              v::movement_checkpoint_restore(final.actors,movement,mc,serial,1<<20)&&
              v::logistics_checkpoint_restore(final.log,nullptr,0,nullptr,0,saved_tick,1<<20),"completed candidate prerequisites");
        bad=rows[0];bad.spawned=v::world_identity(final.w,final.owner);
        check(!v::recruitment_checkpoint_restore(final.recruit,&bad,1,1<<20)&&!v::recruitment_task(final.recruit,final.hq,&absent),"invalid committed actor reference refused");
        check(v::recruitment_checkpoint_restore(final.recruit,rows,rc,1<<20)&&
              task(final.recruit,final.hq).spawned==newborn&&v::recruitment_tick(final.recruit,1000000000)&&
              task(final.recruit,final.hq).spawned==newborn&&v::actors_stats(final.actors).actors==1&&
              qty(v::logistics_inventory(final.log),final.hq,wood)==0,"completed checkpoint binds existing newborn, never replay spawn or charge");
        v::recruitment_destroy(final.recruit);v::logistics_destroy(final.log);v::actors_destroy(final.actors);v::world_destroy(&final.w);
    }
    for(auto &f:runs){v::recruitment_destroy(f.recruit);v::logistics_destroy(f.log);v::actors_destroy(f.actors);v::world_destroy(&f.w);}
}
int main(){
    v::Content c{};char error[512]{};
    check(v::content_load(&c,content,strlen(content),limits,error,sizeof(error)),"content",error);
    auto *server=a::asset_server_create({nullptr,8,2,2,1,128,limits.max_source_bytes,limits.max_host_bytes*4,4096});
    a::AssetTypeId type{};a::AssetHandle handle{};a::AssetInfo info{};
    check(server&&a::asset_register(server,v::economy_content_asset_loader(&limits),&type)==a::ASSET_OK&&
          a::asset_request_memory(server,type,"recruitment.lua",0,economy,strlen(economy),&handle)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,handle,&info,5000)&&info.state==a::ASSET_READY,"economy asset");
    const auto *raw=a::asset_get(server,a::TypedAssetHandle<v::EconomyContent>{handle,type});
    v::EconomyDefinitions defs{};
    check(raw&&v::economy_resolve(*raw,c,&defs,limits.max_host_bytes,error,sizeof(error)),"resolve",error);
    uint32_t hall{},mill{},wood{},ore{},board{},metal{},axe{},pick{},worker{};
    check(v::content_find_building(c,"hall",&hall)&&v::content_find_building(c,"mill",&mill)&&
          v::content_find_actor(c,"worker",&worker)&&v::content_find_resource(c,"wood",&wood)&&
          v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"metal",&metal)&&
          v::content_find_resource(c,"board",&board)&&v::content_find_resource(c,"axe",&axe)&&
          v::content_find_resource(c,"pick",&pick),"resolved keys");
    checkpoint(c,defs,hall,worker,wood,board,false);checkpoint(c,defs,hall,worker,wood,board,true);
    check(defs.recruitment_count==2&&defs.recruitments[0].actor==worker&&defs.recruitments[0].building==hall&&
          defs.recruitments[0].input_count==2&&defs.recruitments[0].inputs[0].resource==board&&
          defs.recruitments[0].inputs[1].resource==wood&&defs.recruitments[1].building==mill,"sorted recruitment definitions");
    uint32_t cut=UINT32_MAX,smelt=UINT32_MAX,craft_axe=UINT32_MAX,craft_pick=UINT32_MAX;
    for(uint32_t i=0;i<defs.recipe_count;++i){
        const auto res=defs.recipes[i].outputs[0].resource;
        if(res==board)cut=i;
        else if(res==metal)smelt=i;
        else if(res==axe)craft_axe=i;
        else if(res==pick)craft_pick=i;
    }
    check(cut!=UINT32_MAX&&smelt!=UINT32_MAX&&craft_axe!=UINT32_MAX&&craft_pick!=UINT32_MAX,"recipe references");
    v::World w{};check(v::world_create(&w,&c,{{32,32,32},1<<20}),"world");
    v::ActorRuntimeConfig body_cfg{2,8,1<<20,64};body_cfg.max_bodies=3;
    auto *actors=v::actors_create(&w,body_cfg);
    auto *log=v::logistics_create(&w,actors,&defs,{32,8,1<<20});
    auto *recruit=v::recruitment_create(&w,actors,log,&defs);
    check(actors&&log&&recruit,"runtime");
    auto *stock=v::logistics_inventory(log);e::EcsEntity owner{},enemy{},hq{},site{},blocker{};
    check(v::world_add_player(&w,hall,&owner)==e::ECS_OK&&v::world_add_player(&w,hall,&enemy)==e::ECS_OK&&
          v::world_place_headquarters(&w,owner,-7,-1,&hq)==v::PLACEMENT_OK&&
          v::logistics_register_building(log,hq)==v::INVENTORY_OK&&
          v::world_place_building(&w,owner,mill,5,-5,&site)==v::PLACEMENT_OK&&
          v::logistics_register_building(log,site)==v::INVENTORY_OK,"owned facilities");
    const v::ActorSpawn initial{owner,worker,-5,-1};
    check(v::actors_spawn(actors,&initial,1,&blocker)==v::ACTORS_OK&&v::logistics_register_actor(log,blocker)==v::INVENTORY_OK,
          "bootstrap actor occupies actual access");
    check(v::inventory_seed(stock,owner,hq,{wood,20})==v::INVENTORY_OK&&
          v::inventory_seed(stock,owner,hq,{ore,5})==v::INVENTORY_OK,"bootstrap raw materials only");
    v::logistics_finish_bootstrap(log);
    check(v::recruitment_start(recruit,enemy,hq,0)==v::RECRUITMENT_OWNER&&
          v::recruitment_start(recruit,owner,site,1)==v::RECRUITMENT_BLOCKED&&
          v::recruitment_start(recruit,owner,hq,1)==v::RECRUITMENT_INVALID&&
          v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_INSUFFICIENT,"reject wrong owner/facility/unfinished or missing stock");
    run_recipe(log,owner,hq,cut);run_recipe(log,owner,hq,smelt);run_recipe(log,owner,hq,craft_axe);
    check(qty(stock,hq,axe)==1&&qty(stock,hq,board)==1,"actual crafted tool from processed raw inputs");
    // Training and another recipe compete for real stock; no reservation or
    // duplicated supplies. Missing inputs pause and cannot create actors.
    check(v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,400000000),"begin training");
    check(task(recruit,hq).elapsed_ns==400000000&&qty(stock,hq,board)==1&&
          v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_BUSY,"work time, no early charge or replacement");
    run_recipe(log,owner,hq,smelt);run_recipe(log,owner,hq,craft_pick);
    check(v::recruitment_tick(recruit,600000000)&&task(recruit,hq).status==v::RECRUITMENT_INSUFFICIENT&&
          task(recruit,hq).phase==v::RECRUITMENT_WAITING&&task(recruit,hq).elapsed_ns==400000000&&
          v::actors_stats(actors).actors==1,"stock withdrawn by recipe pauses training without spawning");
    check(v::recruitment_cancel(recruit,enemy,hq)==v::RECRUITMENT_OWNER&&
          v::recruitment_cancel(recruit,owner,hq)==v::RECRUITMENT_OK,"cancel ownership");
    v::RecruitmentTask absent{};check(!v::recruitment_task(recruit,hq,&absent),"cancel removes task");
    run_recipe(log,owner,hq,cut);
    const uint64_t material_wood=qty(stock,hq,wood),material_board=qty(stock,hq,board);
    check(v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,999999999)&&
          task(recruit,hq).phase==v::RECRUITMENT_TRAINING&&v::actors_stats(actors).actors==1,
          "exact duration before spawn");
    check(v::recruitment_tick(recruit,1)&&task(recruit,hq).phase==v::RECRUITMENT_WAITING&&
          task(recruit,hq).elapsed_ns==1000000000&&task(recruit,hq).status==v::RECRUITMENT_BLOCKED&&
          qty(stock,hq,wood)==material_wood&&qty(stock,hq,board)==material_board,"blocked access costs zero");
    check(v::recruitment_tick(recruit,UINT64_MAX)&&v::actors_stats(actors).actors==1,"no repeated spawn while waiting");
    relocate(actors,w,owner,blocker,-3,-5);
    check(v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,1),"retry completed work at freed access");
    const auto trained=task(recruit,hq);e::EcsEntity actor=trained.spawned;
    check(trained.phase==v::RECRUITMENT_COMPLETE&&actor.generation&&e::ecs_alive(w.ecs,actor)&&
          v::actors_stats(actors).actors==2&&qty(stock,hq,wood)==material_wood-2&&qty(stock,hq,board)==material_board-1,
          "spawn and consume once");
    v::ActorView state_data{};const auto *state=v::world_actor_view(w,actor,&state_data);
    const auto *tr=static_cast<const s::Transform *>(e::ecs_get_const(w.ecs,actor,w.scene.local));
    v::InventoryTotals totals{};
    check(state&&state->owner.index==owner.index&&state->owner.generation==owner.generation&&state->definition==worker&&
          tr&&tr->translation.x==-5&&tr->translation.z==-1&&v::inventory_totals(stock,actor,&totals)&&
          totals.units==0&&totals.equipped_slots==0,"physical ECS newborn has no magical tools");
    const auto deposit=v::logistics_deposit_entity(log,0);
    check(v::logistics_assign(log,owner,actor,deposit,hq)==v::LOGISTICS_TOOL&&
          v::logistics_equip_slot_from_storage(log,enemy,actor,hq,0,axe)==v::INVENTORY_OWNER&&
          v::logistics_equip_slot_from_storage(log,owner,blocker,hq,0,pick)==v::INVENTORY_INVALID&&
          v::logistics_equip_slot_from_storage(log,owner,actor,hq,0,wood)==v::INVENTORY_TOOL,"no remote/unauthorized/invalid equipment or mining");
    // A real paused haul already loaded the last crafted tool into the
    // newborn inventory. The tool is still reserved cargo until the owner
    // explicitly cancels the order, even while the actor is stationary.
    check(v::logistics_haul(log,owner,actor,hq,site,{axe,1})==v::LOGISTICS_OK&&
          v::logistics_tick(log,100000000)&&qty(stock,hq,axe)==0&&qty(stock,actor,axe)==1&&
          v::actors_stop(actors,owner,&actor,1)==v::ACTORS_OK&&v::logistics_tick(log,100000000),
          "loaded haul interrupted while still at source access");
    v::LogisticsTask paused{};
    check(v::logistics_task(log,actor,&paused)&&paused.phase==v::LOGISTICS_PAUSED&&paused.loaded==1&&
          v::logistics_equip_slot_from_storage(log,owner,actor,hq,0,axe)==v::INVENTORY_INVALID&&
          v::inventory_totals(stock,actor,&totals)&&totals.equipped_slots==0&&
          qty(stock,hq,axe)==0&&qty(stock,actor,axe)==1,"paused loaded haul cannot equip its reserved cargo");
    check(v::logistics_cancel(log,owner,actor)==v::LOGISTICS_OK&&
          v::inventory_transfer(stock,owner,actor,hq,{axe,1})==v::INVENTORY_OK,
          "cancel releases order accounting and return tool at actual storage access");
    check(v::logistics_equip_slot_from_storage(log,owner,actor,hq,0,axe)==v::INVENTORY_OK&&
          qty(stock,hq,axe)==0&&qty(stock,actor,axe)==1&&v::inventory_totals(stock,actor,&totals)&&v::inventory_has_equipped(stock,actor,axe),
          "real purchased tool transferred and equipped");
    check(v::logistics_equip_slot_from_storage(log,owner,actor,hq,0,pick)==v::INVENTORY_CAPACITY&&
          qty(stock,hq,pick)==1&&qty(stock,actor,pick)==0&&v::inventory_totals(stock,actor,&totals)&&v::inventory_has_equipped(stock,actor,axe),
          "failed swap preserves prior equipment and both stocks");
    check(v::logistics_equip_slot_from_storage(log,owner,actor,hq,0,axe)==v::INVENTORY_OK&&qty(stock,actor,axe)==1,
          "already held tool equip does not duplicate stock");
    const auto before=qty(stock,hq,wood);
    check(v::logistics_assign(log,owner,actor,deposit,hq)==v::LOGISTICS_OK,"trained equipped actor earns real resource");
    for(unsigned i=0;i<400&&qty(stock,hq,wood)==before;++i)
        check(v::actors_tick(actors,.1f)&&v::logistics_tick(log,100000000),"gather/haul tick");
    check(qty(stock,hq,wood)>before,"new actor physically delivered wood");
    check(v::logistics_cancel(log,owner,actor)==v::LOGISTICS_OK,"stop work");
    run_recipe(log,owner,hq,cut);
    const auto capacity_wood=qty(stock,hq,wood),capacity_board=qty(stock,hq,board);
    check(v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,1000000000)&&
          task(recruit,hq).status==v::RECRUITMENT_LIMIT&&qty(stock,hq,wood)==capacity_wood&&
          qty(stock,hq,board)==capacity_board&&v::actors_stats(actors).actors==2&&v::inventory_integrity(stock),"actor limit costs nothing; inventory intact");
    const v::Health dead{0};
    check(e::ecs_set(w.ecs,blocker,w.health,&dead)==e::ECS_OK&&v::actors_retire_bodies(actors,&blocker,1,1)&&
          v::actors_stats(actors).actors==1&&v::actors_stats(actors).bodies==2&&v::inventory_has_equipped(stock,blocker,axe),
          "retained equipped corpse releases live actor quota");
    relocate(actors,w,owner,actor,-3,-5);
    check(v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,1000000000)&&
          task(recruit,hq).phase==v::RECRUITMENT_COMPLETE&&v::actors_stats(actors).actors==2&&v::actors_stats(actors).bodies==3&&
          qty(stock,hq,wood)==capacity_wood-2&&qty(stock,hq,board)==capacity_board-1,
          "actual next recruit pays only when dead actor released live quota");
    const auto third=task(recruit,hq).spawned;
    e::EcsComponent retained_mod{};
    check(e::ecs_register(w.ecs,{0,1,e::ECS_ARCHETYPE},&retained_mod)==e::ECS_OK&&
          e::ecs_require(w.ecs,retained_mod,w.motion)==e::ECS_OK&&
          e::ecs_add(w.ecs,third,retained_mod,nullptr)==e::ECS_OK,"arbitrary retained mod dependency");
    check(e::ecs_set(w.ecs,third,w.health,&dead)==e::ECS_OK&&v::actors_retire_bodies(actors,&third,1,2)&&
          v::actors_stats(actors).actors==1&&v::actors_stats(actors).bodies==3&&
          v::world_corpse(w,third)&&v::world_corpse(w,third)->retirement_pending&&
          !v::world_motion(w,third)&&e::ecs_has(w.ecs,third,w.motion)&&e::ecs_has(w.ecs,third,w.movement)&&
          e::ecs_has(w.ecs,third,retained_mod)&&v::actors_move(actors,owner,&third,1,-1,-1)==v::ACTORS_INVALID,
          "full body quota and custom retained dependency never deny death; old fields inert");
    run_recipe(log,owner,hq,cut);
    const auto full_wood=qty(stock,hq,wood),full_board=qty(stock,hq,board);
    check(v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,1000000000)&&
          task(recruit,hq).status==v::RECRUITMENT_LIMIT&&qty(stock,hq,wood)==full_wood&&qty(stock,hq,board)==full_board&&
          v::inventory_integrity(stock),"retained body limit rejects recruitment before paying");
    v::recruitment_destroy(recruit);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&w);
    // Two control-equivalent worlds: a two-term payment fails after the
    // private spawn because the ledger has one conversion scratch term. The
    // next successful one-term hire must receive exactly the same individual
    // seed/body/appearance as a run without the failed attempt.
    const v::EconomyRecruitment variants[]{defs.recruitments[0],
        {hall,worker,defs.recruitments[0].duration_ns,defs.recruitments[0].inputs,1}};
    auto constrained=defs;constrained.recruitments=variants;constrained.recruitment_count=2;
    const v::AppearanceOption choices[]{{"bald"},{"braid"},{"cropped"}};
    const v::AppearanceGroup groups[]{{"hair",choices,3}};
    const v::AppearanceLayout layouts[]{{"human",groups,1,3}};
    v::ActorView outcomes[2]{};float radii[2]{};
    for(uint32_t attempt=0;attempt<2;++attempt){
        check(v::world_create(&w,&c,{{32,32,32},1<<20}),"rollback world");
        v::ActorRuntimeConfig actor_cfg{1,2,1<<20,64};
        actor_cfg.appearances=layouts;actor_cfg.appearance_count=1;
        actors=v::actors_create(&w,actor_cfg);log=v::logistics_create(&w,actors,&constrained,{8,1,1<<20});
        recruit=v::recruitment_create(&w,actors,log,&constrained);stock=v::logistics_inventory(log);
        check(actors&&log&&recruit&&v::world_add_player(&w,hall,&owner)==e::ECS_OK&&
              v::world_place_headquarters(&w,owner,-7,-1,&hq)==v::PLACEMENT_OK&&
              v::logistics_register_building(log,hq)==v::INVENTORY_OK&&
              v::inventory_seed(stock,owner,hq,{wood,2})==v::INVENTORY_OK&&v::inventory_seed(stock,owner,hq,{board,1})==v::INVENTORY_OK,
              "rollback initial stock");
        v::RecruitmentTask unstarted{};
        check(!v::logistics_bootstrap_finished(log)&&v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_INVALID&&
              !v::recruitment_task(recruit,hq,&unstarted)&&qty(stock,hq,wood)==2&&qty(stock,hq,board)==1,
              "sufficient bootstrap materials cannot authorize runtime training before seal");
        v::logistics_finish_bootstrap(log);
        if(attempt){
            const auto entities=e::ecs_stats(w.ecs).entities;
            check(v::logistics_bootstrap_finished(log)&&v::recruitment_start(recruit,owner,hq,0)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,1000000000)&&
                  task(recruit,hq).status==v::RECRUITMENT_INVALID&&!task(recruit,hq).spawned.generation&&v::actors_stats(actors).actors==0&&
                  e::ecs_stats(w.ecs).entities==entities&&qty(stock,hq,wood)==2&&qty(stock,hq,board)==1&&v::inventory_integrity(stock),
                  "commit failure rolls back actor and stock");
        }
        check(v::recruitment_start(recruit,owner,hq,1)==v::RECRUITMENT_OK&&v::recruitment_tick(recruit,1000000000)&&
              task(recruit,hq).phase==v::RECRUITMENT_COMPLETE,"actual next one-term hire succeeds after rollback");
        const auto newborn=task(recruit,hq).spawned;
        check(v::world_actor_view(w,newborn,&outcomes[attempt])!=nullptr&&v::inventory_integrity(stock),"next actual actor and stock");
        radii[attempt]=v::actor_collision_radius(w,newborn);
        v::recruitment_destroy(recruit);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&w);
    }
    check(outcomes[0].appearance_seed==outcomes[1].appearance_seed&&outcomes[0].appearance_code==outcomes[1].appearance_code&&
          outcomes[0].body_scale==outcomes[1].body_scale&&radii[0]==radii[1]&&radii[0]>0,
          "failed recruitment does not advance individual appearance or physical radius");
    v::economy_definitions_destroy(&defs);check(a::asset_release(server,handle)==a::ASSET_OK,"release");
    a::asset_server_destroy(server);v::content_destroy(&c);
    puts("Recruitment/training, atomic equipment and physical work PASS");
}
