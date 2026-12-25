#include "content/content.hpp"
#include "client/ui/inventory_model.hpp"
#include "content/match_config.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/match/match_save.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace cc=v::client;namespace a=veingine::assets;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical corpse line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*16 do costs[i]=1 end
return {version=3,prefabs={
 {id='ore',components={item_mass={unit_mass=.5},storage_footprint={width=2,height=1,max_stack=3,rotatable=true}}},
 {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=8,mass_kg=6},storage_grid={width=3,height=2},storage_footprint={width=2,height=2,max_stack=1},durability={current=81,maximum=100}}},
 {id='tool',components={instance_item={},item_mass={unit_mass=.5},storage_footprint={width=1,height=2,max_stack=1},durability={current=67,maximum=100}}},
 {id='worker',components={physical_inventory={},body_lift={max_kg=6},motion={speed=2,radius=.2},vision={sight=8},health={hp=10}}},
 {id='raider',components={physical_inventory={},body_lift={max_kg=3},motion={speed=2,radius=.2},vision={sight=8},health={hp=10},attack={damage=20,reach=3,period_ns=100000000,impact_ns=100000000}}},
 {id='weak',components={physical_inventory={},body_lift={max_kg=1},motion={speed=2,radius=.2},vision={sight=8},health={hp=10}}},
 {id='blind',components={physical_inventory={},body_lift={max_kg=3},motion={speed=2,radius=.2},health={hp=10}}},
 {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=20,rows=16,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-4.5,z=-4.5},{id='b',building='hall',x=4.5,z=4.5},{id='c',building='hall',x=5.5,z=-4.5}}}}
)LUA";
constexpr char economy[]=R"LUA(
local slots={{id='back',items={'pack'}},{id='grip',items={'ore','tool'},grip={units=2,mass_kg=1}},{id='tool',items={'tool'}},{id='z_back',items={'pack'}}}
return {version=2,blocked_retry_ns=1000000000,equipment_layouts={{prefab='worker',slots=slots},{prefab='raider',slots=slots},{prefab='weak',slots=slots},{prefab='blind',slots=slots}},
 deposits={{id='mine',resource='ore',quantity=8,x=-3,z=-1,interact_range=1,work_ns=100000000}},recipes={},construction_plans={},recruitments={}}
)LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=true},{id='gamma',start='c',place_at_start=false}},
 spawns={{definition='worker',owner='alpha',x=-3,z=-4.5},{definition='raider',owner='beta',x=3,z=4.5},{definition='weak',owner='beta',x=4,z=3},{definition='blind',owner='gamma',x=5.5,z=-4.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=80,max_archetypes=112,
 actor_limit=6,body_limit=12,corpse_loot_range=1.5,ground_item_reach=2,route_count=4,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=8,inventory_ground_stacks=4,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,initial_instances={{owner='alpha',resource='pack',count=1},{owner='alpha',resource='tool',count=1},{owner='beta',resource='pack',count=1}}})
)LUA";
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key,const char *source=nullptr,size_t bytes=0){
    a::AssetHandle h{};a::AssetInfo info{};
    const auto rc=source?a::asset_request_memory(server,type,key,0,source,bytes,&h):a::asset_request(server,type,key,0,&h);
    if(rc!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Asset failure: %s\n",key);abort();}
    return h;
}
bool walk_to(v::MatchRuntime &m,e::EcsEntity actor,float x,float z){
    if(!veinbash_test::order(m,actor,{v::ORDER_MOVE,{},{},{},x,z}))return false;
    for(uint32_t t=0;t<4000;++t){
        if(!v::match_tick(&m))return false;
        if(v::match_can_change_equipment(m,v::world_owner(m.world,actor),actor))return true;
    }
    return false;
}
bool read_save(const char *path,uint8_t **out,size_t *size){
    FILE *f=fopen(path,"rb");if(!f)return false;
    if(fseek(f,0,SEEK_END)){fclose(f);return false;}
    const long bytes=ftell(f);
    if(bytes<=48||fseek(f,0,SEEK_SET)){fclose(f);return false;}
    auto *data=static_cast<uint8_t *>(malloc(size_t(bytes)));
    const bool ok=data&&fread(data,1,size_t(bytes),f)==size_t(bytes)&&fgetc(f)==EOF;
    const bool closed=fclose(f)==0;
    if(!ok||!closed){free(data);return false;}
    *out=data;*size=size_t(bytes);return true;
}
}
int main(int argc,char **argv){
    CHECK(argc==2);v::ContentLimits limits{128,1<<20,2<<20,65536,1000000};limits.physical_inventory_profile=true;limits.storage_grid_profile=true;
    v::Content c{};char error[512]{};CHECK(v::content_load(&c,scenario,sizeof(scenario)-1,limits,error,sizeof(error)));
    auto *assets=a::asset_server_create({argv[1],8,4,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    const auto eh=request(assets,et,"corpse-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"corpse-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(raw&&cfg&&weather);
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);
    auto alpha=m->players[0].entity,beta=m->players[1].entity;const auto gamma=m->players[2].entity;
    auto victim=veinbash_test::subject(*m,"worker",0),looter=veinbash_test::subject(*m,"raider",1),weak=veinbash_test::subject(*m,"weak",1);
    const auto blind=veinbash_test::subject(*m,"blind",2);CHECK(victim.generation&&looter.generation&&weak.generation&&blind.generation);
    const auto hq=[&](e::EcsEntity owner){return static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,owner,m->world.player))->headquarters;};
    const auto home=hq(alpha),enemy=hq(beta);CHECK(veinbash_test::reach_storage(*m,victim,home)&&veinbash_test::reach_storage(*m,looter,enemy));
    uint32_t count{},ore{},pack{};CHECK(v::content_find_resource(c,"ore",&ore)&&v::content_find_resource(c,"pack",&pack));
    v::ItemInstanceView kit[2]{},extra{};CHECK(v::inventory_read_instances(stock,alpha,home,kit,2,&count)&&count==2&&
        v::inventory_read_instances(stock,beta,enemy,&extra,1,&count)&&count==1);
    auto bag=kit[0].resource==pack?kit[0].entity:kit[1].entity;
    auto tool=kit[0].resource==pack?kit[1].entity:kit[0].entity;
    const auto bag_id=v::world_identity(m->world,bag),tool_id=v::world_identity(m->world,tool),extra_id=v::world_identity(m->world,extra.entity),
        victim_id=v::world_identity(m->world,victim),looter_id=v::world_identity(m->world,looter),weak_id=v::world_identity(m->world,weak);
    CHECK(v::match_equip_item_instance(m,alpha,victim,bag_id,0)==v::INVENTORY_OK&&v::match_equip_item_instance(m,alpha,victim,tool_id,2)==v::INVENTORY_OK&&
          v::match_equip_item_instance(m,beta,looter,extra_id,0)==v::INVENTORY_OK);
    auto gesture=[&](){v::InventoryGridGesture g{};v::inventory_read_revision(stock,alpha,victim,&g.body_revision);v::inventory_read_revision(stock,alpha,bag,&g.bag_revision);return g;};
    CHECK(v::match_grid_stow_instance(m,alpha,victim,bag_id,2,gesture(),tool_id,{2,0,false})==v::INVENTORY_OK);
    const auto mine=v::logistics_deposit_entity(m->logistics,0);
    uint64_t held{};
    auto gather=[&](){
        if(!veinbash_test::order(*m,victim,{v::ORDER_GATHER,mine,home}))return false;
        for(uint32_t t=0;t<4000;++t){
            if(!v::match_tick(m)||!v::inventory_endpoint_quantity(stock,{victim,1},ore,&held))return false;
            if(held==2)return veinbash_test::order(*m,victim,{v::ORDER_STOP});
        }
        return false;
    };
    CHECK(gather()&&v::match_grid_stow(m,alpha,victim,bag_id,1,gesture(),{ore,2},{0,0,false})==v::INVENTORY_OK&&gather());
    v::InventoryGridEntryView rows[3]{};CHECK(v::inventory_grid_read(stock,alpha,bag,rows,3,&count)&&count==2);
    const uint64_t stack_id=rows[0].instance?rows[1].identity:rows[0].identity;
    const auto *p=veinbash_test::position(m->world,victim);CHECK(p);const auto at=p->translation;
    CHECK(walk_to(*m,looter,at.x+2.5f,at.z)&&v::match_visible(*m,beta,at.x,at.z)&&
        !v::match_corpse_observable(*m,beta,looter,victim));
    CHECK(veinbash_test::order(*m,looter,{v::ORDER_ATTACK,{},victim}));
    for(uint32_t t=0;t<4000&&!v::world_corpse(m->world,victim);++t)CHECK(v::match_tick(m));
    CHECK(v::world_corpse(m->world,victim)&&!v::world_alive(m->world,victim)&&!v::world_motion(m->world,victim)&&
          v::world_identity(m->world,victim)==victim_id&&v::world_physical_inventory(m->world,victim)&&v::inventory_integrity(stock));
    v::InventoryTotals total{};v::ItemInstanceView worn{},inner{};
    CHECK(v::inventory_totals(stock,victim,&total)&&total.mass_kg==3&&
          v::inventory_instance_view(stock,bag,&worn)&&worn.container==victim&&worn.slot==0&&worn.durability==81&&
          v::inventory_instance_view(stock,tool,&inner)&&inner.container==bag&&inner.durability==67&&
          v::inventory_endpoint_quantity(stock,{victim,1},ore,&held)&&held==2);
    CHECK(veinbash_test::order(*m,looter,{v::ORDER_STOP})&&v::match_dispose_empty_corpse(m,alpha,victim)==v::INVENTORY_NOT_EMPTY);
    uint64_t sr{},dr{};auto revisions=[&](){return v::inventory_read_revision(stock,alpha,victim,&sr)&&v::inventory_read_revision(stock,beta,looter,&dr);};
    cc::InventoryModel observed{};
    const auto corpse_header=cc::InventoryRowKey{cc::InventoryRowKind::corpse_header,victim_id};
    const auto corpse_bag=cc::InventoryRowKey{cc::InventoryRowKind::corpse_slot,victim_id,0};
    const auto corpse_grip=cc::InventoryRowKey{cc::InventoryRowKind::corpse_slot,victim_id,1};
    CHECK(cc::inventory_model_refresh(observed,*m,beta,looter)&&!cc::inventory_model_find(observed,corpse_header));
    CHECK(revisions()&&!v::match_corpse_observable(*m,beta,looter,victim)&&
          v::match_loot_slot_instance(m,beta,looter,victim_id,bag_id,0,3,sr,dr)==v::INVENTORY_INVALID);
    CHECK(walk_to(*m,looter,at.x+.8f,at.z)&&v::match_corpse_observable(*m,beta,looter,victim)&&
          walk_to(*m,weak,at.x,at.z+.8f)&&v::match_corpse_observable(*m,beta,weak,victim));
    // A third participant with no vision can physically reach the same
    // body, but neither an observable row nor a mutation may be published.
    CHECK(walk_to(*m,blind,at.x-.8f,at.z));
    const auto *blind_pos=veinbash_test::position(m->world,blind);CHECK(blind_pos&&hypot(blind_pos->translation.x-at.x,blind_pos->translation.z-at.z)<=cfg->corpse_loot_range&&
          !v::match_visible(*m,gamma,at.x,at.z)&&!v::match_corpse_observable(*m,gamma,blind,victim));
    uint64_t hidden_revision{};CHECK(v::inventory_read_revision(stock,gamma,blind,&hidden_revision)&&revisions()&&
          v::match_loot_slot_instance(m,gamma,blind,victim_id,bag_id,0,0,sr,hidden_revision)==v::INVENTORY_INVALID&&
          cc::inventory_model_refresh(observed,*m,gamma,blind)&&!cc::inventory_model_find(observed,corpse_header)&&
          !cc::inventory_model_find(observed,corpse_bag));
    CHECK(revisions()&&cc::inventory_model_refresh(observed,*m,beta,looter));
    const auto *seen_header=cc::inventory_model_find(observed,corpse_header),*seen_bag=cc::inventory_model_find(observed,corpse_bag),*seen_grip=cc::inventory_model_find(observed,corpse_grip);
    CHECK(seen_header&&seen_header->quantity==2&&seen_bag&&seen_bag->quantity==1&&seen_bag->identity==bag_id&&seen_bag->mass_kg==2&&seen_bag->durability==81&&
          seen_grip&&seen_grip->quantity==2&&!seen_grip->identity&&seen_bag->native_revision==sr&&seen_grip->native_revision==sr&&
          !cc::inventory_model_find(observed,{cc::InventoryRowKind::container_item,tool_id})&&
          !cc::inventory_model_find(observed,{cc::InventoryRowKind::container_header,bag_id}));
    const auto before_source=sr,before_dest=dr;
    uint64_t weak_revision{};CHECK(v::inventory_read_revision(stock,beta,weak,&weak_revision));
    CHECK(v::match_loot_slot_instance(m,alpha,looter,victim_id,bag_id,0,3,sr,dr)==v::INVENTORY_OWNER&&
          v::match_loot_slot_instance(m,beta,weak,victim_id,bag_id,0,0,sr,weak_revision)==v::INVENTORY_CAPACITY&&
          v::match_loot_slot_instance(m,beta,looter,victim_id,bag_id,0,0,sr,dr)==v::INVENTORY_TOOL&&
          v::match_loot_slot_instance(m,beta,looter,victim_id,tool_id,0,2,sr,dr)==v::INVENTORY_STALE&&
          v::match_loot_slot_instance(m,beta,looter,victim_id,bag_id,0,3,sr,dr,false)==v::INVENTORY_OK&&
          v::match_loot_grip(m,beta,looter,victim_id,{ore,3},1,1,sr,dr)==v::INVENTORY_INSUFFICIENT&&
          v::match_loot_grip(m,beta,looter,victim_id,{ore,1},1,1,sr,dr,false)==v::INVENTORY_OK&&
          revisions()&&sr==before_source&&dr==before_dest&&v::inventory_integrity(stock));
    // Corpse custody and exact loaded grid survive V4 without flattening.
    char path[]="/tmp/vein-corpse-XXXXXX";const int fd=mkstemp(path);CHECK(fd>=0&&close(fd)==0);
    constexpr uint64_t fingerprint=UINT64_C(0x23120489127);const v::MatchSaveLimits budget{4<<20,4<<20,2048};
    auto roundtrip=[&](){
        if(v::match_save_file(*m,path,fingerprint,budget)!=v::MATCH_SAVE_OK)return false;
        uint8_t *before{},*after{};size_t bn{},an{};
        const bool ok=read_save(path,&before,&bn)&&a::read_u32_le(before+8)==4&&v::match_load_file(&m,path,fingerprint,budget,&c,raw,weather,*cfg)==v::MATCH_SAVE_OK&&
            v::match_save_file(*m,path,fingerprint,budget)==v::MATCH_SAVE_OK&&read_save(path,&after,&an)&&bn==an&&!memcmp(before,after,bn);
        free(before);free(after);return ok;
    };
    auto resolve=[&](){stock=v::logistics_inventory(m->logistics);alpha=m->players[0].entity;beta=m->players[1].entity;
        victim=v::world_resolve_identity(m->world,victim_id);looter=v::world_resolve_identity(m->world,looter_id);weak=v::world_resolve_identity(m->world,weak_id);
        bag=v::world_resolve_identity(m->world,bag_id);tool=v::world_resolve_identity(m->world,tool_id);};
    CHECK(roundtrip());resolve();
    CHECK(v::match_corpse_observable(*m,beta,looter,victim)&&revisions()&&
          v::match_loot_slot_instance(m,beta,looter,victim_id,bag_id,0,3,before_source,before_dest)==v::INVENTORY_STALE&&
          v::match_loot_slot_instance(m,beta,looter,victim_id,bag_id,0,3,sr,dr)==v::INVENTORY_OK&&
          v::match_loot_grip(m,beta,looter,victim_id,{ore,1},1,1,sr,dr)==v::INVENTORY_STALE&&
          v::inventory_instance_view(stock,bag,&worn)&&worn.container==looter&&worn.slot==3&&worn.durability==81&&
          v::inventory_instance_view(stock,tool,&inner)&&inner.container==bag&&inner.durability==67&&
          !v::inventory_grid_read(stock,alpha,bag,rows,3,&count)&&v::inventory_grid_read(stock,beta,bag,rows,3,&count)&&count==2&&
          (rows[0].identity==stack_id||rows[1].identity==stack_id)&&v::inventory_integrity(stock));
    CHECK(cc::inventory_model_refresh(observed,*m,beta,looter)&&!cc::inventory_model_find(observed,corpse_bag)&&cc::inventory_model_find(observed,corpse_grip));
    const auto *owned_bag=cc::inventory_model_find(observed,{cc::InventoryRowKind::slot,3});CHECK(owned_bag&&owned_bag->identity==bag_id);
    CHECK(revisions()&&v::match_loot_grip(m,beta,looter,victim_id,{ore,1},1,1,sr,dr)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{victim,1},ore,&held)&&held==1&&
          v::inventory_endpoint_quantity(stock,{looter,1},ore,&held)&&held==1&&revisions());
    // The remaining .5kg cannot fit: actual loaded bag + other pack + hand
    // already weigh the recipient's maximum. Another real hand can take it.
    CHECK(v::match_loot_grip(m,beta,looter,victim_id,{ore,1},1,1,sr,dr)==v::INVENTORY_CAPACITY&&
          v::inventory_endpoint_quantity(stock,{victim,1},ore,&held)&&held==1&&
          v::inventory_totals(stock,looter,&total)&&total.mass_kg==3&&v::inventory_read_revision(stock,beta,weak,&weak_revision)&&
          v::match_loot_grip(m,beta,weak,victim_id,{ore,1},1,1,sr,weak_revision)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{victim,1},ore,&held)&&!held&&v::inventory_endpoint_quantity(stock,{weak,1},ore,&held)&&held==1&&
          v::inventory_totals(stock,victim,&total)&&!total.units&&total.mass_kg==0&&v::inventory_integrity(stock));
    CHECK(roundtrip());resolve();
    CHECK(v::world_corpse(m->world,victim)&&v::inventory_totals(stock,victim,&total)&&!total.units&&
          v::inventory_grid_read(stock,beta,bag,rows,3,&count)&&count==2&&v::inventory_integrity(stock));
    CHECK(v::match_dispose_empty_corpse(m,alpha,victim)==v::INVENTORY_OK&&!e::ecs_alive(m->world.ecs,victim)&&
          v::match_loot_grip(m,beta,looter,victim_id,{ore,1},1,1,sr,dr)==v::INVENTORY_INVALID&&v::inventory_integrity(stock));
    cc::inventory_model_destroy(observed);unlink(path);v::match_destroy(m);a::asset_server_destroy(assets);v::content_destroy(&c);
    puts("Actual command-driven death, loaded grid and grip custody, exact V4 before/after, cross-owner slot loot, replay/capacity refusal, conservation PASS");return 0;
}
