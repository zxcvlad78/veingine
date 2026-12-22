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
    e::EcsEntity owner, other, worker, unarmed, store, mill;
    uint32_t timber, tool, plank;
};
static void fixture(Fixture &f, bool storage_full) {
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
int main() {
    placement();
    delivery(false);
    delivery(true);
    puts("logistics tests passed");
}
