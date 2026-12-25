#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/match/match_save.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "veingine/assets/binary.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/actors/action_sample.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical timed ground FSM line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,16*12 do costs[i]=1 end
return {version=3,prefabs={
  {id='ore',components={item_mass={unit_mass=.5},cargo_visible={}}},
  {id='timber',components={item_mass={unit_mass=.5},cargo_visible={}}},
  {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=12,mass_kg=10},durability={current=100,maximum=100}}},
  {id='toolcase',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=2,mass_kg=1},durability={current=100,maximum=100}}},
  {id='worker',components={physical_inventory={},body_lift={max_kg=2},motion={speed=2,radius=.2},locomotion_profile={key='load'},vision={sight=8},health={hp=10}}},
  {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}},
  {id='site',components={footprint={width=1,depth=1},inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=16,rows=12,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-3.5,z=-3.5},{id='b',building='hall',x=3.5,z=3.5}},objects={{mesh='mine.mesh',x=-.5,z=1.5,yaw=0,scale=1,width=.4,depth=.4,harvest={resource='ore',required_tool='toolcase',quantity=4,work_ns=100000000,interact_range=1.6}}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={{prefab='worker',slots={{id='cargo',items={'ore','toolcase'},grip={units=2,mass_kg=1}},{id='tool',items={'toolcase','pack'},work={{resource='toolcase',slots={'cargo'},output_slot='cargo',release_forward_metres=.2,release_lateral_metres=-.1,release_yaw=1.57079632679,pickup_ns=200000000,pickup_recovery_ns=100000000},{resource='pack',slots={}}}},{id='z_backup',items={'toolcase'}}}}},
 deposits={},
 recipes={},construction_plans={{prefab='site',construction={duration_ns=1000000000,inputs={{resource='ore',quantity=2}}}}},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='worker',owner='alpha',x=-2,z=-3.5},{definition='worker',owner='beta',x=1.5,z=.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=64,max_archetypes=96,
 actor_limit=4,body_limit=8,corpse_loot_range=1.5,ground_item_reach=4,route_count=2,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=4,inventory_ground_stacks=1,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,
 initial_containers={{owner='alpha',resource='toolcase',count=2}},
 locomotion_budget_kib=64,locomotion_profiles={{id='load',load_curve={{load=0,speed=1},{load=1,speed=.25}}}}})
)LUA";
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key,const char *source=nullptr,size_t bytes=0){
    a::AssetHandle h{};a::AssetInfo info{};
    const auto rc=source?a::asset_request_memory(server,type,key,0,source,bytes,&h):a::asset_request(server,type,key,0,&h);
    if(rc!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Asset failure: %s\n",key);abort();}
    return h;
}
}
int main(int argc,char **argv){
    CHECK(argc==2);v::ContentLimits limits{128,1<<20,2<<20,65536,1000000};limits.physical_inventory_profile=true;
    v::Content c{};char error[512]{};CHECK(v::content_load(&c,scenario,sizeof(scenario)-1,limits,error,sizeof(error)));
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    const auto eh=request(assets,et,"grip-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"grip-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));
    CHECK(raw&&cfg&&weather&&cfg->initial_instance_count==1);
    auto *m=v::match_create(&c,raw,weather,*cfg,{1<<20},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);auto actor=m->initial_entities[0],owner=m->players[0].entity;
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,owner,m->world.player));CHECK(player);auto hq=player->headquarters;
    uint32_t ore{},tool{};CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"toolcase",&tool));
    auto mine=v::logistics_deposit_entity(m->logistics,0);
    auto beta=m->players[1].entity,receiver=veinbash_test::subject(*m,"worker",1);
    CHECK(receiver.generation&&v::world_placed_footprint(m->world,mine)->active&&veinbash_test::reach_storage(*m,actor,hq));
    v::ItemInstanceView kit[2]{};uint32_t count{};CHECK(v::inventory_read_instances(stock,owner,hq,kit,2,&count)&&count==2);
    const auto exact=kit[0].entity,backup=kit[1].entity;
    CHECK(v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,exact),1)==v::INVENTORY_OK&&
          v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,backup),2)==v::INVENTORY_OK);
    v::InventoryEndpoint grip{actor,0},other_grip{receiver,0};
    uint64_t remaining{},held{},bank{},foreign{};CHECK(v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==4&&
        v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==0&&v::inventory_stats(stock).used_ground_stacks==0);
    CHECK(!v::inventory_tool_usable(stock,actor,tool,true)&&v::match_order_can_issue(m,owner,actor,{v::ORDER_GATHER,mine,hq})&&
          veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    v::LogisticsTask task{};v::ActorActionObservation action{};v::LogisticsGroundAction ground_action{};
    v::GroundStackView ground{};
    char save_path[]="/tmp/veinbash-physical-fsm-save-XXXXXX";
    const int fd=mkstemp(save_path);const char sentinel[]="old save must survive";
    CHECK(fd>=0&&write(fd,sentinel,sizeof(sentinel))==sizeof(sentinel)&&close(fd)==0);
    const v::MatchSaveLimits save_budget{4<<20,4<<20,2048};
    constexpr uint64_t fingerprint=UINT64_C(0x891274543612);
    bool malformed_tested=false;
    const auto roundtrip=[&](bool expect_task=true){
        const auto ai=v::world_identity(m->world,actor),oi=v::world_identity(m->world,owner),hi=v::world_identity(m->world,hq);
        const auto mi=v::world_identity(m->world,mine),bi=v::world_identity(m->world,beta),ri=v::world_identity(m->world,receiver);
        const auto gi=v::world_identity(m->world,ground.entity);const auto old_token=ground.revision;
        const auto phase=task.phase;const auto elapsed=task.elapsed_ns;const auto old_tick=m->tick;
        v::OrderView old_order{};const bool had_order=v::orders_view(m->orders,actor,&old_order);
        uint64_t old_remaining{},old_held{},old_bank{},old_foreign{};
        if(!v::inventory_deposit_remaining(stock,mine,&old_remaining)||!v::inventory_endpoint_quantity(stock,grip,ore,&old_held)||
           !v::inventory_quantity(stock,hq,ore,&old_bank)||!v::inventory_endpoint_quantity(stock,other_grip,ore,&old_foreign))return false;
        if(expect_task&&!malformed_tested){
            if(v::match_save_file(*m,save_path,fingerprint,save_budget,true)!=v::MATCH_SAVE_IO)return false;
            FILE *old=fopen(save_path,"rb");char bytes[sizeof(sentinel)]{};
            if(!old)return false;
            const bool same=fread(bytes,1,sizeof(bytes),old)==sizeof(bytes)&&!memcmp(bytes,sentinel,sizeof(bytes))&&fgetc(old)==EOF;
            if(fclose(old)||!same)return false;
        }
        const auto rc=v::match_save_file(*m,save_path,fingerprint,save_budget);
        if(rc!=v::MATCH_SAVE_OK){fprintf(stderr,"active save phase %u: %s\n",unsigned(phase),v::match_save_status_name(rc));return false;}
        if(expect_task&&!malformed_tested){
            FILE *file=fopen(save_path,"rb");if(!file)return false;
            if(fseek(file,0,SEEK_END)){fclose(file);return false;}const auto bytes=ftell(file);
            if(bytes<48||fseek(file,0,SEEK_SET)){fclose(file);return false;}
            auto *original=static_cast<uint8_t *>(malloc(size_t(bytes))),*edit=static_cast<uint8_t *>(malloc(size_t(bytes)));
            bool ok=original&&edit&&fread(original,1,size_t(bytes),file)==size_t(bytes);
            if(fclose(file))ok=false;
            const auto read64=[](const uint8_t *p){return uint64_t(a::read_u32_le(p))|(uint64_t(a::read_u32_le(p+4))<<32);};
            size_t cursor=48,section=0,wire{};
            if(ok)ok=veingine::schema::schema_wire_size(v::physical_logistics_checkpoint_schema,&wire)&&a::read_u32_le(original+8)==3;
            for(uint32_t n=0;ok&&n<a::read_u32_le(original+12);++n){
                if(cursor+24>size_t(bytes)){ok=false;break;}
                const auto width=read64(original+cursor+16);
                if(width>size_t(bytes)-cursor-24){ok=false;break;}
                if(a::read_u32_le(original+cursor)==8){section=cursor;break;}cursor+=24+size_t(width);
            }
            if(ok)ok=section&&a::read_u32_le(original+section+4)==1&&read64(original+section+16)==wire;
            const auto write_file=[&](const uint8_t *data){
                FILE *out=fopen(save_path,"wb");if(!out)return false;const bool done=fwrite(data,1,size_t(bytes),out)==size_t(bytes);
                return fclose(out)==0&&done;
            };
            for(uint32_t kind=0;ok&&kind<3;++kind){
                memcpy(edit,original,size_t(bytes));auto *row=edit+section+24;v::LogisticsCheckpointRow value{};
                ok=veingine::schema::schema_wire_decode(v::physical_logistics_checkpoint_schema,row,wire,&value);
                if(kind==0)strcpy(value.grip_slot,"tool"); // not authored output grip
                else if(kind==1)value.tool_id=UINT64_MAX; // beyond issued native identity
                else value.owner=bi; // foreign owner, valid portable identity
                if(ok)ok=veingine::schema::schema_wire_encode(v::physical_logistics_checkpoint_schema,&value,row,wire);
                if(ok){a::write_u32_le(edit+36,a::crc32c(edit+48,size_t(bytes)-48));ok=write_file(edit);}
                auto *prev=m;
                if(ok)ok=v::match_load_file(&m,save_path,fingerprint,save_budget,&c,raw,weather,*cfg,{1<<20})==v::MATCH_SAVE_INVALID&&m==prev&&m->tick==old_tick;
            }
            if(original&&ok)ok=write_file(original);
            free(original);free(edit);if(!ok)return false;malformed_tested=true;
        }
        const auto lr=v::match_load_file(&m,save_path,fingerprint,save_budget,&c,raw,weather,*cfg,{1<<20});
        if(lr!=v::MATCH_SAVE_OK){fprintf(stderr,"active load phase %u: %s\n",unsigned(phase),v::match_save_status_name(lr));return false;}
        stock=v::logistics_inventory(m->logistics);actor=v::world_resolve_identity(m->world,ai);owner=v::world_resolve_identity(m->world,oi);
        hq=v::world_resolve_identity(m->world,hi);mine=v::world_resolve_identity(m->world,mi);
        beta=v::world_resolve_identity(m->world,bi);receiver=v::world_resolve_identity(m->world,ri);
        grip.container=actor;other_grip.container=receiver;
        if(gi){
            const auto entity=v::world_resolve_identity(m->world,gi);
            if(!entity.generation||!v::inventory_ground_stack_view(stock,entity,&ground)||ground.revision==old_token)return false;
        }else ground={};
        const bool has_task=v::logistics_task(m->logistics,actor,&task);
        v::OrderView next_order{};const bool has_order=v::orders_view(m->orders,actor,&next_order);
        if(had_order!=has_order||(had_order&&(old_order.active!=next_order.active||old_order.kind!=next_order.kind||
           old_order.pending!=next_order.pending||old_order.native_status!=next_order.native_status)))return false;
        return m->tick==old_tick&&has_task==expect_task&&(!expect_task||(task.phase==phase&&task.elapsed_ns==elapsed&&!task.commit.tick))&&
            v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==old_remaining&&
            v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==old_held&&
            v::inventory_quantity(stock,hq,ore,&bank)&&bank==old_bank&&
            v::inventory_endpoint_quantity(stock,other_grip,ore,&foreign)&&foreign==old_foreign&&v::inventory_integrity(stock);
    };
    bool work_observed=false;
    for(uint32_t t=0;t<4000;++t){
        CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task));
        if(task.phase==v::LOGISTICS_EXTRACTING&&task.elapsed_ns)break;
    }
    v::OrderView pending{};
    CHECK(v::match_issue(m,owner,&actor,1,{v::ORDER_MOVE,{},{},{},-1.5f,-1.5f},true).accepted==1&&
          v::orders_view(m->orders,actor,&pending)&&pending.active&&pending.kind==v::ORDER_GATHER&&pending.pending==1);
    CHECK(task.phase==v::LOGISTICS_EXTRACTING&&task.elapsed_ns<100000000&&roundtrip()&&
          veinbash_test::order(*m,actor,{v::ORDER_STOP})&&v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==4&&
          v::inventory_stats(stock).used_ground_stacks==0&&veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000;++t){
        CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task)&&v::inventory_deposit_remaining(stock,mine,&remaining)&&
              v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==0);
        if(task.phase==v::LOGISTICS_EXTRACTING){
            CHECK(remaining==4&&v::inventory_stats(stock).used_ground_stacks==0&&task.elapsed_ns<100000000);
            if(task.elapsed_ns)work_observed=true;
        }
        if(task.phase==v::LOGISTICS_PICKING_GROUND)break;
    }
    CHECK(work_observed&&task.phase==v::LOGISTICS_PICKING_GROUND&&remaining==3&&
          task.commit.kind==v::LOGISTICS_COMMIT_EXTRACT&&task.commit.amount==1&&
          v::actor_action_observe(m->world,actor,{},m->logistics,&m->economy,nullptr,m,&action)&&
          action.sample.kind==v::ACTOR_ACTION_EXTRACT&&action.sample.phase==1&&action.sample.flags==v::ACTOR_ACTION_COMMITTED&&
          v::logistics_ground_action(m->logistics,actor,&ground_action)&&ground_action.target.generation&&
          v::inventory_ground_stack_view(stock,ground_action.target,&ground)&&ground.amount.quantity==1);
    CHECK(roundtrip());
    const auto stolen=v::world_identity(m->world,ground.entity);uint64_t rev{};
    CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task)&&task.phase==v::LOGISTICS_PICKING_GROUND&&
          v::actor_action_observe(m->world,actor,{},m->logistics,&m->economy,nullptr,m,&action)&&
          action.sample.kind==v::ACTOR_ACTION_GROUND_PICKUP&&action.ground_target_valid&&action.target==ground.entity&&
          action.sample.phase>0&&action.sample.phase<2.f/3.f&&action.sample.flags==0&&action.ground_tool==tool&&action.ground_slot==ground_action.primary_slot&&action.ground_slot!=v::inventory_no_item&&fabsf(action.ground_contact_phase-2.f/3.f)<1e-5f&&
          action.ground_x==ground.x&&action.ground_z==ground.z&&v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==0);
    CHECK(roundtrip()&&task.elapsed_ns>0&&task.elapsed_ns<200000000);
    const auto token=ground.revision;
    CHECK(v::inventory_read_revision(stock,beta,receiver,&rev)&&v::match_visible(*m,beta,ground.x,ground.z)&&
          v::match_pickup_stack(m,beta,receiver,stolen,other_grip,1,token,rev)==v::INVENTORY_OK&&
          v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task)&&task.phase==v::LOGISTICS_PAUSED&&task.status==v::LOGISTICS_STALE&&roundtrip()&&
          !v::world_resolve_identity(m->world,stolen).generation&&v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==3&&
          v::inventory_endpoint_quantity(stock,other_grip,ore,&foreign)&&foreign==1);
    // Explicit retry starts new finite work; it never reconstructs stolen output.
    CHECK(v::match_retry_logistics(m,owner,actor)==v::LOGISTICS_OK);
    for(uint32_t t=0;t<4000;++t){CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task));if(task.phase==v::LOGISTICS_PICKING_GROUND)break;}
    CHECK(task.phase==v::LOGISTICS_PICKING_GROUND&&v::logistics_ground_action(m->logistics,actor,&ground_action)&&
          v::inventory_ground_stack_view(stock,ground_action.target,&ground)&&v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==2);
    const auto abandoned=v::world_identity(m->world,ground.entity);CHECK(abandoned&&abandoned!=stolen&&
          veinbash_test::order(*m,actor,{v::ORDER_STOP})&&v::inventory_ground_stack_view(stock,ground.entity,&ground)&&
          v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==0);
    // Ground budget is genuinely full with the abandoned stack. New Gather
    // pauses before source mutation; Stop preserves exact ownerless output.
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000;++t){CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task));if(task.phase==v::LOGISTICS_PAUSED)break;}
    CHECK(task.phase==v::LOGISTICS_PAUSED&&task.status==v::LOGISTICS_LIMIT&&v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==2&&
          v::inventory_ground_stack_view(stock,ground.entity,&ground)&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&
          v::inventory_read_revision(stock,owner,actor,&rev)&&v::match_pickup_stack(m,owner,actor,abandoned,grip,1,ground.revision,rev)==v::INVENTORY_OK);
    CHECK(!v::inventory_tool_usable(stock,actor,tool)&&v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==1&&
          veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000&&!bank;++t){
        CHECK(v::match_tick(m)&&v::inventory_quantity(stock,hq,ore,&bank)&&v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==2);
    }
    CHECK(bank==1); // loaded support returns to storage before any further extraction.
    bool saw_pickup=false,saw_contact=false,saw_recovery=false,saw_stop_after=false,saved_recovery=false,saved_return=false;
    for(uint32_t t=0;t<8000;++t){
        CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task)&&v::inventory_quantity(stock,hq,ore,&bank)&&
              v::inventory_endpoint_quantity(stock,grip,ore,&held)&&v::inventory_deposit_remaining(stock,mine,&remaining));
        CHECK(v::actor_action_observe(m->world,actor,{},m->logistics,&m->economy,nullptr,m,&action));
        if(action.sample.kind==v::ACTOR_ACTION_GROUND_PICKUP){
            CHECK(action.ground_target_valid&&action.sample.cargo==v::inventory_no_item);
            if(action.sample.flags&v::ACTOR_ACTION_COMMITTED){
                saw_contact=true;CHECK(!action.target.generation&&held==1&&fabsf(action.sample.phase-2.f/3.f)<1e-5f&&
                      task.phase==v::LOGISTICS_PICKUP_RECOVERING&&task.commit.kind==v::LOGISTICS_COMMIT_PICKUP&&v::inventory_stats(stock).used_ground_stacks==0);
                if(!saved_recovery){
                    CHECK(roundtrip()&&v::actor_action_observe(m->world,actor,{},m->logistics,&m->economy,nullptr,m,&action)&&
                          action.sample.kind==v::ACTOR_ACTION_GROUND_PICKUP&&!action.target.generation&&
                          !(action.sample.flags&v::ACTOR_ACTION_COMMITTED)&&action.ground_target_valid);
                    saved_recovery=true;
                }
                if(!remaining){
                    // Stop after genuine pickup contact retains the held item,
                    // then a fresh Gather must unload despite a depleted source.
                    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&
                          v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==1&&
                          v::inventory_stats(stock).used_ground_stacks==0&&
                          v::match_order_can_issue(m,owner,actor,{v::ORDER_GATHER,mine,hq})&&
                          veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
                    saw_stop_after=true;
                }
            }else if(task.phase==v::LOGISTICS_PICKING_GROUND){
                saw_pickup=true;CHECK(action.target.generation&&held==0&&task.elapsed_ns<200000000&&action.sample.phase<2.f/3.f);
            }else if(task.phase==v::LOGISTICS_PICKUP_RECOVERING){
                saw_recovery=true;CHECK(!action.target.generation&&held==1&&action.sample.phase>=2.f/3.f&&action.sample.phase<1);
            }
        }
        if(!saved_return&&task.phase==v::LOGISTICS_TO_STORAGE&&held){CHECK(roundtrip());saved_return=true;}
        if(bank==3&&task.phase==v::LOGISTICS_COMPLETE)break;
    }
    CHECK(saw_pickup&&saw_contact&&saw_recovery&&saw_stop_after&&saved_recovery&&saved_return&&malformed_tested&&remaining==0&&bank==3&&held==0&&foreign==1&&
          !v::world_placed_footprint(m->world,mine)->active&&v::inventory_stats(stock).used_ground_stacks==0&&
          v::inventory_integrity(stock));
    // Ledger-only exact byte budget leaves no room for deferred queue;
    // authored staged runtime must fail closed rather than allocate unbounded.
    auto undersized=*cfg;undersized.inventory.max_bytes=v::inventory_stats(stock).allocated_bytes;
    CHECK(!v::match_create(&c,raw,weather,undersized));
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::order(*m,actor,{v::ORDER_MOVE,{},{},{},-1.5f,-1.5f})&&
          v::match_tick(m)&&roundtrip(false));
    CHECK(unlink(save_path)==0);
    v::match_destroy(m);
    // Two actual workers standing within the same source reach complete
    // work on the same tick. Reverse command order cannot change stable
    // identity arbitration or duplicate a finite source batch.
    auto concurrent=*cfg;v::MatchSpawnDef spawns[]{cfg->spawns[0],cfg->spawns[1]};
    spawns[1].player=0;spawns[1].x=-2;spawns[1].z=-2.5f;
    concurrent.spawns=spawns;concurrent.inventory.max_ground_stacks=2;
    m=v::match_create(&c,raw,weather,concurrent,{},error,sizeof(error));CHECK(m);
    stock=v::logistics_inventory(m->logistics);const auto o=m->players[0].entity;
    const auto *home=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,o,m->world.player));CHECK(home);
    const auto storage=home->headquarters,source=v::logistics_deposit_entity(m->logistics,0);
    const auto a0=m->initial_entities[0],a1=m->initial_entities[1];
    CHECK(v::world_identity(m->world,a0)<v::world_identity(m->world,a1)&&
          v::inventory_read_instances(stock,o,storage,kit,2,&count)&&count==2);
    const auto approach=[&](e::EcsEntity worker,e::EcsEntity item,float x,float z){
        if(!veinbash_test::reach_storage(*m,worker,storage)||
           v::match_equip_item_instance(m,o,worker,v::world_identity(m->world,item),1)!=v::INVENTORY_OK||
           !veinbash_test::order(*m,worker,{v::ORDER_MOVE,{},{},{},x,z}))return false;
        for(uint32_t t=0;t<4000;++t){if(!v::match_tick(m))return false;
            v::OrderView view{};if(!v::orders_view(m->orders,worker,&view))return false;
            if(!view.active&&!view.pending)return veinbash_test::order(*m,worker,{v::ORDER_STOP});
        }
        return false;
    };
    CHECK(approach(a0,kit[0].entity,-1.5f,1.5f)&&approach(a1,kit[1].entity,-.5f,.5f));
    const auto p0=veinbash_test::position(m->world,a0)->translation,p1=veinbash_test::position(m->world,a1)->translation;
    CHECK(hypotf(p0.x+.5f,p0.z-1.5f)<1.6f&&hypotf(p1.x+.5f,p1.z-1.5f)<1.6f);
    const e::EcsEntity reversed[]{a1,a0};
    CHECK(v::match_issue(m,o,reversed,2,{v::ORDER_GATHER,source,storage},false).accepted==2);
    v::LogisticsTask t0{},t1{};
    CHECK(v::logistics_task(m->logistics,a0,&t0)&&v::logistics_task(m->logistics,a1,&t1)&&
          t0.phase==v::LOGISTICS_EXTRACTING&&t1.phase==v::LOGISTICS_EXTRACTING&&t0.elapsed_ns==t1.elapsed_ns);
    for(uint32_t t=0;t<120;++t){
        CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,a0,&t0)&&v::logistics_task(m->logistics,a1,&t1));
        if(t0.phase!=v::LOGISTICS_EXTRACTING||t1.phase!=v::LOGISTICS_EXTRACTING)break;
    }
    CHECK(t0.phase==v::LOGISTICS_PICKING_GROUND&&t0.commit.amount==1&&t1.phase==v::LOGISTICS_PAUSED&&t1.status==v::LOGISTICS_STALE&&
          v::inventory_stats(stock).used_ground_stacks==1&&v::inventory_deposit_remaining(stock,source,&remaining)&&remaining==3&&
          v::inventory_endpoint_quantity(stock,{a0,0},ore,&held)&&held==0&&
          v::inventory_endpoint_quantity(stock,{a1,0},ore,&held)&&held==0&&v::inventory_integrity(stock));
    v::match_destroy(m);
    // A genuinely batched authored contact: a partial foreign pickup changes
    // the same GroundStack's revision without retiring its stable identity.
    // The old work must stay stale across save/load, not bind its fresh token.
    char fast_scenario[sizeof(scenario)];memcpy(fast_scenario,scenario,sizeof(scenario));
    char *timing=strstr(fast_scenario,"work_ns=100000000");CHECK(timing);
    constexpr char fast_timing[]="work_ns=20000000 ";
    static_assert(sizeof(fast_timing)==sizeof("work_ns=100000000"));
    memcpy(timing,fast_timing,sizeof(fast_timing)-1);
    v::Content fast_content{};CHECK(v::content_load(&fast_content,fast_scenario,sizeof(fast_scenario)-1,limits,error,sizeof(error)));
    auto fast_cfg=*cfg;fast_cfg.step_ns=1000000000ULL/15;
    m=v::match_create(&fast_content,raw,weather,fast_cfg,{},error,sizeof(error));CHECK(m);
    stock=v::logistics_inventory(m->logistics);actor=m->initial_entities[0];owner=m->players[0].entity;beta=m->players[1].entity;
    receiver=veinbash_test::subject(*m,"worker",1);
    player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,owner,m->world.player));CHECK(player);
    hq=player->headquarters;mine=v::logistics_deposit_entity(m->logistics,0);grip={actor,0};other_grip={receiver,0};
    CHECK(veinbash_test::reach_storage(*m,actor,hq)&&v::inventory_read_instances(stock,owner,hq,kit,2,&count)&&count==2&&
          v::match_equip_item_instance(m,owner,actor,v::world_identity(m->world,kit[0].entity),1)==v::INVENTORY_OK&&
          veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000;++t){CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task));if(task.phase==v::LOGISTICS_PICKING_GROUND)break;}
    CHECK(task.phase==v::LOGISTICS_PICKING_GROUND&&v::logistics_ground_action(m->logistics,actor,&ground_action)&&
          v::inventory_ground_stack_view(stock,ground_action.target,&ground)&&ground.amount.quantity==2&&
          v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==2);
    const auto live_id=v::world_identity(m->world,ground.entity),before_partial=ground.revision;
    CHECK(v::inventory_read_revision(stock,beta,receiver,&rev)&&v::match_pickup_stack(m,beta,receiver,live_id,other_grip,1,before_partial,rev)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,ground.entity,&ground)&&ground.amount.quantity==1&&ground.revision!=before_partial&&
          v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task)&&task.phase==v::LOGISTICS_PAUSED&&task.status==v::LOGISTICS_STALE);
    char stale_path[]="/tmp/veinbash-physical-live-stale-XXXXXX";const int stale_fd=mkstemp(stale_path);CHECK(stale_fd>=0&&close(stale_fd)==0);
    const auto actor_id=v::world_identity(m->world,actor),mine_id=v::world_identity(m->world,mine),receiver_id=v::world_identity(m->world,receiver);
    const auto partial_token=ground.revision;
    CHECK(v::match_save_file(*m,stale_path,fingerprint,save_budget)==v::MATCH_SAVE_OK&&
          v::match_load_file(&m,stale_path,fingerprint,save_budget,&fast_content,raw,weather,fast_cfg)==v::MATCH_SAVE_OK&&unlink(stale_path)==0);
    stock=v::logistics_inventory(m->logistics);actor=v::world_resolve_identity(m->world,actor_id);mine=v::world_resolve_identity(m->world,mine_id);
    receiver=v::world_resolve_identity(m->world,receiver_id);owner=m->players[0].entity;grip={actor,0};other_grip={receiver,0};
    CHECK(v::inventory_ground_stack_view(stock,v::world_resolve_identity(m->world,live_id),&ground)&&ground.amount.quantity==1&&
          ground.revision!=partial_token&&v::logistics_task(m->logistics,actor,&task)&&task.phase==v::LOGISTICS_PAUSED&&
          v::match_retry_logistics(m,owner,actor)==v::LOGISTICS_OK&&v::logistics_task(m->logistics,actor,&task)&&task.phase!=v::LOGISTICS_PICKING_GROUND);
    for(uint32_t t=0;t<4000;++t){CHECK(v::match_tick(m)&&v::logistics_task(m->logistics,actor,&task));if(task.phase==v::LOGISTICS_PAUSED)break;}
    CHECK(task.phase==v::LOGISTICS_PAUSED&&task.status==v::LOGISTICS_LIMIT&&v::inventory_deposit_remaining(stock,mine,&remaining)&&remaining==2&&
          v::inventory_ground_stack_view(stock,v::world_resolve_identity(m->world,live_id),&ground)&&ground.amount.quantity==1&&
          v::inventory_endpoint_quantity(stock,grip,ore,&held)&&held==0&&v::inventory_endpoint_quantity(stock,other_grip,ore,&foreign)&&foreign==1&&
          v::inventory_integrity(stock));
    v::match_destroy(m);v::content_destroy(&fast_content);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Timed native two-hand Gather: finite contact, exact ownerless pickup, stolen output retry, Stop/budget, actual unload/recovery and conservation PASS");
}
