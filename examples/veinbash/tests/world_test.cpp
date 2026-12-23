#include "simulation/world/world.hpp"
#include "asset_wait.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace v = veingine::examples::veinbash;
namespace e = veingine::ecs;
namespace s = veingine::scene;
namespace as = veingine::assets;
static void check(bool valid, const char *description) {
    if (!valid) { fprintf(stderr, "Veinbash placement: %s\n", description); exit(1); }
}
static void static_layout() {
    // All layout coordinates are authored. Two positive footprints overlap
    // the same cell; the decoration must not block its own cell. A path runs
    // through both and through an originally blocked terrain cell.
    constexpr char source[] =
        "return {version=3,prefabs={{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=1},footprint={width=.4,depth=.4}}"
    "}},map={columns=4,rows=4,cell_size=2,costs={3,3,3,3,3,3,3,3,0,3,3,3,3,3,3,3},starts={{id='start',building='hall',x=-3,z=-3}},objects={{mesh="
    "'tree.mesh',x=1,z=1,yaw=0,scale=2,width=.6,depth=.6},{mesh='rock.mesh',x=1.2,z=1,yaw=1,scale=1,width=.6,depth=.6},{mesh='herb.mesh',x=3,z=1,"
    "yaw=0,scale=1,width=0,depth=0}},paths={{x0=-3,z0=1,x1=3,z1=1,width=1,cost=1}}}}";
    v::Content c{};
    v::ContentLimits limits{64,65536,1<<20,65536,100000};
    char error[256]{};
    check(v::content_load(&c, source, sizeof(source)-1, limits, error, sizeof(error)), "layout fixture");
    v::World w{};
    const v::WorldConfig cfg{{8,32,32}, 1<<20};
    check(v::world_create(&w, &c, cfg), "layout world");
    uint16_t cost{}, base{};
    uint32_t tree{}, passable{}, path{}, blocked{}, offpath{};
    check(v::map_world_to_cell(w.map,1,1,&tree) &&
          v::map_world_to_cell(w.map,3,1,&passable) &&
          v::map_world_to_cell(w.map,-1,1,&path) &&
          v::map_world_to_cell(w.map,-3,1,&blocked) &&
          v::map_world_to_cell(w.map,1,3,&offpath), "layout cells");
    check(v::map_cell_cost(w.map,tree,&cost)&&cost==0&&v::map_base_cost(w.map,tree,&base)&&base==3,
          "static overlap blocks and path never modifies obstacle cell");
    check(v::map_cell_cost(w.map,passable,&cost)&&cost==1&&
          v::map_footprint_clear(w.map,3,1,.4,.4), "decoration passable and path cheaper");
    check(v::map_cell_cost(w.map,path,&cost)&&cost==1&&v::map_cell_cost(w.map,blocked,&cost)&&cost==0&&
          v::map_cell_cost(w.map,offpath,&cost)&&cost==3, "path constrained to traversable capsule");
    check(c.terrain.costs[path]==3&&c.terrain.costs[tree]==3, "content remains immutable");
    const auto tree_entity=v::world_map_object(w,0),rock_entity=v::world_map_object(w,1),herb_entity=v::world_map_object(w,2);
    const auto *stamp=v::world_placed_footprint(w,tree_entity);uint16_t contributors{};
    check(tree_entity.generation&&rock_entity.generation&&herb_entity.generation&&tree_entity!=rock_entity&&
          stamp&&stamp->active&&!v::world_placed_footprint(w,herb_entity)&&v::map_occupancy_count(w.map,tree,&contributors)&&contributors==2,
          "authored placements have one entity and distinct exact contributions");
    v::MapOccupancyChange release{};
    const auto revision_before=v::map_revision(w.map);
    check(v::world_prepare_occupancy_release(w,tree_entity,&release)&&
          !v::world_commit_occupancy_release(w,herb_entity,release)&&
          v::world_commit_occupancy_release(w,tree_entity,release)&&
          !v::world_commit_occupancy_release(w,tree_entity,release)&&
          v::map_revision(w.map)==revision_before&&v::map_occupancy_count(w.map,tree,&contributors)&&contributors==1,
          "single owner stamp release, overlapping blocker preserved, no unnecessary flow revision");
    e::EcsEntity owner{}, building{};
    check(v::world_add_player(&w,0,&owner)==e::ECS_OK&&
          v::world_place_headquarters(&w,owner,1,1,&building)==v::PLACEMENT_BLOCKED,
          "visible static object blocks construction");
    check(v::world_place_headquarters(&w,owner,3,1,&building)==v::PLACEMENT_OK&&
          v::world_remove_building(&w,building)&&v::map_cell_cost(w.map,tree,&cost)&&cost==0&&
          v::map_cell_cost(w.map,passable,&cost)&&cost==1,"dynamic overlay removal preserves static/path state");
    v::world_destroy(&w);
    // A manually supplied static object over an authored start cannot publish a
    // world. Validation uses the real raster, not an approximate pairwise test.
    const auto *original=c.objects;
    v::MapObject bad{"tree.mesh",-3,-3,0,1,.6,.6};
    c.objects=&bad;
    const auto n=c.object_count;
    c.object_count=1;
    check(!v::world_create(&w,&c,cfg)&&!w.ecs&&!w.map,"blocked authored start fails world transactionally");
    c.objects=original;
    c.object_count=n;
    v::content_destroy(&c);
}
int main(int argc, char **argv) {
    static_layout();
    check(argc == 3, "scenario root and key required");
    // These are test input budgets, not game defaults or definition count limits.
    v::ContentLimits limits{10000, 16 * 1024 * 1024, 16 * 1024 * 1024, 1024 * 1024, 1000000};
    auto *assets = as::asset_server_create({argv[1], 2, 1, 2, 1, 1024,
                                           limits.max_source_bytes, limits.max_host_bytes, 4096});
    as::AssetTypeId type{};
    as::AssetHandle handle{};
    as::AssetInfo info{};
    check(assets && as::asset_register(assets, v::content_asset_loader(&limits), &type) == as::ASSET_OK &&
          as::asset_request(assets, type, argv[2], 0, &handle) == as::ASSET_OK &&
          veinbash_test::wait_asset(assets, handle, &info, 5000) && info.state == as::ASSET_READY,
          "load validated scenario through AssetServer");
    const auto *loaded = static_cast<const v::Content *>(as::asset_get(assets, handle, type));
    check(loaded, "resident content");
    // Read-only phase: no mutation/pump/release on the server until world teardown.
    const auto &content = *loaded;
    check(content.building_count && content.start_count, "fixture defines a building and start sites");
    // Both players use the same definition; scenario data determines the footprint.
    const uint32_t definition = content.starts[0].building;
    const auto &def = *content.buildings[definition];
    const float start_x = content.starts[0].x, start_z = content.starts[0].z;
    check(content.map_width > prefab_width(def) * 4 && content.map_depth > prefab_depth(def) * 4,
          "fixture map has room for separated starts");
    v::World world{};
    const uint32_t base=content.object_count;
    check(base<=UINT32_MAX-4&&v::world_create(&world,&content,{{base+4,32,32},limits.max_host_bytes}),"world create");
    e::EcsEntity a{}, b{}, first{}, second{}, invalid{1,1};
    check(v::world_add_player(&world, definition, &a) == e::ECS_OK &&
          v::world_add_player(&world, definition, &b) == e::ECS_OK, "create two players");
    check(v::world_place_headquarters(&world, {}, 0, 0, &invalid) == v::PLACEMENT_INVALID && !invalid.generation,
          "stale player/clear output");
    check(v::world_place_headquarters(&world, a, content.map_width, 0, &invalid) == v::PLACEMENT_OUTSIDE_MAP,
          "reject footprint outside map");
    check(v::world_place_headquarters(&world, a, NAN, 0, &invalid) == v::PLACEMENT_INVALID,
          "reject nonfinite coordinate");
    check(e::ecs_stats(world.ecs).entities == base+2, "failures create no entity");
    const auto revision=v::map_revision(world.map);
    check(v::world_check_headquarters_placement(&world,a,start_x,start_z)==v::PLACEMENT_OK&&
          v::world_check_headquarters_placement(&world,a,content.map_width,0)==v::PLACEMENT_OUTSIDE_MAP&&
          v::map_revision(world.map)==revision&&e::ecs_stats(world.ecs).entities==base+2,"read-only HQ preflight matches placement");
    check(v::world_place_headquarters(&world, a, start_x, start_z, &first) == v::PLACEMENT_OK, "free position accepted");
    check(v::world_check_headquarters_placement(&world,b,start_x+prefab_width(def)*.5f,start_z)==v::PLACEMENT_OCCUPIED&&
          v::world_check_headquarters_placement(&world,a,start_x,start_z)==v::PLACEMENT_ALREADY_PLACED&&
          e::ecs_stats(world.ecs).entities==base+3,"preview reports real overlap and owning player's state");
    check(v::world_place_headquarters(&world, a, start_x + prefab_width(def)*2, start_z, &invalid) == v::PLACEMENT_ALREADY_PLACED,
          "one initial headquarters per player");
    check(v::world_place_headquarters(&world, b, start_x + prefab_width(def)*.5f, start_z, &invalid) == v::PLACEMENT_OCCUPIED,
          "overlapping footprints rejected");
    check(v::world_place_headquarters(&world, b, start_x + prefab_width(def)*1.5f, start_z, &second) == v::PLACEMENT_OK,
          "different location accepted");
    const auto *p = static_cast<const v::Player *>(e::ecs_get_const(world.ecs, b, world.player));
    v::BuildingView building_data{};const auto *building=v::world_building_view(world,second,&building_data);
    check(p && building && (p->headquarters == second) && (building->owner == b) &&
          building->definition == definition && v::world_health(world,second)==prefab_hp(def), "authoritative instance state");
    auto *hierarchy = s::hierarchy_create(base+4);
    check(hierarchy && s::hierarchy_update(hierarchy, world.ecs, world.scene) == s::HIERARCHY_OK,
          "real spatial scene hierarchy");
    const auto *global = static_cast<const s::GlobalTransform *>(e::ecs_get_const(world.ecs, second, world.scene.global));
    check(global && global->matrix.values[12] == start_x + prefab_width(def)*1.5f, "derived world position");
    check(e::ecs_stats(world.ecs).entities == base+4, "exactly two players and two buildings");
    check(v::world_add_player(&world, definition, &invalid) == e::ECS_LIMIT && !invalid.generation,
          "capacity refusal preserves state");
    const auto *first_stamp=v::world_placed_footprint(world,first);check(first_stamp&&first_stamp->active,"building owns stamped rectangle");
    const auto first_cell=first_stamp->cells.x0+first_stamp->cells.z0*v::map_columns(world.map);
    uint16_t count_before{},contributors{};check(v::map_occupancy_count(world.map,first_cell,&count_before)&&count_before>0,"installed original cell");
    // Simulate a broken native caller overwriting Transform directly. Removal
    // must use the installed rectangle, not erase a different owner's cells.
    auto *misplaced=static_cast<s::Transform *>(e::ecs_get(world.ecs,first,world.scene.local));
    check(misplaced,"live transform");
    misplaced->translation.x=start_x+prefab_width(def)*1.5f;
    check(v::world_remove_building(&world, first)&&
          v::map_occupancy_count(world.map,first_cell,&contributors)&&contributors+1==count_before&&
          v::world_placed_footprint(world,second)->active&&
          v::world_place_headquarters(&world, a, start_x, start_z, &invalid) == v::PLACEMENT_ALREADY_PLACED,
          "destruction does not restore free initial headquarters");
    s::hierarchy_destroy(hierarchy);
    v::world_destroy(&world);
    check(as::asset_release(assets, handle) == as::ASSET_OK, "release resident scenario");
    as::asset_server_destroy(assets);
    puts("Veinbash: data-driven initial placement, ownership, spatial state and rejection checks passed.");
}
