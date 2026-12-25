#include "content/economy_content.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/component.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/server.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace veingine::examples::veinbash;
namespace a = veingine::assets;
namespace ecs=veingine::ecs;
namespace scene=veingine::scene;
namespace {
void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "economy content: %s\n", label);
        exit(1);
    }
}
constexpr char content[] = "return {version=3,prefabs={{id='wood',components={identity={name='Wood'},item_mass={unit_mass=2}}},\n"
    "{id='tool',components={identity={name='Tool'},item_mass={unit_mass=1}}},\n"
    "{id='board',components={identity={name='Board'},item_mass={unit_mass=1}}},\n"
    "{id='worker',components={identity={name='Worker'},mesh={key='worker.mesh'},health={hp=1},motion={speed=1,radius=.2}}},\n"
    "{id='mill',components={identity={name='Mill'},mesh={key='mill.mesh'},health={hp=1},footprint={width=2,depth=2}}}},map={columns=4,rows=4,cell"
    "_size=10,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},objects={{mesh='tree.mesh',x=15,z=5,yaw=.5,scale=1.2,width=1,depth=1,harvest={resource='woo"
    "d',required_tool='tool',quantity=7,work_ns=1000000000,interact_range=3}}},starts={{id='start',building='mill',x=0,z=0}}}}";
constexpr char economy[] =
    "return {version=1,blocked_retry_ns=1500000000,handling_ns=1000000000,tools={{resource='tool'}},"
    "actors={{actor='worker',capacity_units=5,capacity_kg=9,equipped_tool='tool'}},"
    "buildings={{building='mill',capacity_units=20,capacity_kg=40,access_x=2,access_z=0,interact_range=1}},"
    "deposits={{id='oak',resource='wood',required_tool='tool',quantity=100,work_ns=1200000000,x=5,z=5,"
    "interact_range=1}},"
    "recipes={{id='cut',building='mill',duration_ns=2000000000,inputs={{resource='wood',quantity=1}},"
    "outputs={{resource='board',quantity=2}}}},"
    "recruitments={{id='train',building='mill',actor='worker',duration_ns=3000000000,"
    "inputs={{resource='wood',quantity=2}}}}}";
