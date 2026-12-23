#include "../logistics.hpp"
#include "../map.hpp"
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
    "local costs={} for i=1,400 do costs[i]=1 end return {version=2,"
    "resources={{id='axe',name='Axe',unit_mass=1},{id='plank',name='Plank',unit_mass=1},{id='timber',name='"
    "Timber',unit_mass=2}},"
    "actors={{id='worker',name='Worker',mesh='worker.mesh',hp=100,speed=3,radius=.2},"
    "{id='unarmed',name='Unarmed',mesh='worker.mesh',hp=100,speed=3,radius=.2}},"
    "buildings={{id='sawmill',name='Sawmill',mesh='sawmill.mesh',hp=100,width=1,depth=1},"
    "{id='store',name='Store',mesh='store.mesh',hp=100,width=1,depth=1}},"
    "map={columns=20,rows=20,cell_size=1,costs=costs,starts={{id='hall',building='store',x=-5.5,z=-5.5}}}}";
struct Fixture {
    v::Content c;
    v::EconomyActor actors_def[2];
    v::EconomyBuilding buildings[2];
    v::EconomyDeposit deposits[2];
    v::ResourceAmount inputs[1], outputs[1];
    v::EconomyRecipe recipes[1];
    v::EconomyDefinitions defs;
    v::World w;
    v::Actors *actors;
    v::Logistics *log;
    e::EcsEntity owner, other, worker, unarmed, store, mill, site;
    uint32_t timber, tool, plank;
};
struct HaulSeed {
    uint64_t source_timber{}, carried_timber{}, site_planks{}, site_timber{};
};
static void fixture(Fixture &f, bool storage_full, const HaulSeed *haul = nullptr,uint64_t retry_ns=0) {
    char error[256]{};
    check(v::content_load(&f.c, source, sizeof(source) - 1, limits, error, sizeof(error)), "content");
    uint32_t worker{}, unarmed{}, store{}, mill{};
    check(
        v::content_find_resource(f.c, "timber", &f.timber) && v::content_find_resource(f.c, "axe", &f.tool) &&
            v::content_find_resource(f.c, "plank", &f.plank) &&
            v::content_find_actor(f.c, "worker", &worker) &&
            v::content_find_actor(f.c, "unarmed", &unarmed) &&
            v::content_find_building(f.c, "store", &store) && v::content_find_building(f.c, "sawmill", &mill),
        "stable keys");
    f.actors_def[worker] = {3, 5, f.tool};
    f.actors_def[unarmed] = {3, 5, v::inventory_no_tool};
    f.buildings[store] = {storage_full ? 1u : 20u, 50, 2, 0, 1.1f};
    f.buildings[mill] = {20, 50, 2, 0, 1.1f};
    f.deposits[0] = {f.timber, f.tool, 5, UINT64_C(400000000), 3.5f, -5.5f, 1.1f};
    f.deposits[1] = {f.timber, f.tool, 5, UINT64_C(400000000), 3.5f, 5.5f, 1.1f};
    f.inputs[0] = {f.timber, 2};
    f.outputs[0] = {f.plank, 3};
    f.recipes[0] = {mill, UINT64_C(600000000), f.inputs, f.outputs, 1, 1};
    f.defs.content = &f.c;
    f.defs.blocked_retry_ns=retry_ns;
    f.defs.actors = f.actors_def;
    f.defs.actor_count = 2;
    f.defs.buildings = f.buildings;
    f.defs.building_count = 2;
    f.defs.deposits = f.deposits;
    f.defs.deposit_count = 2;
    f.defs.recipes = f.recipes;
    f.defs.recipe_count = 1;
    check(v::world_create(&f.w, &f.c, {{32, 32, 32}, 1 << 20}), "world");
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
        check(v::world_place_building(&f.w, f.owner, mill, 5.5f, -5.5f, &f.site) == v::PLACEMENT_OK,
              "owned unfinished site");
    const v::ActorSpawn spawn{f.owner, worker, -1.5f, -5.5f}, bare{f.owner, unarmed, -1.5f, 0.5f};
    check(v::actors_spawn(f.actors, &spawn, 1, &f.worker) == v::ACTORS_OK &&
              v::actors_spawn(f.actors, &bare, 1, &f.unarmed) == v::ACTORS_OK,
          "spawn");
    check(v::logistics_register_actor(f.log, f.worker) == v::INVENTORY_OK &&
              v::logistics_register_actor(f.log, f.unarmed) == v::INVENTORY_OK &&
              v::logistics_register_building(f.log, f.store) == v::INVENTORY_OK &&
              v::logistics_register_building(f.log, f.mill) == v::INVENTORY_OK,
          "inventory attached");
    auto *stock = v::logistics_inventory(f.log);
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
        uint32_t cell{};
        check(v::map_world_to_cell(f.w.map, 3.5f, 5.5f, &cell) && v::map_set_cost(f.w.map, cell, 0),
              "block target");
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
    f.buildings[def].access_x=.6f;
    check(!v::logistics_storage_placement_clear(f.log,def,0.f,8.5f), "access inside rasterized candidate");
    shutdown(f);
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
    auto *site = static_cast<v::Building *>(e::ecs_get(f.w.ecs, f.site, f.w.building));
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
    const auto *worker=static_cast<const v::Actor *>(e::ecs_get_const(f.w.ecs,f.worker,f.w.actor));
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

int main() {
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
    puts("logistics tests passed");
}
