#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/match/match_save.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "veingine/assets/binary.hpp"
#include <unistd.h>
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace a=veingine::assets;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Physical V3 save line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*20 do costs[i]=1 end
return {version=3,prefabs={
 {id='ore',components={item_mass={unit_mass=1}}},
 {id='pack',components={instance_item={},item_mass={unit_mass=.5},inventory_capacity={units=6,mass_kg=6},durability={current=100,maximum=100}}},
 {id='tool',components={instance_item={},item_mass={unit_mass=1}}},
 {id='strong',components={physical_inventory={},body_lift={max_kg=6},motion={speed=2,radius=.2},vision={sight=8},health={hp=10}}},
 {id='blind',components={physical_inventory={},body_lift={max_kg=6},motion={speed=2,radius=.2},health={hp=10}}},
 {id='weak',components={physical_inventory={},body_lift={max_kg=1},motion={speed=2,radius=.2},health={hp=10}}},
 {id='scout',components={motion={speed=3,radius=.2},vision={sight=4},health={hp=10}}},
 {id='hall',components={footprint={width=1,depth=1},inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=1.5,offset_z=0,range=1}}}},
 map={columns=20,rows=20,cell_size=1,costs=costs,starts={{id='a',building='hall',x=-4.5,z=-4.5},{id='b',building='hall',x=4.5,z=4.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=1000000000,
 equipment_layouts={
 {prefab='strong',slots={{id='back',items={'pack'}},{id='grip',items={'ore','tool'},grip={units=2,mass_kg=2}},{id='z_back',items={'pack'}}}},
 {prefab='blind',slots={{id='back',items={'pack'}},{id='grip',items={'ore','tool'},grip={units=2,mass_kg=2}}}},
 {prefab='weak',slots={{id='back',items={'pack'}},{id='grip',items={'ore','tool'},grip={units=2,mass_kg=2}}}}},
 deposits={{id='mine',resource='ore',quantity=8,x=-3,z=-1,interact_range=1,work_ns=100000000}},
 recipes={},construction_plans={},recruitments={}})LUA";
constexpr char match_source[]=R"LUA(
match_config({players={{id='alpha',start='a',place_at_start=true},{id='beta',start='b',place_at_start=false}},
 spawns={{definition='strong',owner='alpha',x=-3,z=-4.5},
 {definition='weak',owner='beta',x=-1.5,z=-4.5},{definition='blind',owner='beta',x=-1.5,z=-3.5},
 {definition='scout',owner='beta',x=7.5,z=7.5}},
 appearances={},tick_hz=60,max_entities=128,max_components=64,max_archetypes=96,
 actor_limit=8,body_limit=16,corpse_loot_range=1.5,ground_item_reach=2,route_count=4,flow_budget_mib=1,
 terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_instances=4,inventory_ground_stacks=2,inventory_budget_mib=1,
 economy_budget_mib=1,construction_limit=8,workers=0,job_grain=8,job_min_items=8,
 job_min_cost=64,estimated_move_cost=1,
 initial_containers={{owner='alpha',resource='pack',count=2}}})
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
    const auto eh=request(assets,et,"drop-economy.lua",economy,sizeof(economy)-1),mh=request(assets,mt,"drop-match.lua",match_source,sizeof(match_source)-1),wh=request(assets,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(raw&&cfg&&weather&&cfg->ground_item_reach==2);
    auto *m=v::match_create(&c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);const auto alpha=m->players[0].entity,beta=m->players[1].entity;
    const auto actor=veinbash_test::subject(*m,"strong",0),weak=veinbash_test::subject(*m,"weak",1),
               receiver=veinbash_test::subject(*m,"blind",1),scout=veinbash_test::subject(*m,"scout",1);
    CHECK(actor.generation&&weak.generation&&receiver.generation&&scout.generation);
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,alpha,m->world.player));CHECK(player);const auto hq=player->headquarters;
    CHECK(veinbash_test::reach_storage(*m,actor,hq));v::ItemInstanceView kit[2]{};uint32_t count{};
    CHECK(v::inventory_read_instances(stock,alpha,hq,kit,2,&count)&&count==2);
    const auto bag=kit[0].entity,other=kit[1].entity;
    CHECK(v::match_equip_item_instance(m,alpha,actor,v::world_identity(m->world,bag),0)==v::INVENTORY_OK&&
          v::match_equip_item_instance(m,alpha,actor,v::world_identity(m->world,other),2)==v::INVENTORY_OK);
    const v::InventoryEndpoint first{bag},second{other},hand{actor,1};
    uint32_t ore{};CHECK(v::content_find_resource(c,"ore",&ore));const auto mine=v::logistics_deposit_entity(m->logistics,0);
    uint64_t load{};CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    char path[]="/tmp/veinbash-physical-v3-XXXXXX";const int fd=mkstemp(path);CHECK(fd>=0);
    constexpr char sentinel[]="Existing save";CHECK(write(fd,sentinel,sizeof(sentinel))==ssize_t(sizeof(sentinel))&&close(fd)==0);
    constexpr uint64_t fingerprint=UINT64_C(0x891274543612);const v::MatchSaveLimits budget{4<<20,4<<20,2048};
    CHECK(v::match_save_file(*m,path,fingerprint,budget)==v::MATCH_SAVE_UNSUPPORTED);
    {FILE *f=fopen(path,"rb");char readback[sizeof(sentinel)]{};CHECK(f&&fread(readback,1,sizeof(sentinel),f)==sizeof(sentinel)&&
        !memcmp(readback,sentinel,sizeof(sentinel))&&fgetc(f)==EOF);fclose(f);}
    for(uint32_t t=0;t<4000&&load<4;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,bag,ore,&load));
    CHECK(load>=4&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq)&&
          v::inventory_transfer_endpoint(stock,alpha,first,second,{ore,1})==v::INVENTORY_OK&&
          v::inventory_transfer_endpoint(stock,alpha,first,hand,{ore,2})==v::INVENTORY_OK&&
          v::inventory_damage_instance(stock,alpha,bag,37)==v::INVENTORY_OK);
    const float x=-2.f,z=-4.5f;uint64_t revision{},token{},q{};
    CHECK(v::inventory_read_revision(stock,alpha,actor,&revision));
    const auto bag_id=v::world_identity(m->world,bag),other_id=v::world_identity(m->world,other);
    CHECK(v::match_drop_item_instance(m,alpha,actor,bag_id,0,revision,x,z)==v::INVENTORY_OK);
    v::GroundItemView dropped{};CHECK(v::inventory_ground_view(stock,bag,&dropped)&&dropped.item.durability==63&&dropped.mass_kg==double(load-3)+.5);
    // Retire one real commodity entity then reuse a slot: restored handles
    // must not be used as portable IDs, even when generation differs.
    e::EcsEntity retired{},ground{};v::GroundStackView ground_view{};
    CHECK(v::inventory_read_revision(stock,alpha,actor,&revision)&&v::match_drop_stack(m,alpha,actor,hand,{ore,1},revision,x,z,&retired)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,retired,&ground_view)&&v::inventory_read_revision(stock,alpha,actor,&revision)&&
          v::match_pickup_stack(m,alpha,actor,v::world_identity(m->world,retired),hand,1,ground_view.revision,revision)==v::INVENTORY_OK);
    CHECK(v::inventory_read_revision(stock,alpha,actor,&revision)&&v::match_drop_stack(m,alpha,actor,hand,{ore,2},revision,x,z,&ground)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,ground,&ground_view)&&v::inventory_read_revision(stock,alpha,actor,&revision)&&
          v::match_pickup_stack(m,alpha,actor,v::world_identity(m->world,ground),hand,1,ground_view.revision,revision)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,ground,&ground_view)&&ground_view.amount.quantity==1&&
          v::inventory_endpoint_quantity(stock,hand,ore,&q)&&q==1&&v::inventory_integrity(stock));
    const auto ground_id=v::world_identity(m->world,ground),actor_id=v::world_identity(m->world,actor),alpha_id=v::world_identity(m->world,alpha);
    const auto old_ground_token=ground_view.revision,old_bag_token=dropped.revision;
    CHECK(v::inventory_read_revision(stock,alpha,actor,&revision));const auto old_actor_revision=revision;
    const auto tick=m->tick;uint64_t left{};CHECK(v::inventory_deposit_remaining(stock,mine,&left)&&left+load==8);
    CHECK(v::match_save_file(*m,path,fingerprint,budget)==v::MATCH_SAVE_OK&&
          v::match_save_file(*m,path,fingerprint,budget,true)==v::MATCH_SAVE_IO);
    FILE *f=fopen(path,"rb");CHECK(f&&fseek(f,0,SEEK_END)==0);const long bytes=ftell(f);CHECK(bytes>48&&fseek(f,0,SEEK_SET)==0);
    auto *original=static_cast<uint8_t *>(malloc(size_t(bytes)));auto *edit=static_cast<uint8_t *>(malloc(size_t(bytes)));
    CHECK(original&&edit&&fread(original,1,size_t(bytes),f)==size_t(bytes));fclose(f);
    CHECK(a::read_u32_le(original+8)==3); // explicit physical version
    const auto read64=[](const uint8_t *p){return uint64_t(a::read_u32_le(p))|(uint64_t(a::read_u32_le(p+4))<<32);};
    const auto put64=[](uint8_t *p,uint64_t v){a::write_u32_le(p,uint32_t(v));a::write_u32_le(p+4,uint32_t(v>>32));};
    size_t cursor=48,section=0,wire_width{};CHECK(veingine::schema::schema_wire_size(v::physical_inventory_checkpoint_schema,&wire_width));
    for(uint32_t n=0;n<a::read_u32_le(original+12);++n){
        CHECK(cursor+24<=size_t(bytes));if(a::read_u32_le(original+cursor)==6){section=cursor;break;}cursor+=24+size_t(read64(original+cursor+16));
    }
    CHECK(section&&read64(original+section+16)==size_t(a::read_u32_le(original+section+4))*wire_width);
    const auto reject=[&](size_t size){
        put64(edit+40,size);a::write_u32_le(edit+36,a::crc32c(edit+48,size-48));
        FILE *bad=fopen(path,"wb");if(!bad)return false;const bool body_written=fwrite(edit,1,size,bad)==size;const bool closed=fclose(bad)==0;if(!body_written||!closed)return false;
        auto *old=m;
        return v::match_load_file(&m,path,fingerprint,budget,&c,raw,weather,*cfg)==v::MATCH_SAVE_INVALID&&m==old&&m->tick==tick;
    };
    // Valid CRC and descriptor: overcapacity grip is rejected in native graph reconstruction.
    memcpy(edit,original,size_t(bytes));bool changed=false;
    for(uint32_t n=0;n<a::read_u32_le(edit+section+4);++n){auto *row=edit+section+24+size_t(n)*wire_width;v::InventoryCheckpointRow value{};
        CHECK(veingine::schema::schema_wire_decode(v::physical_inventory_checkpoint_schema,row,wire_width,&value));
        if(value.kind==v::save_grip){value.quantity=UINT64_MAX;CHECK(veingine::schema::schema_wire_encode(v::physical_inventory_checkpoint_schema,&value,row,wire_width));changed=true;break;}
    }
    CHECK(changed&&reject(size_t(bytes)));
    // Missing ownerless ground or bag marker, with valid section sizes and CRC,
    // cannot erase a physical entity or its actual empty storage.
    const uint32_t missing_kinds[]{v::save_ground_stack,v::save_ground_instance,v::save_container};
    for(const uint32_t kind:missing_kinds){
        memcpy(edit,original,size_t(bytes));changed=false;
        for(uint32_t n=0;n<a::read_u32_le(edit+section+4);++n){const size_t at=section+24+size_t(n)*wire_width;v::InventoryCheckpointRow value{};
            CHECK(veingine::schema::schema_wire_decode(v::physical_inventory_checkpoint_schema,edit+at,wire_width,&value));
            if(value.kind==kind&&(kind!=v::save_container||value.subject==bag_id)){
                memmove(edit+at,edit+at+wire_width,size_t(bytes)-at-wire_width);a::write_u32_le(edit+section+4,a::read_u32_le(edit+section+4)-1);
                put64(edit+section+16,read64(edit+section+16)-wire_width);changed=true;break;
            }
        }
        CHECK(changed&&reject(size_t(bytes)-wire_width));
    }
    // Invalid foreign non-container parent and prohibited unique parent nesting:
    // re-sort canonical rows and recompute CRC so native graph validation,
    // not merely decoder order, must reject.
    const uint64_t bad_parents[]{v::world_identity(m->world,beta),bag_id};
    const uint32_t row_count=a::read_u32_le(original+section+4);
    auto *decoded=static_cast<v::InventoryCheckpointRow *>(calloc(row_count,sizeof(v::InventoryCheckpointRow)));CHECK(decoded);
    const auto canonical=[](const void *pa,const void *pb){
        const auto &a=*static_cast<const v::InventoryCheckpointRow *>(pa),&b=*static_cast<const v::InventoryCheckpointRow *>(pb);
        if(a.subject!=b.subject)return a.subject<b.subject?-1:1;
        if(a.kind!=b.kind)return a.kind<b.kind?-1:1;
        if(a.kind==v::save_instance)return a.item<b.item?-1:a.item>b.item?1:0;
        if(a.kind==v::save_stack)return strcmp(a.resource,b.resource);
        if(a.kind==v::save_reservation||a.kind==v::save_grip)return strcmp(a.slot,b.slot);
        return 0;
    };
    for(const auto parent:bad_parents){
        memcpy(edit,original,size_t(bytes));changed=false;
        for(uint32_t n=0;n<row_count;++n){
            CHECK(veingine::schema::schema_wire_decode(v::physical_inventory_checkpoint_schema,edit+section+24+size_t(n)*wire_width,wire_width,decoded+n));
            if(decoded[n].kind==v::save_instance&&decoded[n].item==other_id){decoded[n].subject=parent;changed=true;}
        }
        CHECK(changed);qsort(decoded,row_count,sizeof(*decoded),canonical);
        for(uint32_t n=0;n<row_count;++n)CHECK(veingine::schema::schema_wire_encode(v::physical_inventory_checkpoint_schema,decoded+n,edit+section+24+size_t(n)*wire_width,wire_width));
        CHECK(reject(size_t(bytes)));
    }
    free(decoded);
    f=fopen(path,"wb");CHECK(f&&fwrite(original,1,size_t(bytes),f)==size_t(bytes)&&fclose(f)==0);
    auto *previous=m;CHECK(v::match_load_file(&m,path,fingerprint,budget,&c,raw,weather,*cfg)==v::MATCH_SAVE_OK&&m!=previous&&m->tick==tick);
    stock=v::logistics_inventory(m->logistics);
    const auto new_actor=v::world_resolve_identity(m->world,actor_id),new_alpha=v::world_resolve_identity(m->world,alpha_id),
        new_bag=v::world_resolve_identity(m->world,bag_id),new_other=v::world_resolve_identity(m->world,other_id),new_ground=v::world_resolve_identity(m->world,ground_id);
    CHECK(new_actor.generation&&new_alpha.generation&&new_bag.generation&&new_other.generation&&new_ground.generation&&new_ground!=ground&&
          v::inventory_stats(stock).used_instances==2&&v::inventory_stats(stock).used_ground_stacks==1&&v::inventory_integrity(stock)&&
          v::world_physical_inventory(m->world,new_actor)&&!v::world_inventory_capacity(m->world,new_actor));
    v::GroundItemView got{};v::GroundStackView got_stack{};v::ItemInstanceView held_bag{};
    CHECK(v::inventory_ground_view(stock,new_bag,&got)&&got.item.durability==63&&got.mass_kg==dropped.mass_kg&&got.x==x&&got.z==z&&
          got.revision!=old_bag_token&&v::inventory_ground_stack_view(stock,new_ground,&got_stack)&&got_stack.amount.quantity==1&&got_stack.revision!=old_ground_token&&
          got_stack.x==x&&got_stack.z==z&&v::inventory_instance_view(stock,new_other,&held_bag)&&held_bag.container==new_actor&&held_bag.slot==2&&
          v::inventory_endpoint_quantity(stock,{new_other},ore,&q)&&q==1&&v::inventory_endpoint_quantity(stock,{new_actor,1},ore,&q)&&q==1);
    CHECK(v::inventory_read_revision(stock,new_alpha,new_actor,&revision)&&revision!=old_actor_revision&&
          v::match_pickup_item_instance(m,new_alpha,new_actor,bag_id,0,old_bag_token,revision)==v::INVENTORY_STALE&&
          v::match_pickup_stack(m,new_alpha,new_actor,ground_id,{new_actor,1},1,old_ground_token,revision)==v::INVENTORY_STALE&&
          v::match_pickup_item_instance(m,new_alpha,new_actor,bag_id,0,got.revision,revision)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{new_bag},ore,&q)&&q==load-3&&v::inventory_read_revision(stock,new_alpha,new_actor,&revision)&&
          v::match_pickup_stack(m,new_alpha,new_actor,ground_id,{new_actor,1},1,got_stack.revision,revision)==v::INVENTORY_OK&&
          v::inventory_endpoint_quantity(stock,{new_actor,1},ore,&q)&&q==2&&v::inventory_stats(stock).used_ground_stacks==0&&v::inventory_integrity(stock));
    CHECK(v::inventory_deposit_remaining(stock,v::logistics_deposit_entity(m->logistics,0),&token)&&token==left&&v::match_tick(m));
    free(edit);free(original);unlink(path);v::match_destroy(m);v::content_destroy(&c);a::asset_server_destroy(assets);
    puts("Physical V3 stopped native save: held/dropped bags and partial ground, exact stable IDs, revised tokens, malformed graph refusal, no clobber PASS");
}
