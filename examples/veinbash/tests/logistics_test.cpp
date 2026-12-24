#include "economy_fixture.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/actors/movement_checkpoint.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/entity.hpp"
#include <string.h>
#include "simulation/world/map.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace v = veingine::examples::veinbash;
namespace e = veingine::ecs;
namespace s = veingine::scene;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "logistics: %s\n", label);
        exit(1);
    }
}
static const v::ContentLimits limits{4096, 1 << 20, 4 << 20, 1 << 16, 1000000};
static constexpr char source[] =
    "local costs={} for i=1,400 do costs[i]=1 end return {version=3,prefabs={{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}"
    "},\n"
    "{id='plank',components={identity={name='Plank'},item_mass={unit_mass=1}}},\n"
    "{id='timber',components={identity={name='Timber'},item_mass={unit_mass=2}}},\n"
    "{id='worker',components={inventory_capacity={units=3,mass_kg=5},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=100},motion={speed=3,radius=.2}}},\n"
    "{id='unarmed',components={inventory_capacity={units=3,mass_kg=5},identity={name='Unarmed'},mesh={key='worker.mesh'},health={hp=100},motion={speed=3,radius=.2}}},\n"
    "{id='sawmill',components={inventory_capacity={units=20,mass_kg=50},interaction_access={offset_x=2,offset_z=0,range=access_range},identity={name='Sawmill'},mesh={key='sawmill.mesh'},health={hp=100},footprint={width=1,depth=1}}},\n"
    "{id='store',components={inventory_capacity={units=store_units,mass_kg=50},interaction_access={offset_x=store_offset,offset_z=0,range=access_range},identity={name='Store'},mesh={key='store.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=20,rows="
    "20,cell_size=1,costs=costs,objects=harvest and {{mesh='tree.mesh',x=3.5,z=-5.5,yaw=.4,scale=1.2,width=.8,depth=.8,harvest={resource='timber'"
    ",required_tool='axe',quantity=5,work_ns=400000000,interact_range=1.8}}} or {},starts={{id='hall',building='store',x=-5.5,z=-5.5}}}}";
