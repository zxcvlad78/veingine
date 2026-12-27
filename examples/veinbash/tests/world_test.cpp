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
#include <time.h>

namespace v = veingine::examples::veinbash;
namespace e = veingine::ecs;
namespace s = veingine::scene;
namespace as = veingine::assets;
static void check(bool valid, const char *description) {
    if (!valid) { fprintf(stderr, "Veinbash placement: %s\n", description); exit(1); }
}
static void live_motion_parity(v::World &w){
    const v::Motion motion{2,.25f};const v::Health positive{3};const v::Corpse body{1,false};
    e::EcsEntity actor{};
    check(e::ecs_spawn(w.ecs,{},&actor)==e::ECS_OK,"live motion empty actor");
    const auto parity=[&](e::EcsEntity entity,bool expected){
        const auto *old=v::world_motion(w,entity);
        if(!v::world_alive(w,entity))old=nullptr;
        const auto *actual=v::world_live_motion(w,entity);
        check(actual==old&&bool(actual)==expected,"live motion equals independent existing predicates");
    };
    parity(actor,false);
    check(e::ecs_add(w.ecs,actor,w.motion,&motion)==e::ECS_OK,"optional Motion");parity(actor,true);
    check(e::ecs_add(w.ecs,actor,w.health,&positive)==e::ECS_OK,"optional Health");parity(actor,true);
    const float hp[]{0,-1,NAN,3};
    for(float value:hp){const v::Health h{value};check(e::ecs_set(w.ecs,actor,w.health,&h)==e::ECS_OK,"health change");parity(actor,value>0);}
    check(e::ecs_add(w.ecs,actor,w.corpse,&body)==e::ECS_OK,"retained body may have positive health");parity(actor,false);
    check(e::ecs_remove(w.ecs,actor,w.corpse)==e::ECS_OK,"remove retained body marker");parity(actor,true);
    check(e::ecs_remove(w.ecs,actor,w.health)==e::ECS_OK,"remove optional health");parity(actor,true);
    check(e::ecs_remove(w.ecs,actor,w.motion)==e::ECS_OK,"remove motion");parity(actor,false);
    check(e::ecs_despawn(w.ecs,actor)==e::ECS_OK,"despawn mover");parity(actor,false);
    e::EcsEntity replacement{};
    check(e::ecs_spawn(w.ecs,{},&replacement)==e::ECS_OK&&replacement.index==actor.index&&replacement.generation!=actor.generation&&
          e::ecs_add(w.ecs,replacement,w.motion,&motion)==e::ECS_OK,"reused index is distinct native mover");
    parity(actor,false);parity(replacement,true);parity({},false);
    check(e::ecs_despawn(w.ecs,replacement)==e::ECS_OK,"release replacement fixture");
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
    live_motion_parity(w);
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
static uint64_t placement_clock(){timespec t{};check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"placement clock");return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;}
static void live_motion_benchmark(){
    constexpr uint32_t count=100000,repeats=20;
    constexpr char source[]="return {version=3,prefabs={"
        "{id='hall',components={health={hp=10},footprint={width=1,depth=1}}},"
        "{id='walker',components={health={hp=10},motion={speed=1,radius=.2}}}},"
        "map={columns=4,rows=4,cell_size=1,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},"
        "starts={{id='hall',building='hall',x=-.5,z=-.5}}}}";
    v::Content c{};v::World w{};char error[256]{};
    check(v::content_load(&c,source,sizeof(source)-1,{64,1<<20,1<<20,1<<16,100000},error,sizeof(error)),error);
    check(v::world_create(&w,&c,{{count,32,32},1<<20,64<<20}),"live motion benchmark world");
    auto *ids=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    check(ids&&v::world_spawn_prefab(w,*c.actors[0],{},count,ids)==e::ECS_OK,"100k actual native movers");
    for(unsigned mixed=0;mixed<2;++mixed){
        if(mixed){
            const v::Health dead{0};const v::Corpse body{1,false};
            for(uint32_t i=0;i<count;++i){e::EcsStatus status=e::ECS_OK;
                switch(i%5){case 0:status=e::ecs_remove(w.ecs,ids[i],w.health);break;
                    case 1:status=e::ecs_set(w.ecs,ids[i],w.health,&dead);break;
                    case 2:status=e::ecs_add(w.ecs,ids[i],w.corpse,&body);break;
                    case 3:status=e::ecs_remove(w.ecs,ids[i],w.motion);break;default:break;}
                check(status==e::ECS_OK,"actual mixed compositions");
            }
        }
        const auto old=[&](e::EcsEntity entity){const auto *m=v::world_motion(w,entity);return m&&v::world_alive(w,entity)?m:nullptr;};
        for(uint32_t i=0;i<count;++i)check(old(ids[i])==v::world_live_motion(w,ids[i]),"exact native pointer parity");
        double elapsed[2]{};uint64_t total[2]{};
        for(uint32_t k=0;k<repeats;++k)for(unsigned j=0;j<2;++j){
            const unsigned mode=(j+k)%2;uint64_t matched=0;const uint64_t start=placement_clock();
            if(mode)for(uint32_t i=0;i<count;++i)matched+=v::world_live_motion(w,ids[i])!=nullptr;
            else for(uint32_t i=0;i<count;++i)matched+=old(ids[i])!=nullptr;
            elapsed[mode]+=double(placement_clock()-start)*1e-6;total[mode]+=matched;
        }
        check(total[0]==total[1]&&total[0]==uint64_t(mixed?count*2/5:count)*repeats,"exact live movers across repetitions");
        printf("live motion %u mixed %u, old %.6f ms, combined %.6f ms, live %llu, allocated %zu\n",
            count,mixed,elapsed[0]/repeats,elapsed[1]/repeats,(unsigned long long)(total[0]/repeats),e::ecs_stats(w.ecs).allocated_bytes);
    }
    free(ids);v::world_destroy(&w);v::content_destroy(&c);
}
static void placement_batch_case(uint32_t population,uint32_t columns,uint32_t ring,bool benchmark){
    char source[1024]{};const int n=snprintf(source,sizeof(source),
        "local costs={} for i=1,%u do costs[i]=1 end return {version=3,prefabs={"
        "{id='hall',components={health={hp=10},footprint={width=1,depth=1}}},"
        "{id='walker',components={health={hp=10},motion={speed=1,radius=.5}}}},"
        "map={columns=%u,rows=%u,cell_size=1,costs=costs,starts={{id='hall',building='hall',x=-10.5,z=-10.5}}}}",
        columns*columns,columns,columns);
    check(n>0&&size_t(n)<sizeof(source),"batch fixture source");
    v::Content c{};char error[256]{};const v::ContentLimits lim{columns*columns,32<<20,32<<20,sizeof(source),20000000};
    check(v::content_load(&c,source,size_t(n),lim,error,sizeof(error)),error);
    v::World w{};const v::WorldConfig cfg{{population+4,32,32},16<<20};
    check(v::world_create(&w,&c,cfg),"batch world");e::EcsEntity owner{};
    check(v::world_add_player(&w,0,&owner)==e::ECS_OK,"batch owner");
    auto *ids=static_cast<e::EcsEntity *>(malloc(size_t(population)*sizeof(e::EcsEntity)));
    check(ids&&v::world_spawn_prefab(w,*c.actors[0],{},population,ids)==e::ECS_OK,"native bulk movers");
    const float cx=.5f,cz=float(columns)/4+.5f;
    for(uint32_t i=0;i<population;++i){s::Transform t{};
        t.translation=i? s::Vec3{float(i%columns)-float(columns)*.5f+.5f,0,float(i/columns)-float(columns)*.5f+.5f}:s::Vec3{cx,0,cz};
        check(e::ecs_set(w.ecs,ids[i],w.scene.local,&t)==e::ECS_OK,"actual actor positions");
    }
    check(e::ecs_entity_count(w.ecs)==population+1&&e::ecs_entity_count(w.ecs)==e::ecs_stats(w.ecs).entities,"O(1) live count parity");
    const uint32_t count=(ring*2+1)*(ring*2+1);v::PlacementStatus baseline[441]{},batched[441]{};
    check(count<=441,"bounded test candidates");
    struct Sweep{v::World *world;e::EcsEntity owner;float x,z;uint32_t ring;v::PlacementStatus *out;};
    auto evaluate=[](void *opaque){auto &q=*static_cast<Sweep *>(opaque);uint32_t i=0;
        const int r=int(q.ring);for(int dz=-r;dz<=r;++dz)for(int dx=-r;dx<=r;++dx)
            q.out[i++]=v::world_check_headquarters_placement(q.world,q.owner,q.x+float(dx),q.z+float(dz));
    };
    Sweep sweep{&w,owner,cx,cz,ring,baseline};const auto revision=v::map_revision(w.map);
    const auto before=v::world_placement_stats(w);const auto start=placement_clock();evaluate(&sweep);const auto direct_time=placement_clock()-start;
    const auto direct=v::world_placement_stats(w);sweep.out=batched;const auto begin=placement_clock();
    check(v::world_placement_batch(&w,evaluate,&sweep),"scoped actor snapshot");const auto batch_time=placement_clock()-begin;
    const auto after=v::world_placement_stats(w);
    check(memcmp(baseline,batched,size_t(count)*sizeof(baseline[0]))==0&&after.snapshot_builds-direct.snapshot_builds==1&&
          after.actor_visits-direct.actor_visits==population&&v::map_revision(w.map)==revision,"batch agrees exactly with live candidate statuses and one scan");
    check(baseline[count/2]==v::PLACEMENT_OCCUPIED&&baseline[count/2+1]==v::PLACEMENT_OK,"exact touching edges do not share cells");
    printf("Placement %u actual actors, %u candidates: direct %llu visits %.3fms, batch %llu visits %.3fms, bitset %zuB\n",population,count,
           static_cast<unsigned long long>(direct.actor_visits-before.actor_visits),double(direct_time)/1e6,
           static_cast<unsigned long long>(after.actor_visits-direct.actor_visits),double(batch_time)/1e6,after.snapshot_bytes);
    if(!benchmark){
        // A dead but retained body remains tangible; the prior snapshot cannot
        // leak across a later move or health mutation. Confirm remains live.
        s::Transform moved{};moved.translation={cx+1,0,cz};const v::Health dead{0};
        check(e::ecs_set(w.ecs,ids[0],w.scene.local,&moved)==e::ECS_OK&&e::ecs_set(w.ecs,ids[0],w.health,&dead)==e::ECS_OK&&
              v::world_check_headquarters_placement(&w,owner,cx,cz)==v::PLACEMENT_OK&&
              v::world_check_headquarters_placement(&w,owner,cx+1,cz)==v::PLACEMENT_OCCUPIED,"new live position and dead-body footprint after scope");
        sweep.out=baseline;evaluate(&sweep);sweep.out=batched;check(v::world_placement_batch(&w,evaluate,&sweep)&&
              memcmp(baseline,batched,size_t(count)*sizeof(baseline[0]))==0,"fresh batch after movement and death");
        const v::Motion invalid{1,-1};check(e::ecs_set(w.ecs,ids[population-1],w.motion,&invalid)==e::ECS_OK,"malformed native radius fixture");
        sweep.out=baseline;evaluate(&sweep);sweep.out=batched;check(v::world_placement_batch(&w,evaluate,&sweep)&&
              memcmp(baseline,batched,size_t(count)*sizeof(baseline[0]))==0&&baseline[count/2]==v::PLACEMENT_INVALID&&baseline[count/2+1]==v::PLACEMENT_OCCUPIED,
              "actor prefix occupancy precedes malformed radius exactly as live");
        const size_t exact=v::map_allocated_bytes(w.map);v::world_destroy(&w);
        check(v::world_create(&w,&c,{{8,32,32},exact})&&v::world_add_player(&w,0,&owner)==e::ECS_OK&&v::world_placement_stats(w).snapshot_bytes==0,"no extra allocation beyond terrain budget");
        sweep={&w,owner,cx,cz,ring,baseline};evaluate(&sweep);sweep.out=batched;
        check(v::world_placement_batch(&w,evaluate,&sweep)&&memcmp(baseline,batched,size_t(count)*sizeof(baseline[0]))==0,"zero-bitset budget uses exact live fallback");
    }
    free(ids);v::world_destroy(&w);v::content_destroy(&c);
}
int main(int argc, char **argv) {
    if(argc==2&&!strcmp(argv[1],"--live-motion-bench")){live_motion_benchmark();return 0;}
    if(argc==2&&!strcmp(argv[1],"--placement-bench")){placement_batch_case(128,64,8,true);placement_batch_case(128,64,10,true);placement_batch_case(100000,512,8,true);placement_batch_case(100000,512,10,true);return 0;}
    static_layout();placement_batch_case(128,64,8,false);placement_batch_case(128,64,10,false);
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