const ContentLimits limits{4096, 1 << 20, 4 << 20, 1 << 16, 8000000};
const EconomyContent *load(a::AssetServer *server, a::AssetTypeId type, const char *key, const char *text,
                           a::AssetHandle *h, a::AssetInfo *info) {
    check(a::asset_request_memory(server, type, key, 0, text, strlen(text), h) == a::ASSET_OK, "request");
    check(veinbash_test::wait_asset(server, *h, info, 5000), "decode timeout");
    return a::asset_get(server, a::TypedAssetHandle<EconomyContent>{*h, type});
}
} // namespace
int main(int argc, char **argv) {
    check(argc == 1 || argc == 2, "optional scenario root");
    a::AssetConfig cfg{argc == 2 ? argv[1] : nullptr, 16, 2, 2, 1, 256, 1 << 20, 2 << 20, 4096};
    auto *server = a::asset_server_create(cfg);
    check(server, "server");
    a::AssetTypeId type{};
    check(a::asset_register(server, economy_content_asset_loader(&limits), &type) == a::ASSET_OK &&
              a::asset_type_matches(server, type, economy_content_type_tag()),
          "loader type");
    Content c{};
    char error[256]{};
    check(content_load(&c, content, strlen(content), limits, error, sizeof(error)), "fixture Content");
    a::AssetHandle h{};
    a::AssetInfo info{};
    auto *raw = load(server, type, "economy.lua", economy, &h, &info);
    check(raw && info.state == a::ASSET_READY, "decode valid schema");
    EconomyDefinitions d{};
    check(economy_resolve(*raw, c, &d, 1 << 20, error, sizeof(error)), "resolve valid schema");
    uint32_t wood, tool, board;
    check(content_find_resource(c, "wood", &wood) && content_find_resource(c, "tool", &tool) &&
              content_find_resource(c, "board", &board),
          "resource lookup");
    check(d.actor_count == 1 && d.actors[0]->slot_count==1&&d.actors[0]->slots[0].initial==tool && d.deposits[0].resource == wood &&
              d.deposits[0].required_tool == tool && d.deposits[0].quantity == 100 &&
              d.deposit_count==2&&d.deposits[0].object_index==UINT32_MAX&&d.deposits[1].object_index==0&&
              d.deposits[1].resource==wood&&d.deposits[1].required_tool==tool&&d.deposits[1].quantity==7&&
              d.deposits[1].x==15&&d.deposits[1].z==5&&d.deposits[1].interact_range==3&&
              d.recipes[0].inputs[0].resource == wood && d.recipes[0].outputs[0].resource == board &&
              d.recipes[0].outputs[0].quantity == 2 && d.recruitment_count == 1 && d.blocked_retry_ns == 1500000000ULL && d.handling_ns==1000000000ULL &&
              d.recruitments[0].building == 0 && d.recruitments[0].actor == 0 &&
              d.recruitments[0].duration_ns == 3000000000ULL && d.recruitments[0].input_count == 1 &&
              d.recruitments[0].inputs[0].resource == wood && d.recruitments[0].inputs[0].quantity == 2,
          "dense resolved fields");
    const auto *old = d.deposits;
    check(!economy_resolve(*raw, c, &d, 1, error, sizeof(error)) && d.deposits == old,
          "budget failure atomic");
    economy_definitions_destroy(&d);
    check(a::asset_release(server, h) == a::ASSET_OK, "release valid schema");
    const char *invalid[] = {
        "return {version=1,handling_ns=-1,tools={},actors={},buildings={},deposits={},recipes={}}",
        "return {version=1,handling_ns=0.5,tools={},actors={},buildings={},deposits={},recipes={}}",
        "return "
        "{version=1,tools={{resource='tool',unknown=1}},actors={},buildings={},deposits={},recipes={}}",
        "return "
        "{version=1,tools={{resource='tool'},{resource='tool'}},actors={},buildings={},deposits={},recipes={}"
        "}",
        "return "
        "{version=1,tools={},actors={},buildings={},deposits={{id='oak',resource='wood',quantity=-1,work_ns="
        "1,x=0,z=0,interact_range=1}},recipes={}}",
        "return "
        "{version=1,tools={},actors={},buildings={},deposits={},recipes={{id='cut',building='mill',duration_"
        "ns=0,inputs={},outputs={}}}}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments=false}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={{id='r',"
        "building='mill',actor='worker',duration_ns=0,inputs={{resource='wood',quantity=1}}}}}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={{id='r',"
        "building='mill',actor='worker',duration_ns=1,inputs={}}}}",
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={{id='r',"
        "building='mill',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=1},{resource='wood',quantity=1}}}}}",
        "local r={id='r',building='mill',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=1}}} "
        "return {version=1,tools={},actors={},buildings={},deposits={},recipes={},recruitments={r,r}}"};
    for (const char *text : invalid) {
        check(!load(server, type, "invalid.lua", text, &h, &info) && info.state == a::ASSET_FAILED,
              "reject malformed schema");
        check(a::asset_release(server, h) == a::ASSET_OK, "failed release");
    }
    const char *badref =
        "return {version=1,tools={{resource='missing'}},actors={},buildings={},deposits={},recipes={}}";
    raw = load(server, type, "badref.lua", badref, &h, &info);
    check(raw && !economy_resolve(*raw, c, &d, 1 << 20, error, sizeof(error)) && !d.allocated_bytes,
          "cross-reference rejects");
    check(a::asset_release(server, h) == a::ASSET_OK && !a::asset_stats(server).payload_bytes,
          "asset reclaim");
    // Structurally well-formed recruitment definitions with impossible
    // references or storage requirements must fail resolution atomically.
    const char prefix[]="return {version=1,tools={},actors={{actor='worker',capacity_units=5,capacity_kg=9}},"
        "buildings={{building='mill',capacity_units=20,capacity_kg=40,access_x=2,access_z=0,interact_range=1}},"
        "deposits={},recipes={},recruitments={";
    const char *bad_recruitments[]={
        "{id='r',building='missing',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=1}}}",
        "{id='r',building='mill',actor='missing',duration_ns=1,inputs={{resource='wood',quantity=1}}}",
        "{id='r',building='mill',actor='worker',duration_ns=1,inputs={{resource='missing',quantity=1}}}",
        "{id='r',building='mill',actor='worker',duration_ns=1,inputs={{resource='wood',quantity=21}}}"};
    for(const char *entry:bad_recruitments){
        char source[1024]{};
        const int n=snprintf(source,sizeof(source),"%s%s}}",prefix,entry);
        check(n>0&&size_t(n)<sizeof(source),"invalid recruitment fixture fits");
        raw=load(server,type,"invalid-recruit.lua",source,&h,&info);
        check(raw&&info.state==a::ASSET_READY&&!economy_resolve(*raw,c,&d,1<<20,error,sizeof(error))&&
              !d.allocated_bytes&&!d.recruitments,"reject impossible recruitment without publishing");
        check(a::asset_release(server,h)==a::ASSET_OK&&!a::asset_stats(server).payload_bytes,"recruitment asset reclaim");
    }
    // Individually representable Lua quantities can sum to a mass whose
    // last kilogram disappears in binary64, but not the ledger's canonical
    // wider sum. Reject a recipe which could never actually fit its store.
    const char *heavy =
        "return {version=1,tools={{resource='tool'}},actors={{actor='worker',capacity_units=5,capacity_kg=9}},"
        "buildings={{building='mill',capacity_units=9007199254740991,capacity_kg=9007199254740992,"
        "access_x=2,access_z=0,interact_range=1}},deposits={},recipes={{id='overflow',building='mill',duration_ns=1,"
        "inputs={{resource='board',quantity=1},{resource='wood',quantity=4503599627370496}},"
        "outputs={{resource='tool',quantity=1}}}}}";
    raw=load(server,type,"heavy.lua",heavy,&h,&info);
    check(raw&&info.state==a::ASSET_READY&&!economy_resolve(*raw,c,&d,1<<20,error,sizeof(error))&&
          !d.allocated_bytes,"reject recipe exceeding exact mass by one kilogram");
    check(a::asset_release(server,h)==a::ASSET_OK&&!a::asset_stats(server).payload_bytes,"heavy recipe asset reclaim");
    // Native v2: an animal and bare structure need no economy records;
    // a mixed Motion+Footprint prefab has one shared capability record.
    Content mixed{};
    const char mixed_content[]=R"LUA(
local costs={} for i=1,16 do costs[i]=1 end
return {version=3,prefabs={
{id='item',components={item_mass={unit_mass=1}}},
{id='unique_piece',components={item_mass={unit_mass=2},instance_item={},durability={current=80,maximum=80}}},
{id='animal',components={motion={speed=1,radius=.2}}},
{id='bare',components={footprint={width=1,depth=1}}},
{id='stockhouse',components={footprint={width=1,depth=1},inventory_capacity={units=4,mass_kg=10},interaction_access={offset_x=2,offset_z=0,range=1}}},
{id='tiny_circle',components={motion={speed=1,radius=.2},footprint={width=1,depth=1}}},
{id='mixed',components={motion={speed=1,radius=.8},footprint={width=1,depth=1},
 inventory_capacity={units=4,mass_kg=10},interaction_access={offset_x=2,offset_z=0,range=1}}}},
 map={columns=4,rows=4,cell_size=2,costs=costs,starts={{id='start',building='bare',x=-3,z=-3}}}}
)LUA";
    const char mixed_economy[]=R"LUA(return {version=2,equipment_layouts={
{prefab='mixed',slots={{id='pouch',items={'item'}}}}},construction_plans={},deposits={},recipes={}})LUA";
    check(content_load(&mixed,mixed_content,strlen(mixed_content),limits,error,sizeof(error)),"optional native capabilities");
    raw=load(server,type,"mixed.lua",mixed_economy,&h,&info);
    check(raw&&economy_resolve(*raw,mixed,&d,1<<20,error,sizeof(error)),"resolve optional native layouts");
    uint32_t animal{},moving{},bare{},structure{},index{};
    check(content_find_actor(mixed,"animal",&animal)&&content_find_actor(mixed,"mixed",&moving)&&
          content_find_building(mixed,"bare",&bare)&&content_find_building(mixed,"mixed",&structure)&&
          content_find_prefab(mixed,"mixed",&index),"mixed capability projections");
    check(!d.actors[animal]->capacity&&!d.buildings[bare]->capacity&&!d.buildings[bare]->access&&
          d.actors[moving]==d.buildings[structure]&&d.actors[moving]==economy_prefab(d,&mixed.prefabs[index])&&
          d.actors[moving]->capacity==prefab_inventory_capacity(mixed.prefabs[index])&&d.actors[moving]->access==prefab_interaction_access(mixed.prefabs[index])&&
          d.actors[moving]->slot_count==1&&!economy_inventory_layout(*raw,"animal"),
          "shared native capability, no dummy rows or duplicate category state");
    World world{};check(world_create(&world,&mixed,{{32,48,48},1<<20}),"actual mixed capability world");
    auto *actors=actors_create(&world,{4,2,1<<20,64});auto *log=logistics_create(&world,actors,&d,{16,4,1<<20});
    auto *stock=logistics_inventory(log);ecs::EcsEntity owner{},hq{},mobile{},beast{},bad{};
    check(actors&&log&&world_add_player(&world,bare,&owner)==ecs::ECS_OK&&
          world_place_headquarters(&world,owner,-3,-3,&hq)==PLACEMENT_OK&&
          logistics_register_building(log,hq)==INVENTORY_OK&&world_alive(world,hq)&&!world_inventory_capacity(world,hq),
          "bare healthless HQ has no fictitious inventory");
    InventoryTotals totals{};
    check(!inventory_totals(stock,hq,&totals),"bare structure has no stock ledger state");
    const auto revision=map_revision(world.map);
    check(world_check_building_placement(&world,owner,structure,-1,1)==PLACEMENT_INVALID&&
          world_place_building(&world,owner,structure,-1,1,&bad)==PLACEMENT_INVALID&&!bad.generation&&map_revision(world.map)==revision,
          "mobile footprint cannot install immutable static terrain stamp");
    uint32_t tiny{};check(content_find_actor(mixed,"tiny_circle",&tiny),"too-small mobile circle definition remains composable");
    const ActorSpawn too_small{owner,tiny,-1,-1};
    check(actors_spawn(actors,&too_small,1,&bad)==ACTORS_INVALID&&!bad.generation,"too-small circular collider rejected at spawn");
    const ActorSpawn mobile_spawn{owner,moving,-1,1},animal_spawn{owner,animal,1,-1};
    check(actors_spawn(actors,&mobile_spawn,1,&mobile)==ACTORS_OK&&
          actors_spawn(actors,&animal_spawn,1,&beast)==ACTORS_OK&&
          logistics_register_actor(log,mobile)==INVENTORY_OK&&logistics_register_actor(log,beast)==INVENTORY_OK&&
          world_alive(world,mobile)&&world_alive(world,beast)&&!world_inventory_capacity(world,beast)&&
          !inventory_totals(stock,beast,&totals)&&inventory_totals(stock,mobile,&totals)&&totals.capacity.units==4&&
          !world_placed_footprint(world,mobile)&&!ecs::ecs_has(world.ecs,mobile,world.construction_state)&&map_revision(world.map)==revision,
          "actual mobile hybrid has inventory but no static construction state; animal remains stock-free");
    LogisticsAccess access{};check(logistics_building_access(log,owner,mobile,&access)&&access.x==1&&access.z==1,
          "generic live interaction access works without a building category");
    logistics_finish_bootstrap(log);
    check(actors_move(actors,owner,&beast,1,3,-1)==ACTORS_OK,"healthless stock-free animal can move");
    for(unsigned i=0;i<20;++i)check(actors_tick(actors,.25f),"animal movement");
    const auto *pos=static_cast<const scene::Transform *>(ecs::ecs_get_const(world.ecs,beast,world.scene.local));
    check(pos&&pos->translation.x==3&&map_revision(world.map)==revision&&inventory_integrity(stock),"animal reaches destination without terrain stamp");
    logistics_destroy(log);actors_destroy(actors);world_destroy(&world);
    economy_definitions_destroy(&d);check(a::asset_release(server,h)==a::ASSET_OK,"release mixed layout");
    const char unique_economy[]=R"LUA(return {version=2,equipment_layouts={{prefab='mixed',slots={{id='a',items={'item'},initial='item'},{id='b',items={'unique_piece'},initial='unique_piece'},{id='c',items={'unique_piece'},initial='unique_piece'}}}},construction_plans={},deposits={},recipes={}})LUA";
    raw=load(server,type,"unique-starter.lua",unique_economy,&h,&info);
    check(raw&&economy_resolve(*raw,mixed,&d,1<<20,error,sizeof(error)),"native authored initial unique equipment resolves");
    uint32_t piece{},commodity_item{};check(content_find_resource(mixed,"unique_piece",&piece)&&content_find_resource(mixed,"item",&commodity_item),"authored unique resources");
    check(world_create(&world,&mixed,{{32,48,48},1<<20,1<<20}),"authoritative starter instance world");
    actors=actors_create(&world,{4,2,1<<20,64});InventoryConfig starter_cfg{16,4,1<<20};starter_cfg.max_instances=3;
    log=logistics_create(&world,actors,&d,starter_cfg);stock=logistics_inventory(log);
    uint32_t stockhouse{};check(content_find_building(mixed,"stockhouse",&stockhouse),"actual storage prefab");
    check(actors&&log&&world_add_player(&world,stockhouse,&owner)==ecs::ECS_OK&&
          world_place_headquarters(&world,owner,-3,1,&hq)==PLACEMENT_OK&&
          logistics_register_building(log,hq)==INVENTORY_OK,"starter actor owner and finished nearby storage");
    const ActorSpawn starter_spawn{owner,moving,-1,1};
    check(actors_spawn(actors,&starter_spawn,1,&mobile)==ACTORS_OK&&logistics_register_actor(log,mobile)==INVENTORY_OK,"actual ECS actor receives mixed authored starting equipment");
    ecs::EcsEntity first{},second{};uint32_t initial_item{};ItemInstanceView one{},two{};
    check(inventory_slot_resource(stock,mobile,0,&initial_item)&&initial_item==commodity_item&&inventory_slot_instance(stock,mobile,1,&first)&&inventory_slot_instance(stock,mobile,2,&second)&&first.generation&&second.generation&&first!=second&&
          world_identity(world,first)&&world_identity(world,second)==world_identity(world,first)+1&&inventory_instance_view(stock,first,&one)&&inventory_instance_view(stock,second,&two)&&one.resource==piece&&two.resource==piece&&one.durability==80&&two.durability==80&&inventory_integrity(stock),"distinct stable actual starter armor pieces");
    ecs::EcsEntity stored{};ItemInstanceView third{};
    check(inventory_seed_instance(stock,owner,hq,piece,&stored)==INVENTORY_OK&&stored.generation&&
          inventory_damage_instance(stock,owner,stored,7)==INVENTORY_OK,"actual individually worn item in owned storage");
    logistics_finish_bootstrap(log);
    check(inventory_damage_instance(stock,owner,first,19)==INVENTORY_OK&&
          inventory_unequip_slot(stock,owner,mobile,1)==INVENTORY_OK&&
          logistics_equip_item_instance(log,owner,mobile,second,1)==INVENTORY_OK&&
          inventory_slot_instance(stock,mobile,1,&bad)&&bad==second&&
          inventory_instance_view(stock,first,&one)&&one.slot==UINT32_MAX&&one.durability==61&&
          inventory_instance_view(stock,second,&two)&&two.slot==1&&two.durability==80&&
          logistics_equip_item_instance(log,owner,mobile,first,1)==INVENTORY_TOOL&&
          logistics_equip_item_instance(log,owner,mobile,first,2)==INVENTORY_OK&&
          inventory_slot_instance(stock,mobile,2,&bad)&&bad==first&&
          logistics_equip_item_instance(log,{},mobile,first,2)==INVENTORY_OWNER&&
          inventory_integrity(stock),"actual exact carried item equips, occupied/foreign rejection and identity/condition preserved");
    const auto stored_id=world_identity(world,stored);
    check(stored_id&&logistics_equip_item_instance(log,owner,mobile,stored,2)==INVENTORY_TOOL&&
          inventory_instance_view(stock,stored,&third)&&third.container==hq&&third.durability==73&&
          inventory_unequip_slot(stock,owner,mobile,2)==INVENTORY_OK&&
          logistics_equip_item_instance(log,owner,mobile,stored,2)==INVENTORY_OK&&
          inventory_slot_instance(stock,mobile,2,&bad)&&bad==stored&&
          inventory_instance_view(stock,stored,&third)&&third.container==mobile&&third.slot==2&&third.durability==73&&
          inventory_instance_view(stock,first,&one)&&one.container==mobile&&one.slot==UINT32_MAX&&one.durability==61&&
          world_identity(world,stored)==stored_id&&inventory_integrity(stock),
          "actual nearby owned storage exact item transfers+equips atomically; occupied leaves source and condition unchanged");
    logistics_destroy(log);actors_destroy(actors);world_destroy(&world);
    economy_definitions_destroy(&d);check(a::asset_release(server,h)==a::ASSET_OK,"release unique starter layout");
    const char *invalid_native[]={
        "return {version=2,equipment_layouts={{prefab='animal',slots={{id='pouch',items={'item'}}}}},construction_plans={},deposits={},recipes={}}",
        "return {version=2,equipment_layouts={},construction_plans={{prefab='bare',construction={duration_ns=1,inputs={{resource='item',quantity=1}}}}},deposits={},recipes={}}",
        "return {version=2,equipment_layouts={},construction_plans={},deposits={},recipes={{id='r',building='bare',duration_ns=1,inputs={{resource='item',quantity=1}},outputs={{resource='item',quantity=1}}}}}"};
    for(const char *text:invalid_native){
        raw=load(server,type,"invalid-native.lua",text,&h,&info);
        check(raw&&!economy_resolve(*raw,mixed,&d,1<<20,error,sizeof(error))&&!d.allocated_bytes,"reject missing native capacity/access required by action");
        check(a::asset_release(server,h)==a::ASSET_OK,"release invalid native layout");
    }
    const char *work_variants[]{
        "return {version=2,equipment_layouts={},construction_plans={{prefab='stockhouse',construction={duration_ns=1,inputs={{resource='item',quantity=1}},work_access={offset_x=0,offset_z=2,range=1}}}},deposits={},recipes={}}",
        "return {version=2,equipment_layouts={},construction_plans={{prefab='stockhouse',construction={duration_ns=1,inputs={{resource='item',quantity=1}}}}},deposits={},recipes={}}",
        "return {version=2,equipment_layouts={},construction_plans={{prefab='stockhouse',construction={duration_ns=1,inputs={{resource='item',quantity=1}},work_access={offset_x=0,offset_z=2,range=0}}}},deposits={},recipes={}}",
        "return {version=2,equipment_layouts={},construction_plans={{prefab='stockhouse',construction={duration_ns=1,inputs={{resource='item',quantity=1}},work_access={offset_x=0,offset_z=2,range=1,unexpected=true}}}},deposits={},recipes={}}",
        "return {version=2,equipment_layouts={},construction_plans={{prefab='stockhouse',construction={duration_ns=1,inputs={{resource='item',quantity=1}},work_access={offset_x=0/0,offset_z=2,range=1}}}},deposits={},recipes={}}"};
    for(uint32_t i=0;i<sizeof(work_variants)/sizeof(*work_variants);++i){
        raw=load(server,type,"construction-work-access.lua",work_variants[i],&h,&info);
        if(i<2){
            uint32_t building{};check(raw&&economy_resolve(*raw,mixed,&d,1<<20,error,sizeof(error))&&content_find_building(mixed,"stockhouse",&building),"valid construction work access");
            const auto &native=*d.buildings[building];
            check(native.access&&native.access->offset_x==2&&(!i?(native.work_access==&raw->plans[0].work_access&&native.work_access->offset_z==2):!native.work_access),"separate immutable authored work access, legacy omission");
            economy_definitions_destroy(&d);
        }else check(!raw&&info.state==a::ASSET_FAILED,"reject malformed construction work access");
        check(a::asset_release(server,h)==a::ASSET_OK,"release construction work access fixture");
    }
    content_destroy(&mixed);
    content_destroy(&c);
    if (argc == 2) {
        a::AssetTypeId ct{};
        a::AssetHandle ch{};
        check(a::asset_register(server, content_asset_loader(&limits), &ct) == a::ASSET_OK &&
                  a::asset_request(server, ct, "veinbash.lua", 0, &ch) == a::ASSET_OK &&
                  a::asset_request(server, type, "economy.lua", 0, &h) == a::ASSET_OK,
              "authored request");
        check(veinbash_test::wait_asset(server, ch, &info, 5000) && info.state == a::ASSET_READY &&
                  veinbash_test::wait_asset(server, h, &info, 5000) && info.state == a::ASSET_READY,
              "authored loaded");
        auto *authored = a::asset_get(server, a::TypedAssetHandle<Content>{ch, ct});
        raw = a::asset_get(server, a::TypedAssetHandle<EconomyContent>{h, type});
        check(authored && raw && economy_resolve(*raw, *authored, &d, 1 << 20, error, sizeof(error)), error);
        check(d.deposit_count==authored->object_count&&raw->deposit_count==0&&d.deposit_count>0,
              "every authored map object is a real finite harvest source, no duplicate standalone piles");
        for(uint32_t i=0;i<d.deposit_count;++i)
            check(d.deposits[i].object_index==i&&d.deposits[i].quantity>0,"one source per actual authored object");
        economy_definitions_destroy(&d);
        check(a::asset_release(server, h) == a::ASSET_OK && a::asset_release(server, ch) == a::ASSET_OK,
              "authored release");
    }
    a::asset_server_destroy(server);
    puts("economy content tests passed");
}