struct Fixture {
    v::Content c;
    v::EconomyPrefab native[7];
    const v::EconomyPrefab *actors_def[2],*buildings[2];
    v::EconomyDeposit deposits[2];
    v::ResourceAmount inputs[1], outputs[1];
    v::EconomyRecipe recipes[1];
    v::EconomyDefinitions defs;
    v::EconomyContent checkpoint_content{};v::RecipeDef recipe_source{};
    v::EconomyQuantityDef recipe_input_source[1]{},recipe_output_source[1]{};
    v::World w;
    v::Actors *actors;
    v::Logistics *log;
    e::EcsEntity owner, other, worker, unarmed, store, mill, site, crew[3];
    uint32_t timber, tool, plank;v::InventoryEquipmentSlot slot;
};
struct HaulSeed {
    uint64_t source_timber{}, carried_timber{}, site_planks{}, site_timber{};
};
static void fixture(Fixture &f, bool storage_full, const HaulSeed *haul = nullptr,uint64_t retry_ns=0,bool crowd=false,bool close=false,bool harvest=false,uint64_t handling_ns=0,float store_offset=2.f,bool checkpoint=false,bool candidate=false) {
    char error[256]{};
    char authored[sizeof(source)+192]{};
    const float range=crowd?.4f:1.1f;
    const int size=snprintf(authored,sizeof(authored),"local harvest=%s local store_units=%u local access_range=%.9g local store_offset=%.9g %s",
        harvest?"true":"false",storage_full?1u:20u,double(range),double(store_offset),source);
    check(size>0&&size<int(sizeof(authored))&&v::content_load(&f.c,authored,size_t(size),limits,error,sizeof(error)),"content");
    uint32_t worker{}, unarmed{}, store{}, mill{};
    check(
        v::content_find_resource(f.c, "timber", &f.timber) && v::content_find_resource(f.c, "axe", &f.tool) &&
            v::content_find_resource(f.c, "plank", &f.plank) &&
            v::content_find_actor(f.c, "worker", &worker) &&
            v::content_find_actor(f.c, "unarmed", &unarmed) &&
            v::content_find_building(f.c, "store", &store) && v::content_find_building(f.c, "sawmill", &mill),
        "stable keys");
    check(veinbash_test::economy_fixture(f.c,f.defs,f.native,f.actors_def,f.buildings),"native capabilities");
    f.slot={"held",&f.tool,1,f.tool};
    auto &equipment=f.native[f.c.actors[worker]-f.c.prefabs];equipment.slots=&f.slot;equipment.slot_count=1;
    f.deposits[0] = {f.timber, f.tool, crowd?12u:5u, UINT64_C(400000000), 3.5f, -5.5f, range};
    if(harvest){const auto &o=f.c.objects[0];f.deposits[0]={f.timber,f.tool,o.quantity,o.work_ns,o.x,o.z,o.interact_range,0};}
    f.deposits[1] = {f.timber, f.tool, 5, UINT64_C(400000000), 3.5f, 5.5f, 1.1f};
    f.inputs[0] = {f.timber, 2};
    f.outputs[0] = {f.plank, 3};
    f.recipes[0] = {mill, UINT64_C(600000000), f.inputs, f.outputs, 1, 1};
    f.defs.blocked_retry_ns=retry_ns;f.defs.handling_ns=handling_ns;
    f.defs.deposits = f.deposits;
    f.defs.deposit_count = 2;
    f.defs.recipes = f.recipes;
    f.defs.recipe_count = 1;
    if(checkpoint){
        f.recipe_input_source[0]={"timber",2};f.recipe_output_source[0]={"plank",3};
        f.recipe_source={"sawing","sawmill",UINT64_C(600000000),f.recipe_input_source,f.recipe_output_source,1,1};
        f.checkpoint_content.version=2;f.checkpoint_content.recipes=&f.recipe_source;f.checkpoint_content.recipe_count=1;f.defs.source=&f.checkpoint_content;
    }
    check(v::world_create(&f.w, &f.c, {{32, 32, 32}, 1 << 20,checkpoint?size_t(1)<<20:0}), "world");
    if(candidate){e::EcsEntity dummy{};check(e::ecs_spawn(f.w.ecs,{},&dummy)==e::ECS_OK,"shift candidate handles");}
    f.actors = v::actors_create(&f.w, {8, 8, 1 << 20, 64});
    check(f.actors, "actors");
    f.log = v::logistics_create(&f.w, f.actors, &f.defs, {64, 4, 1 << 20});
    check(f.log, "logistics");
    check(v::world_add_player(&f.w, store, &f.owner) == e::ECS_OK &&
              v::world_add_player(&f.w, mill, &f.other) == e::ECS_OK,
          "players");
    check(v::world_place_headquarters(&f.w, f.owner, -5.5f, -5.5f, &f.store) == v::PLACEMENT_OK &&
              v::world_place_headquarters(&f.w, f.other, -5.5f, 5.5f, &f.mill) == v::PLACEMENT_OK,
          "buildings");
    if (haul)
        check(v::world_place_building(&f.w, f.owner, mill,close?-3.5f:5.5f,close?-3.5f:-5.5f,&f.site) == v::PLACEMENT_OK,
              "owned unfinished site");
    const v::ActorSpawn spawn{f.owner,worker,close?-3.5f:-1.5f,-5.5f}, bare{f.owner, unarmed, -1.5f, 0.5f};
    check(v::actors_spawn(f.actors, &spawn, 1, &f.worker) == v::ACTORS_OK &&
              v::actors_spawn(f.actors, &bare, 1, &f.unarmed) == v::ACTORS_OK,
          "spawn");
    check((candidate?v::logistics_checkpoint_attach_inventory(f.log,f.worker):v::logistics_register_actor(f.log, f.worker)) == v::INVENTORY_OK &&
              (candidate?v::logistics_checkpoint_attach_inventory(f.log,f.unarmed):v::logistics_register_actor(f.log, f.unarmed)) == v::INVENTORY_OK &&
              v::logistics_register_building(f.log, f.store) == v::INVENTORY_OK &&
              v::logistics_register_building(f.log, f.mill) == v::INVENTORY_OK,
          "inventory attached");
    f.crew[0]=f.worker;
    if(crowd){
        const v::ActorSpawn extra[]{{f.owner,worker,close?-1.5f:-2.5f,close?-3.5f:-4.5f},{f.owner,worker,-2.5f,-6.5f}};
        check(v::actors_spawn(f.actors,extra,2,f.crew+1)==v::ACTORS_OK&&
              (candidate?v::logistics_checkpoint_attach_inventory(f.log,f.crew[1]):v::logistics_register_actor(f.log,f.crew[1]))==v::INVENTORY_OK&&
              (candidate?v::logistics_checkpoint_attach_inventory(f.log,f.crew[2]):v::logistics_register_actor(f.log,f.crew[2]))==v::INVENTORY_OK,"two additional equipped workers");
    }
    auto *stock = v::logistics_inventory(f.log);
    if(candidate){if(haul)check(v::logistics_register_building(f.log,f.site)==v::INVENTORY_OK,"empty site");return;}
    if (storage_full)
        check(v::inventory_seed(stock, f.owner, f.store, {f.plank, 1}) == v::INVENTORY_OK, "full store");
    check(v::inventory_seed(stock, f.other, f.mill, {f.timber, 2}) == v::INVENTORY_OK,
          "recipe initial input");
    if (haul) {
        check(v::logistics_register_building(f.log, f.site) == v::INVENTORY_OK, "site inventory");
        if (haul->source_timber)
            check(v::inventory_seed(stock, f.owner, f.store, {f.timber, haul->source_timber}) == v::INVENTORY_OK,
                  "haul source stock");
        if (haul->carried_timber)
            check(v::inventory_seed(stock, f.owner, f.worker, {f.timber, haul->carried_timber}) == v::INVENTORY_OK,
                  "preexisting stock");
        if (haul->site_planks)
            check(v::inventory_seed(stock, f.owner, f.site, {f.plank, haul->site_planks}) == v::INVENTORY_OK,
                  "haul destination capacity");
        if (haul->site_timber)
            check(v::inventory_seed(stock, f.owner, f.site, {f.timber, haul->site_timber}) == v::INVENTORY_OK,
                  "site source stock");
    }
    v::logistics_finish_bootstrap(f.log);
}
static uint64_t qty(const Fixture &f, e::EcsEntity entity, uint32_t resource) {
    uint64_t q{};
    check(v::inventory_quantity(v::logistics_inventory(f.log), entity, resource, &q), "stock read");
    return q;
}
static uint64_t remaining(const Fixture &f, uint32_t dep) {
    uint64_t q{};
    check(v::inventory_deposit_remaining(v::logistics_inventory(f.log),
                                         v::logistics_deposit_entity(f.log, dep), &q),
          "deposit read");
    return q;
}
static s::Vec3 pos(const Fixture &f, e::EcsEntity e) {
    return static_cast<const s::Transform *>(e::ecs_get_const(f.w.ecs, e, f.w.scene.local))->translation;
}
static void tick(Fixture &f) {
    const auto before = pos(f, f.worker);
    check(v::actors_tick(f.actors, .1f) && v::logistics_tick(f.log, UINT64_C(100000000)), "tick");
    const auto after = pos(f, f.worker);
    check(hypot(double(after.x) - before.x, double(after.z) - before.z) <= .30001, "no teleport");
    check(v::inventory_integrity(v::logistics_inventory(f.log)), "inventory integrity");
}
static void shutdown(Fixture &f) {
    v::logistics_destroy(f.log);
    v::actors_destroy(f.actors);
    v::world_destroy(&f.w);
    v::content_destroy(&f.c);
}
static void delivery(bool full) {
    Fixture f{};
    fixture(f, full);
    auto *stock = v::logistics_inventory(f.log);
    const auto dep = v::logistics_deposit_entity(f.log, 0);
    check(v::logistics_assign(f.log, f.other, f.worker, dep, f.store) == v::LOGISTICS_OWNER,
          "reject unauthorized");
    check(v::logistics_assign(f.log, f.owner, f.unarmed, dep, f.store) == v::LOGISTICS_TOOL, "tool missing");
    check(v::logistics_assign(f.log, f.owner, f.worker, dep, f.store) == v::LOGISTICS_OK, "assign worker");
    check(qty(f, f.worker, f.tool) == 1 && qty(f, f.store, f.timber) == 0 && remaining(f, 0) == 5,
          "initial stocks");
    for (unsigned i = 0; i < 5; ++i)
        tick(f);
    check(remaining(f, 0) == 5 && qty(f, f.store, f.timber) == 0, "no remote extraction/delivery");
    bool carried = false;
    v::LogisticsTask t{};
    uint64_t delivered = 0;
    for (unsigned i = 0; i < 500; ++i) {
        tick(f);
        const uint64_t cargo = qty(f, f.worker, f.timber), stored = qty(f, f.store, f.timber);
        if (cargo)
            carried = true;
        if (stored != delivered) {
            const auto p = pos(f, f.worker);
            check(hypot(double(p.x) + 3.5, double(p.z) + 5.5) <= 1.10001, "delivery at actual access");
            delivered = stored;
        }
        check(cargo + stored + remaining(f, 0) == 5, "finite conservation");
        check(v::logistics_task(f.log, f.worker, &t), "task read");
        if (t.phase == v::LOGISTICS_COMPLETE || t.phase == v::LOGISTICS_PAUSED)
            break;
    }
    check(carried && qty(f, f.worker, f.tool) == 1, "actual cargo and equipped item");
    if (full) {
        check(t.phase == v::LOGISTICS_PAUSED && t.status == v::LOGISTICS_CAPACITY &&
                  qty(f, f.worker, f.timber) == 2 && qty(f, f.store, f.timber) == 0 && remaining(f, 0) == 3,
              "full storage retains cargo");
        check(v::logistics_cancel(f.log, f.owner, f.worker) == v::LOGISTICS_OK &&
                  qty(f, f.worker, f.timber) == 2,
              "cancel retains cargo");
    } else {
        check(t.phase == v::LOGISTICS_COMPLETE && remaining(f, 0) == 0 && qty(f, f.store, f.timber) == 5 &&
                  qty(f, f.worker, f.timber) == 0,
              "complete finite extraction and delivery");
        check(v::logistics_assign(f.log, f.owner, f.worker, v::logistics_deposit_entity(f.log, 1), f.store) ==
                  v::LOGISTICS_OK,
              "new task");
        check(v::actors_move(f.actors, f.owner, &f.worker, 1, -1.5f, -5.5f) == v::ACTORS_OK,
              "external movement");
        tick(f);
        check(v::logistics_task(f.log, f.worker, &t) && t.phase == v::LOGISTICS_PAUSED &&
                  t.status == v::LOGISTICS_INTERRUPTED,
              "manual override interrupts work");
        check(v::logistics_cancel(f.log, f.owner, f.worker) == v::LOGISTICS_OK, "cancel interruption");
        // The exact center alone is no longer the target: all candidate
        // centers within the authored range must be blocked to make it unreachable.
        for(uint32_t cell=0;cell<v::map_cell_count(f.w.map);++cell){
            float x{},z{};check(v::map_cell_center(f.w.map,cell,&x,&z),"deposit cell center");
            if(hypotf(x-3.5f,z-5.5f)<=1.1f)check(v::map_set_cost(f.w.map,cell,0),"block all valid access slots");
        }
        check(v::logistics_assign(f.log, f.owner, f.worker, v::logistics_deposit_entity(f.log, 1), f.store) ==
                  v::LOGISTICS_NO_PATH,
              "route failure explicit");
    }
    check(v::logistics_recipe_start(f.log, f.other, f.store, 0) != v::LOGISTICS_OK &&
              v::logistics_recipe_start(f.log, f.owner, f.store, 0) == v::LOGISTICS_INVALID,
          "wrong facility rejected");
    check(v::logistics_recipe_start(f.log, f.other, f.mill, 0) == v::LOGISTICS_OK, "actual sawmill recipe");
    for (unsigned i = 0; i < 5; ++i)
        tick(f);
    check(qty(f, f.mill, f.plank) == 0 && qty(f, f.mill, f.timber) == 2, "recipe duration");
    tick(f);
    check(qty(f, f.mill, f.plank) == 3 && qty(f, f.mill, f.timber) == 0 && v::inventory_integrity(stock),
          "atomic recipe output");
    v::RecipeTask recipe{};
    check(v::logistics_recipe_task(f.log, f.mill, &recipe) && recipe.phase == v::RECIPE_COMPLETE,
          "recipe complete");
    shutdown(f);
}
static void placement() {
    Fixture f{};
    fixture(f, false);
    uint32_t def{};
    check(v::content_find_building(f.c, "store", &def), "storage definition");
    const auto revision=v::map_revision(f.w.map);
    check(v::logistics_storage_placement_clear(f.log,def,0.5f,8.5f), "clear access");
    check(!v::logistics_storage_placement_clear(f.log,def,8.5f,0.5f), "outside access");
    check(!v::logistics_storage_placement_clear(f.log,def,-3.5f,-5.5f), "protect existing storage access");
    check(!v::logistics_storage_placement_clear(f.log,def,2.8f,-5.5f), "protect rasterized deposit footprint");
    auto *deposit = static_cast<s::Transform *>(e::ecs_get(
        f.w.ecs, v::logistics_deposit_entity(f.log, 0), f.w.scene.local));
    check(deposit, "actual deposit transform");
    deposit->translation.x = 4.5f;
    check(v::logistics_storage_placement_clear(f.log,def,2.5f,-5.5f) &&
              !v::logistics_storage_placement_clear(f.log,def,4.5f,-5.5f),
          "resource footprint follows actual deposit position");
    check(v::map_revision(f.w.map)==revision, "placement preflight does not mutate terrain");
    uint32_t cell{};
    check(v::map_world_to_cell(f.w.map,2.5f,8.5f,&cell) && v::map_set_cost(f.w.map,cell,0),
          "block candidate access");
    check(!v::logistics_storage_placement_clear(f.log,def,0.5f,8.5f), "blocked access");
    check(v::map_set_cost(f.w.map,cell,1), "restore access");
    shutdown(f);
    Fixture raster{};fixture(raster,false,nullptr,0,false,false,false,0,.6f);
    check(v::content_find_building(raster.c,"store",&def)&&!v::logistics_storage_placement_clear(raster.log,def,0.f,8.5f),
          "access inside rasterized candidate from actual native prefab");
    shutdown(raster);
}
static bool at(const Fixture &f, v::LogisticsAccess point) {
    const auto p = pos(f, f.worker);
    return hypot(double(p.x) - point.x, double(p.z) - point.z) <= double(point.range) + 1e-5;
}
static v::LogisticsTask haul_task(const Fixture &f) {
    v::LogisticsTask t{};
    check(v::logistics_task(f.log, f.worker, &t) && t.kind == v::LOGISTICS_HAUL &&
              t.resource == f.timber && t.delivered <= t.requested && t.loaded <= t.requested - t.delivered,
          "finite haul task accounting");
    return t;
}
static void haul_complete() {
    Fixture f{};
    const HaulSeed seed{7, 1, 0, 0};
    fixture(f, false, &seed);
    v::LogisticsAccess source{}, destination{};
    check(v::logistics_building_access(f.log, f.owner, f.store, &source) &&
              v::logistics_building_access(f.log, f.owner, f.site, &destination) &&
              source.x == -3.5f && source.z == -5.5f && destination.x == 7.5f && destination.z == -5.5f,
          "actual owned building access, including unfinished");
    check(!v::logistics_building_access(f.log, f.other, f.site, &destination), "foreign access rejected");
    check(v::logistics_haul(f.log, f.other, f.worker, f.store, f.site, {f.timber, 4}) == v::LOGISTICS_OWNER &&
              v::logistics_haul(f.log, f.owner, f.worker, f.mill, f.site, {f.timber, 4}) == v::LOGISTICS_OWNER &&
              v::logistics_haul(f.log, f.owner, f.worker, f.store, f.mill, {f.timber, 4}) == v::LOGISTICS_OWNER,
          "actor, source and destination owner checks");
    check(v::logistics_haul(f.log, f.owner, f.worker, f.store, f.store, {f.timber, 1}) == v::LOGISTICS_INVALID &&
              v::logistics_haul(f.log, f.owner, f.worker, f.store, f.site, {f.timber, 0}) == v::LOGISTICS_INVALID,
          "distinct containers and positive request");
    check(v::logistics_haul(f.log, f.owner, f.worker, f.store, f.site, {f.timber, 4}) == v::LOGISTICS_OK,
          "haul exact finite requested amount");
    check(qty(f, f.store, f.timber) == 7 && qty(f, f.worker, f.timber) == 1 && qty(f, f.site, f.timber) == 0,
          "assignment has no remote effect");
    uint64_t prev_source = 7, prev_destination = 0;
    unsigned loads = 0;
    v::LogisticsTask t{};
    for (unsigned i = 0; i < 900; ++i) {
        tick(f);
        const uint64_t left = qty(f, f.store, f.timber), carried = qty(f, f.worker, f.timber),
                       delivered = qty(f, f.site, f.timber);
        t = haul_task(f);
        if (left != prev_source) {
            check(at(f, source) && left + 1 == prev_source, "actual source access and actor capacity-bounded pickup");
            ++loads;
            prev_source = left;
        }
        if (delivered != prev_destination) {
            check(at(f, destination) && delivered == prev_destination + 1, "actual destination access");
            prev_destination = delivered;
        }
        check(left + carried + delivered == 8 && carried == 1 + t.loaded && delivered == t.delivered &&
                  qty(f, f.worker, f.tool) == 1,
              "physical conservation, existing cargo and equipped tool preserved");
        if (t.phase == v::LOGISTICS_COMPLETE || t.phase == v::LOGISTICS_PAUSED)
            break;
    }
    check(t.phase == v::LOGISTICS_COMPLETE && t.requested == 4 && t.delivered == 4 && !t.loaded &&
              loads == 4 && qty(f, f.store, f.timber) == 3 && qty(f, f.worker, f.timber) == 1,
          "exact one-shot request via four real loads; no extra or preexisting cargo");
    check(v::logistics_recipe_start(f.log, f.owner, f.site, 0) == v::LOGISTICS_BLOCKED,
          "unfinished site receives cargo but cannot start a recipe");
    auto *site = static_cast<v::ConstructionState *>(e::ecs_get(f.w.ecs,f.site,f.w.construction_state));
    check(site && !site->finished, "unfinished site");
    site->finished = true;
    check(v::logistics_recipe_start(f.log, f.owner, f.site, 0) == v::LOGISTICS_OK, "finished facility works");
    tick(f);
    site->finished = false;
    tick(f);
    v::RecipeTask recipe{};
    check(v::logistics_recipe_task(f.log, f.site, &recipe) && recipe.phase == v::RECIPE_PAUSED &&
              recipe.status == v::LOGISTICS_BLOCKED && !recipe.elapsed_ns &&
              qty(f, f.site, f.timber) == 4 && qty(f, f.site, f.plank) == 0,
          "recipe stops before consuming materials if facility becomes unfinished");
    shutdown(f);
}
static void haul_full_retry() {
    Fixture f{};
    const HaulSeed seed{4, 0, 19, 0};
    fixture(f, false, &seed);
    check(v::logistics_haul(f.log, f.owner, f.worker, f.store, f.site, {f.timber, 2}) == v::LOGISTICS_OK,
          "haul towards limited destination");
    v::LogisticsTask t{};
    for (unsigned i = 0; i < 300; ++i) {
        tick(f);
        t = haul_task(f);
        if (t.phase == v::LOGISTICS_PAUSED || t.phase == v::LOGISTICS_COMPLETE)
            break;
    }
    check(t.phase == v::LOGISTICS_PAUSED && t.status == v::LOGISTICS_CAPACITY && t.loaded == 1 &&
              t.delivered == 1 && qty(f, f.worker, f.timber) == 1 && qty(f, f.site, f.timber) == 1 &&
              qty(f, f.store, f.timber) == 2,
          "only available space unloaded; remaining cargo is retained");
    check(v::logistics_retry(f.log, f.owner, f.worker) == v::LOGISTICS_OK, "retry at full destination");
    tick(f);
    check(haul_task(f).phase == v::LOGISTICS_PAUSED && qty(f, f.worker, f.timber) == 1,
          "retry does not fabricate capacity or cargo");
    // Ledger mutation represents another verified transaction freeing a slot,
    // not a player command that bypasses the hauling distance checks.
    check(v::inventory_transfer(v::logistics_inventory(f.log), f.owner, f.site, f.store, {f.plank, 1}) ==
              v::INVENTORY_OK,
          "free destination slot");
    check(v::logistics_retry(f.log, f.owner, f.worker) == v::LOGISTICS_OK, "retry exact residual");
    tick(f);
    t = haul_task(f);
    check(t.phase == v::LOGISTICS_COMPLETE && t.delivered == 2 && !t.loaded && qty(f, f.site, f.timber) == 2 &&
              qty(f, f.worker, f.timber) == 0 && qty(f, f.store, f.timber) == 2,
          "partial unload resumed without duplicate pickup or delivery");
    shutdown(f);
}
static void haul_interrupted() {
    Fixture f{};
    const HaulSeed seed{3, 0, 0, 0};
    fixture(f, false, &seed);
    check(v::logistics_haul(f.log, f.owner, f.worker, f.store, f.site, {f.timber, 2}) == v::LOGISTICS_OK,
          "assign hauling");
    v::LogisticsTask t{};
    for (unsigned i = 0; i < 100; ++i) {
        tick(f);
        t = haul_task(f);
        if (t.loaded) break;
    }
    check(t.loaded == 2 && t.phase == v::LOGISTICS_TO_STORAGE && qty(f, f.worker, f.timber) == 2,
          "load exists before interruption");
    check(v::actors_move(f.actors, f.owner, &f.worker, 1, -6.5f, 0.5f) == v::ACTORS_OK, "manual order");
    tick(f);
    t = haul_task(f);
    check(t.phase == v::LOGISTICS_PAUSED && t.status == v::LOGISTICS_INTERRUPTED && t.loaded == 2 &&
              qty(f, f.worker, f.timber) == 2 && qty(f, f.site, f.timber) == 0,
          "manual route change pauses, not teleports");
    check(v::logistics_cancel(f.log, f.owner, f.worker) == v::LOGISTICS_OK &&
              !v::logistics_task(f.log, f.worker, &t) && qty(f, f.worker, f.timber) == 2,
          "cancel retains ordinary cargo and removes task");
    // Replacing a gather order with a valid hauling order is one shared sparse
    // task, never two jobs racing over the same actor. Its full inventory
    // means the new order pauses without discarding already held timber.
    check(v::logistics_assign(f.log, f.owner, f.worker, v::logistics_deposit_entity(f.log, 0), f.store) ==
              v::LOGISTICS_OK,
          "new gather order can carry existing stock");
    check(v::logistics_haul(f.log, f.owner, f.worker, f.store, f.site, {f.timber, 1}) == v::LOGISTICS_CAPACITY,
          "haul replaces gather but refuses a full actor");
    t = haul_task(f);
    check(t.phase == v::LOGISTICS_PAUSED && !t.loaded && qty(f, f.worker, f.timber) == 2,
          "new task cannot claim old cargo");
    shutdown(f);
}
static void haul_stale(bool source_removed) {
    Fixture f{};
    const HaulSeed seed{source_removed ? 0u : 2u, 0, 0, source_removed ? 2u : 0u};
    fixture(f, false, &seed);
    const auto source = source_removed ? f.site : f.store;
    const auto destination = source_removed ? f.store : f.site;
    check(v::logistics_haul(f.log, f.owner, f.worker, source, destination, {f.timber, 2}) == v::LOGISTICS_OK,
          "assign stale-target fixture");
    v::LogisticsTask t{};
    for (unsigned i = 0; i < 200; ++i) {
        tick(f);
        t = haul_task(f);
        if (t.loaded) break;
    }
    check(t.loaded == 2 && qty(f, f.worker, f.timber) == 2 && qty(f, f.site, f.timber) == 0,
          "load before site removal");
    check(v::inventory_detach(v::logistics_inventory(f.log), f.site, f.owner) == v::INVENTORY_OK &&
              v::world_remove_building(&f.w, f.site),
          "remove empty site with inventory detached and terrain restored");
    for (unsigned i = 0; i < 300; ++i) {
        tick(f);
        t = haul_task(f);
        if (t.phase == v::LOGISTICS_COMPLETE || t.phase == v::LOGISTICS_PAUSED) break;
    }
    if (source_removed)
        check(t.phase == v::LOGISTICS_COMPLETE && t.delivered == 2 && qty(f, f.store, f.timber) == 2 &&
                  qty(f, f.worker, f.timber) == 0,
              "source invalidated after pickup does not discard load or prevent delivery");
    else
        check(t.phase == v::LOGISTICS_PAUSED && t.status == v::LOGISTICS_STALE && t.loaded == 2 &&
                  qty(f, f.worker, f.timber) == 2,
              "destination invalidated leaves cargo on actual carrier");
    shutdown(f);
}
static void haul_stock_race() {
    Fixture f{};
    const HaulSeed seed{3, 0, 0, 0};
    fixture(f, false, &seed);
    check(v::logistics_haul(f.log, f.owner, f.worker, f.store, f.site, {f.timber, 3}) == v::LOGISTICS_OK,
          "assign without remote reservation");
    // A competing legitimate transaction consumes stock before pickup.
    check(v::inventory_transfer(v::logistics_inventory(f.log), f.owner, f.store, f.unarmed, {f.timber, 2}) ==
              v::INVENTORY_OK,
          "competing stock consumer");
    v::LogisticsTask t{};
    for (unsigned i = 0; i < 350; ++i) {
        tick(f);
        t = haul_task(f);
        if (t.phase == v::LOGISTICS_COMPLETE || t.phase == v::LOGISTICS_PAUSED) break;
    }
    check(t.phase == v::LOGISTICS_PAUSED && t.status == v::LOGISTICS_INSUFFICIENT && t.delivered == 1 &&
              !t.loaded && qty(f, f.site, f.timber) == 1 && qty(f, f.unarmed, f.timber) == 2,
          "actual source state only; no fabricated stock");
    check(v::inventory_transfer(v::logistics_inventory(f.log), f.owner, f.unarmed, f.store, {f.timber, 2}) ==
              v::INVENTORY_OK &&
              v::logistics_retry(f.log, f.owner, f.worker) == v::LOGISTICS_OK,
          "replenish source and retry remaining amount");
    for (unsigned i = 0; i < 350; ++i) {
        tick(f);
        t = haul_task(f);
        if (t.phase == v::LOGISTICS_COMPLETE || t.phase == v::LOGISTICS_PAUSED) break;
    }
    check(t.phase == v::LOGISTICS_COMPLETE && t.delivered == 3 && qty(f, f.site, f.timber) == 3 &&
              !qty(f, f.worker, f.timber) && !qty(f, f.store, f.timber),
          "finite exact order resumes after source replenishment");
    shutdown(f);
}
// A real one-cell crossing blocked by another actor. Temporary congestion
// retains its route and starts no work; permanent congestion pauses on budget.
static void blocked_retry(bool clear_blocker){
    Fixture f{};constexpr uint64_t retry_ns=UINT64_C(2000000000);
    fixture(f,false,nullptr,retry_ns);
    for(uint32_t row=0;row<v::map_rows(f.w.map);++row){
        uint32_t crossing{};float x{},z{};
        check(v::map_world_to_cell(f.w.map,.5f,-5.5f,&crossing),"crossing coordinate");
        const uint32_t cell=row*v::map_columns(f.w.map)+crossing%v::map_columns(f.w.map);
        check(v::map_cell_center(f.w.map,cell,&x,&z),"wall cell center");
        if(cell!=crossing)check(v::map_set_cost(f.w.map,cell,0),"single passable crossing");
    }
    v::ActorView worker_data{};const auto *worker=v::world_actor_view(f.w,f.worker,&worker_data);
    check(worker!=nullptr,"worker definition");
    const v::ActorSpawn spawn{f.owner,worker->definition,.5f,-5.5f};e::EcsEntity blocker{};
    check(v::actors_spawn(f.actors,&spawn,1,&blocker)==v::ACTORS_OK,"stationary physical crossing blocker");
    check(v::logistics_assign(f.log,f.owner,f.worker,v::logistics_deposit_entity(f.log,0),f.store)==v::LOGISTICS_OK,"assign real crossing route");
    bool blocked=false;v::LogisticsTask task{};
    for(uint32_t i=0;i<100;++i){
        tick(f);
        const auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(f.w.ecs,f.worker,f.w.movement));
        check(move&&v::logistics_task(f.log,f.worker,&task),"wait route task");
        if(move->state==v::MOVE_BLOCKED){
            blocked=true;
            check(task.phase==v::LOGISTICS_TO_DEPOSIT&&task.elapsed_ns<retry_ns&&move->route.generation,"temporary wait retains actual route");
            break;
        }
    }
    check(blocked&&remaining(f,0)==5&&!qty(f,f.worker,f.timber),"blocked worker cannot extract remotely");
    if(clear_blocker){
        check(v::actors_move(f.actors,f.owner,&blocker,1,1.5f,-4.5f)==v::ACTORS_OK,"move physical blocker off crossing");
        for(unsigned i=0;i<400;++i){
            tick(f);check(v::logistics_task(f.log,f.worker,&task),"resumed work task");
            if(qty(f,f.store,f.timber))break;
            check(task.phase!=v::LOGISTICS_PAUSED,"temporary crossing blockage resolves before budget");
        }
        check(qty(f,f.store,f.timber)>0,"actual worker crosses after blockage and delivers cargo");
    }else{
        for(unsigned i=0;i<20&&task.phase!=v::LOGISTICS_PAUSED;++i){
            tick(f);check(v::logistics_task(f.log,f.worker,&task),"permanent block wait");
        }
        check(task.phase==v::LOGISTICS_PAUSED&&task.status==v::LOGISTICS_BLOCKED&&remaining(f,0)==5&&
              !qty(f,f.store,f.timber),"permanent block pauses after bounded wait without stock loss");
    }
    shutdown(f);
}

static void shared_access_crowd(bool hauling){
    Fixture f{};constexpr uint64_t retry=UINT64_C(2000000000);
    const HaulSeed seed{6,0,0,0};fixture(f,false,hauling?&seed:nullptr,retry,true);
    auto *ledger=v::logistics_inventory(f.log);
    const auto deposit=v::logistics_deposit_entity(f.log,0),target=hauling?f.site:f.store;
    const uint64_t initial=hauling?6u:12u;
    const float sx=hauling?-3.5f:3.5f,sz=-5.5f,dx=hauling?7.5f:-3.5f,dz=-5.5f;
    for(auto worker:f.crew)check((hauling?v::logistics_haul(f.log,f.owner,worker,f.store,f.site,{f.timber,2}):
             v::logistics_assign(f.log,f.owner,worker,deposit,f.store))==v::LOGISTICS_OK,"all worker orders accepted or queued");
    bool queued=false,cleared=false,delivered[3]{};uint32_t finished=0;
    for(unsigned frame=0;frame<3000;++frame){
        s::Vec3 previous[3]{};uint64_t before[3]{};
        for(uint32_t i=0;i<3;++i){previous[i]=pos(f,f.crew[i]);before[i]=qty(f,f.crew[i],f.timber);}
        check(v::actors_tick(f.actors,.1f)&&v::logistics_tick(f.log,100000000),"concurrent physical access tick");
        uint64_t total=qty(f,target,f.timber)+(hauling?qty(f,f.store,f.timber):remaining(f,0));
        finished=0;uint32_t occupied_source=0,occupied_target=0;
        for(uint32_t i=0;i<3;++i){
            const auto worker=f.crew[i];const auto p=pos(f,worker);const uint64_t carried=qty(f,worker,f.timber);
            v::LogisticsTask t{};v::InventoryTotals inv{};
            check(v::logistics_task(f.log,worker,&t)&&v::inventory_totals(ledger,worker,&inv)&&
                  carried<=2&&qty(f,worker,f.tool)==1&&hypotf(p.x-previous[i].x,p.z-previous[i].z)<=.30001f,
                  "capacity, original tool, actual step bound");
            const float ds=hypotf(p.x-sx,p.z-sz),dd=hypotf(p.x-dx,p.z-dz);
            occupied_source+=ds<=.40001f;occupied_target+=dd<=.40001f;
            if(carried>before[i])check(ds<=.40001f,"pickup/extraction only inside actual one-cell source");
            if(carried<before[i]){check(dd<=.40001f,"unload only inside actual one-cell destination");delivered[i]=true;}
            if(t.queued_access)queued=true;
            if(t.phase==v::LOGISTICS_COMPLETE){++finished;if(dd>.40001f)cleared=true;}
            if(t.phase==v::LOGISTICS_PAUSED){
                fprintf(stderr,"crowd %s worker %u paused status=%u pos=%.2f %.2f carried=%llu frame=%u\n",
                        hauling?"haul":"gather",i,unsigned(t.status),p.x,p.z,(unsigned long long)carried,frame);
                check(false,"no manual retry/parking during crowd logistics");
            }
            for(uint32_t j=0;j<i;++j){const auto q=pos(f,f.crew[j]);check(hypotf(p.x-q.x,p.z-q.z)>=.4f-1e-6f,"no crowd overlap");}
            total+=carried;
        }
        check(occupied_source<=2&&occupied_target<=2&&total==initial&&v::inventory_integrity(ledger),"stock conservation and physical access integrity");
        if(finished==3&&cleared)break;
    }
    if(finished!=3)for(uint32_t i=0;i<3;++i){v::LogisticsTask t{};v::logistics_task(f.log,f.crew[i],&t);const auto p=pos(f,f.crew[i]);
        fprintf(stderr,"crew %u phase=%u status=%u queued=%u release=%u pos=%.2f %.2f cargo=%llu\n",i,unsigned(t.phase),unsigned(t.status),unsigned(t.queued_access),unsigned(t.release_pending),p.x,p.z,(unsigned long long)qty(f,f.crew[i],f.timber));}
    check(finished==3&&queued&&cleared&&delivered[0]&&delivered[1]&&delivered[2]&&qty(f,target,f.timber)==initial,
          "three actual concurrent workers all delivered without manual parking through one-cell queues");
    shutdown(f);
}
static void opposing_close_haul(){
    // Two warehouses just 2.83m apart, each worker initially occupies the
    // other's only legal destination slot. If staging picks the current
    // old access cell (it lies in the neighboring queue annulus), both
    // orders wait forever. Queue exclusion must release both circles.
    Fixture f{};const HaulSeed seed{2,0,0,2};fixture(f,false,&seed,2000000000,true,true);
    const e::EcsEntity src[]{f.store,f.site},dst[]{f.site,f.store};
    const float sx[]{-3.5f,-1.5f},sz[]{-5.5f,-3.5f};
    auto *stock=v::logistics_inventory(f.log);
    for(uint32_t i=0;i<2;++i)check(v::logistics_haul(f.log,f.owner,f.crew[i],src[i],dst[i],{f.timber,2})==v::LOGISTICS_OK,
                                    "opposite haul orders at actual source access");
    check(v::actors_tick(f.actors,.1f)&&v::logistics_tick(f.log,100000000),"both opposing actual loads");
    for(uint32_t i=0;i<2;++i){
        v::LogisticsTask t{};float x{},z{};
        const auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(f.w.ecs,f.crew[i],f.w.movement));
        check(v::logistics_task(f.log,f.crew[i],&t)&&t.queued_access&&t.loaded==2&&t.route.generation&&
              move&&v::map_cell_center(f.w.map,move->destination,&x,&z)&&
              hypotf(x-sx[i],z-sz[i])>=.6f-1e-6f&&hypotf(x-sx[1-i],z-sz[1-i])>=.6f-1e-6f,
              "queue staging releases occupied source and destination circles, preserving actual load");
        check(qty(f,f.crew[i],f.timber)==2&&qty(f,src[i],f.timber)==0,"actual opposing loads conserved");
    }
    uint32_t done=0;
    for(unsigned frame=0;frame<1000&&done<2;++frame){
        const uint64_t before[]{qty(f,f.crew[0],f.timber),qty(f,f.crew[1],f.timber)};
        check(v::actors_tick(f.actors,.1f)&&v::logistics_tick(f.log,100000000),"opposite queue progress");
        done=0;uint64_t total=qty(f,f.store,f.timber)+qty(f,f.site,f.timber);
        for(uint32_t i=0;i<2;++i){
            v::LogisticsTask t{};const auto p=pos(f,f.crew[i]);const auto cargo=qty(f,f.crew[i],f.timber);
            check(v::logistics_task(f.log,f.crew[i],&t)&&t.phase!=v::LOGISTICS_PAUSED,"opposite queue never needs manual retry");
            if(cargo<before[i])check(hypotf(p.x-sx[1-i],p.z-sz[1-i])<=.40001f,"opposing unload actual target access");
            if(t.phase==v::LOGISTICS_COMPLETE){++done;check(t.delivered==2&&!t.loaded,"opposite finite completion");}
            total+=cargo;
        }
        const auto p=pos(f,f.crew[0]),q=pos(f,f.crew[1]);
        check(total==4&&hypotf(p.x-q.x,p.z-q.z)>=.4f-1e-6f&&v::inventory_integrity(stock),"opposite load and separation conservation");
    }
    check(done==2&&qty(f,f.store,f.timber)==2&&qty(f,f.site,f.timber)==2,"opposing close hauls resolve circular wait and complete");
    shutdown(f);
}
static void harvest_tree(bool overlap){
    Fixture f{};
    fixture(f,false,nullptr,2000000000,false,false,true);
    const auto &o=f.c.objects[0];
    const auto dep=v::logistics_deposit_entity(f.log,0);
    const auto *initial_stamp=v::world_placed_footprint(f.w,dep);
    check(dep==v::world_map_object(f.w,0)&&initial_stamp&&initial_stamp->active,
          "harvest ledger and map use the same physical ECS entity and installed rectangle");
    const auto *tr=static_cast<const s::Transform *>(e::ecs_get_const(f.w.ecs,dep,f.w.scene.local));
    check(tr&&tr->translation.x==o.x&&tr->translation.z==o.z&&tr->scale.x==o.scale&&
        fabsf(tr->rotation.y-sinf(o.yaw*.5f))<.00001f,"harvest resource entity carries actual tree transform");
    check(!v::map_footprint_clear(f.w.map,o.x,o.z,o.width,o.depth),"standing tree blocks physical footprint");
    if(overlap)check(v::map_block_footprint(f.w.map,o.x,o.z,o.width,o.depth,true),"independent coincident blocker");
    check(v::logistics_assign(f.log,f.owner,f.unarmed,dep,f.store)==v::LOGISTICS_TOOL,"tree requires actual axe");
    check(v::logistics_assign(f.log,f.owner,f.worker,dep,f.store)==v::LOGISTICS_OK,"assign standing tree");
    for(uint32_t i=0;i<1000&&qty(f,f.store,f.timber)<5;++i){
        tick(f);
        check(remaining(f,0)+qty(f,f.store,f.timber)+qty(f,f.worker,f.timber)==5,"finite tree stock conserved");
        if(remaining(f,0))check(!v::map_footprint_clear(f.w.map,o.x,o.z,o.width,o.depth),"no early obstacle release");
    }
    check(remaining(f,0)==0&&qty(f,f.store,f.timber)==5&&qty(f,f.worker,f.timber)==0&&remaining(f,1)==5,
          "only exact tree source harvested and physically delivered");
    if(overlap){
        check(!v::map_footprint_clear(f.w.map,o.x,o.z,o.width,o.depth),"tree depletion preserves independent blocker");
        check(v::map_block_footprint(f.w.map,o.x,o.z,o.width,o.depth,false),"release independent blocker");
    }
    check(v::map_footprint_clear(f.w.map,o.x,o.z,o.width,o.depth),"exhausted tree reopens terrain");
    const auto *depleted=v::world_placed_footprint(f.w,dep);
    check(dep==v::world_map_object(f.w,0)&&depleted&&!depleted->active&&e::ecs_alive(f.w.ecs,dep),
          "depletion releases exact footprint without replacing source identity");
    const auto revision=v::map_revision(f.w.map);
    check(v::logistics_assign(f.log,f.owner,f.worker,dep,f.store)==v::LOGISTICS_OK,"exhausted source cannot extract");
    tick(f);
    check(v::map_revision(f.w.map)==revision&&qty(f,f.store,f.timber)==5,"no repeat footprint release or resource mint");
    shutdown(f);
}
static void physical_handling(){
    Fixture f{};const HaulSeed seed{2,0,0,0};
    fixture(f,false,&seed,0,false,true,false,600000000);
    check(v::logistics_haul(f.log,f.owner,f.worker,f.store,f.site,{f.timber,2})==v::LOGISTICS_OK,"assign timed haul");
    v::LogisticsTask t{};
    for(unsigned i=0;i<100&&v::logistics_task(f.log,f.worker,&t)&&t.phase!=v::LOGISTICS_LOADING;++i)tick(f);
    check(t.phase==v::LOGISTICS_LOADING&&qty(f,f.store,f.timber)==2&&qty(f,f.worker,f.timber)==0,"loading starts with source stock unchanged");
    for(unsigned i=0;i<5;++i){
        tick(f);check(qty(f,f.store,f.timber)==2&&qty(f,f.worker,f.timber)==0,"no incomplete handling transfer");
    }
    tick(f);check(qty(f,f.store,f.timber)==0&&qty(f,f.worker,f.timber)==2,"load only after dwell");
    for(unsigned i=0;i<200&&v::logistics_task(f.log,f.worker,&t)&&t.phase!=v::LOGISTICS_DELIVERING;++i)tick(f);
    check(t.phase==v::LOGISTICS_DELIVERING&&qty(f,f.worker,f.timber)==2&&qty(f,f.site,f.timber)==0,"unloading starts with real cargo");
    for(unsigned i=0;i<5;++i){tick(f);check(qty(f,f.worker,f.timber)==2&&qty(f,f.site,f.timber)==0,"no early unload");}
    tick(f);check(qty(f,f.worker,f.timber)==0&&qty(f,f.site,f.timber)==2,"unload physical batch after dwell");
    shutdown(f);
}
static void harvest_placement_access(){
    Fixture f{};
    fixture(f,false,nullptr,0,false,false,true);
    const auto &tree=f.c.objects[0];uint32_t building{};
    check(v::content_find_building(f.c,"sawmill",&building),"actual workshop definition");
    const float last_x=tree.x+1,last_z=tree.z,open_x=tree.x,open_z=tree.z+1;
    // Keep exactly one currently radius-clear harvest slot. The tree's
    // own footprint is already blocked by the authoritative world overlay.
    for(uint32_t cell=0;cell<v::map_cell_count(f.w.map);++cell){
        float x{},z{};check(v::map_cell_center(f.w.map,cell,&x,&z),"harvest fixture cell");
        if(hypotf(x-tree.x,z-tree.z)>tree.interact_range||
           (x==last_x&&z==last_z)||(x==tree.x&&z==tree.z))continue;
        check(v::map_block_footprint(f.w.map,x,z,1,1,true),"independent obstacle at access slot");
    }
    check(v::world_check_building_placement(&f.w,f.owner,building,last_x,last_z)==v::PLACEMENT_OK,
          "candidate footprint itself is free");
    check(!v::logistics_storage_placement_clear(f.log,building,last_x,last_z),
          "foundation cannot seal last valid harvest approach");
    check(v::map_block_footprint(f.w.map,open_x,open_z,1,1,false)&&
          v::logistics_storage_placement_clear(f.log,building,last_x,last_z),
          "another physical access slot permits same foundation");
    shutdown(f);
}
template<typename Row> static void portable_roundtrip(const veingine::schema::Schema &schema,Row &row){
    uint8_t bytes[4096]{};size_t size{};Row restored{};
    check(veingine::schema::schema_wire_size(schema,&size)&&size<=sizeof(bytes)&&
          veingine::schema::schema_wire_encode(schema,&row,bytes,size)&&
          veingine::schema::schema_wire_decode(schema,bytes,size,&restored)&&veingine::schema::schema_value_valid(schema,&restored),"canonical wire roundtrip");
    row=restored;
}
static void checkpoint(bool haul){
    Fixture a{},b{};HaulSeed seed{5,0,0,0};
    fixture(a,false,haul?&seed:nullptr,500000000,false,false,false,200000000,2.f,true,false);
    fixture(b,false,haul?&seed:nullptr,500000000,false,false,false,200000000,2.f,true,true);
    check(a.worker!=b.worker&&v::world_identity(a.w,a.worker)==v::world_identity(b.w,b.worker),"different local actor handles");
    if(haul)check(v::logistics_haul(a.log,a.owner,a.worker,a.store,a.site,{a.timber,5})==v::LOGISTICS_OK,"haul starts");
    else check(v::logistics_assign(a.log,a.owner,a.worker,v::logistics_deposit_entity(a.log,0),a.store)==v::LOGISTICS_OK,"gather starts");
    v::LogisticsTask task{};
    // Capture a genuine carried load, including the actual commit journal.
    for(unsigned i=0;i<200;++i){
        tick(a);check(v::logistics_task(a.log,a.worker,&task),"source task");
        if(task.commit.kind==(haul?v::LOGISTICS_COMMIT_PICKUP:v::LOGISTICS_COMMIT_EXTRACT)&&task.commit.tick==v::logistics_tick_id(a.log))break;
    }
    check(task.commit.tick==v::logistics_tick_id(a.log)&&task.commit.amount&&qty(a,a.worker,a.timber)>0,"actual source work committed");
    check(v::logistics_recipe_start(a.log,a.other,a.mill,0)==v::LOGISTICS_OK,"recipe begins");
    tick(a);v::RecipeTask recipe{};check(v::logistics_recipe_task(a.log,a.mill,&recipe)&&recipe.elapsed_ns==100000000,"recipe partial elapsed");
    const auto *tr=static_cast<const s::Transform *>(e::ecs_get_const(a.w.ecs,a.worker,a.w.scene.local));
    check(tr&&e::ecs_set(b.w.ecs,b.worker,b.w.scene.local,tr)==e::ECS_OK,"restore actual worker transform");
    v::InventoryCheckpointRow stock[64]{};uint32_t sc{};
    v::MovementCheckpointRow movement[8]{};uint32_t mc{};uint64_t serial{};
    v::LogisticsCheckpointRow rows[8]{};v::RecipeCheckpointRow recipes[8]{};uint32_t tc{},rc{};uint64_t saved_tick{};
    check(v::inventory_checkpoint_collect(v::logistics_inventory(a.log),a.w,stock,64,&sc)&&
          v::movement_checkpoint_collect(a.actors,movement,8,&mc,&serial)&&
          v::logistics_checkpoint_collect(a.log,rows,8,&tc,recipes,8,&rc,&saved_tick)&&tc==1&&rc==1,"capture native stock, route, task and recipe");
    check(v::inventory_checkpoint_restore(v::logistics_inventory(b.log),b.w,stock,sc,1<<20)&&
          v::movement_checkpoint_restore(b.actors,movement,mc,serial,1<<20),"restore actual stock and movement without provisioning");
    portable_roundtrip(v::logistics_checkpoint_schema,rows[0]);portable_roundtrip(v::recipe_checkpoint_schema,recipes[0]);
    const auto good=rows[0];auto invalid=good;
    strcpy(invalid.resource,"no_such_resource");
    v::LogisticsTask absent{};v::RecipeTask absent_recipe{};
    check(!v::logistics_checkpoint_restore(b.log,&invalid,1,recipes,rc,saved_tick,1<<20)&&
          !v::logistics_task(b.log,b.worker,&absent)&&!v::logistics_recipe_task(b.log,b.mill,&absent_recipe)&&!v::logistics_bootstrap_finished(b.log),"unknown resource rejects whole candidate");
    invalid=good;invalid.commit_tick=saved_tick+1;
    check(!v::logistics_checkpoint_restore(b.log,&invalid,1,recipes,rc,saved_tick,1<<20),"future commit rejected");
    if(haul){invalid=good;invalid.loaded=invalid.requested;check(!v::logistics_checkpoint_restore(b.log,&invalid,1,recipes,rc,saved_tick,1<<20),"invented carried load rejected");}
    auto recipe_bad=recipes[0];strcpy(recipe_bad.recipe,"missing");
    check(!v::logistics_checkpoint_restore(b.log,rows,tc,&recipe_bad,1,saved_tick,1<<20)&&!v::logistics_task(b.log,b.worker,&absent),"unknown recipe rejects whole candidate");
    check(veingine::schema::schema_valid(v::logistics_checkpoint_schema)&&veingine::schema::schema_valid(v::recipe_checkpoint_schema),"shared canonical schemas");
    check(v::logistics_checkpoint_restore(b.log,rows,tc,recipes,rc,saved_tick,1<<20)&&v::logistics_tick_id(b.log)==saved_tick,"restore actual native tasks");
    v::LogisticsTask resumed{};
    check(v::logistics_task(b.log,b.worker,&resumed)&&resumed.commit.tick==good.commit_tick&&resumed.commit.amount==good.commit_amount,"actual commit preserved");
    for(unsigned i=0;i<500;++i){
        tick(a);tick(b);
        v::LogisticsTask ta{},tb{};v::RecipeTask ra{},rb{};
        const auto pa=pos(a,a.worker),pb=pos(b,b.worker);
        check(v::logistics_task(a.log,a.worker,&ta)&&v::logistics_task(b.log,b.worker,&tb)&&
              v::logistics_recipe_task(a.log,a.mill,&ra)&&v::logistics_recipe_task(b.log,b.mill,&rb)&&
              pa.x==pb.x&&pa.z==pb.z&&ta.phase==tb.phase&&ta.status==tb.status&&ta.elapsed_ns==tb.elapsed_ns&&
              ta.loaded==tb.loaded&&ta.delivered==tb.delivered&&ta.commit.tick==tb.commit.tick&&ta.commit.amount==tb.commit.amount&&
              ra.phase==rb.phase&&ra.elapsed_ns==rb.elapsed_ns&&qty(a,a.worker,a.timber)==qty(b,b.worker,b.timber)&&
              qty(a,a.store,a.timber)==qty(b,b.store,b.timber)&&remaining(a,0)==remaining(b,0)&&
              qty(a,a.mill,a.plank)==qty(b,b.mill,b.plank),"identical actual next ticks and inventory conservation");
        if(haul)check(qty(a,a.site,a.timber)==qty(b,b.site,b.timber),"haul destination conserved");
        if(ta.phase==v::LOGISTICS_COMPLETE&&!ta.release_pending&&ra.phase==v::RECIPE_COMPLETE)break;
    }
    check(v::logistics_task(b.log,b.worker,&resumed)&&resumed.phase==v::LOGISTICS_COMPLETE&&!resumed.release_pending&&
          qty(b,b.worker,b.timber)==0&&qty(b,b.mill,b.plank)==3&&qty(b,b.mill,b.timber)==0,"completed resumed recipe and delivery");
    check(haul?(qty(b,b.store,b.timber)==0&&qty(b,b.site,b.timber)==5&&resumed.delivered==5):
               (remaining(b,0)==0&&qty(b,b.store,b.timber)==5),"all actual finite stock delivered once");
    shutdown(a);shutdown(b);
}
static void checkpoint_contention(){
    Fixture a{},b{};
    fixture(a,false,nullptr,2000000000,true,false,false,0,2.f,true,false);
    fixture(b,false,nullptr,2000000000,true,false,false,0,2.f,true,true);
    const auto dep=v::logistics_deposit_entity(a.log,0);
    // Deliberately submit in non-identity order: the native sparse task pool
    // determines contested finite stock/access priority. Restore that exact
    // logical scheduling sequence using stable IDs, never native row handles.
    const unsigned schedule[]{2,0,1};
    for(const unsigned j:schedule){bool accepted=false;
        check(v::logistics_assign(a.log,a.owner,a.crew[j],dep,a.store,&accepted)==v::LOGISTICS_OK&&accepted,"three competing gather tasks");}
    for(unsigned i=0;i<5;++i)tick(a);
    for(unsigned j=0;j<3;++j){
        const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(a.w.ecs,a.crew[j],a.w.scene.local));
        check(t&&e::ecs_set(b.w.ecs,b.crew[j],b.w.scene.local,t)==e::ECS_OK,"crowd actor transform");
    }
    v::InventoryCheckpointRow stock[64]{};v::MovementCheckpointRow movement[8]{};v::LogisticsCheckpointRow rows[8]{};
    uint32_t sc{},mc{},tc{},rc{};uint64_t serial{},saved_tick{};
    check(v::inventory_checkpoint_collect(v::logistics_inventory(a.log),a.w,stock,64,&sc)&&
          v::movement_checkpoint_collect(a.actors,movement,8,&mc,&serial)&&
          v::logistics_checkpoint_collect(a.log,rows,8,&tc,nullptr,0,&rc,&saved_tick)&&tc==3&&!rc&&
          rows[0].actor==v::world_identity(a.w,a.crew[2])&&rows[1].actor==v::world_identity(a.w,a.crew[0]),"actual task sequence capture");
    check(v::inventory_checkpoint_restore(v::logistics_inventory(b.log),b.w,stock,sc,1<<20)&&
          v::movement_checkpoint_restore(b.actors,movement,mc,serial,1<<20),"restore crowd stock and reserved routes");
    const auto row=rows[2];rows[2]=rows[0];rows[2].sequence=2;v::LogisticsTask absent{};
    check(!v::logistics_checkpoint_restore(b.log,rows,tc,nullptr,0,saved_tick,1<<20)&&!v::logistics_task(b.log,b.crew[2],&absent),"duplicate actor/route reservation rejects whole candidate");
    rows[2]=row;
    check(v::logistics_checkpoint_restore(b.log,rows,tc,nullptr,0,saved_tick,1<<20),"restore contested tasks in native scheduling sequence");
    uint32_t done=0;
    for(unsigned i=0;i<3000;++i){
        tick(a);tick(b);done=0;
        for(unsigned j=0;j<3;++j){
            v::LogisticsTask ta{},tb{};const auto pa=pos(a,a.crew[j]),pb=pos(b,b.crew[j]);
            check(v::logistics_task(a.log,a.crew[j],&ta)&&v::logistics_task(b.log,b.crew[j],&tb)&&pa.x==pb.x&&pa.z==pb.z&&
                  ta.phase==tb.phase&&ta.status==tb.status&&ta.commit.tick==tb.commit.tick&&ta.commit.amount==tb.commit.amount&&
                  qty(a,a.crew[j],a.timber)==qty(b,b.crew[j],b.timber),"exact contention scheduling after restore");
            done+=tb.phase==v::LOGISTICS_COMPLETE&&!tb.release_pending;
        }
        check(remaining(a,0)==remaining(b,0)&&qty(a,a.store,a.timber)==qty(b,b.store,b.timber),"contested finite stock conserved");
        if(done==3)break;
    }
    if(done!=3)for(unsigned j=0;j<3;++j){v::LogisticsTask t{};v::logistics_task(b.log,b.crew[j],&t);fprintf(stderr,"checkpoint crowd task %u phase %u status %u stock %llu\n",j,unsigned(t.phase),unsigned(t.status),(unsigned long long)qty(b,b.crew[j],b.timber));}
    check(done==3&&remaining(b,0)==0&&qty(b,b.store,b.timber)==12,"three resumed workers deliver finite source once");
    shutdown(a);shutdown(b);
}
int main() {
    checkpoint_contention();
    checkpoint(false);checkpoint(true);
    harvest_placement_access();
    physical_handling();
    harvest_tree(false);harvest_tree(true);
    placement();
    delivery(false);
    delivery(true);
    haul_complete();
    haul_full_retry();
    haul_interrupted();
    haul_stale(true);
    haul_stale(false);
    haul_stock_race();
    blocked_retry(true);blocked_retry(false);
    shared_access_crowd(false);shared_access_crowd(true);opposing_close_haul();
    puts("logistics tests passed");
}
