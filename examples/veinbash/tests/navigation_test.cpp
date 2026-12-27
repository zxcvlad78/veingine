#include "simulation/world/map.hpp"
#include "simulation/actors/navigation.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::examples::veinbash;
namespace {
void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Veinbash navigation: %s\n", label);
        exit(1);
    }
}
constexpr size_t budget = 1 << 20;
TerrainMap *make(const uint16_t *costs, uint32_t columns, uint32_t rows) {
    auto *map = map_create({columns, rows, 1, costs}, budget);
    check(map, "create map");
    return map;
}
uint64_t trace(FlowField *field, TerrainMap *map, uint32_t start, uint32_t goal) {
    uint32_t cell = start;
    uint64_t accumulated = 0, expected = 0;
    for (uint32_t i = 0; i < map_cell_count(map); ++i) {
        uint32_t next = UINT32_MAX;
        uint64_t distance = UINT64_MAX;
        const auto status = flow_next(field, map, cell, &next, &distance);
        if (!i)
            expected = distance;
        if (status == FlowStatus::reached) {
            check(cell == goal && next == goal && distance == 0 && accumulated == expected,
                  "trace reached exact goal with optimal cost");
            return accumulated;
        }
        check(status == FlowStatus::step && next < map_cell_count(map), "trace step");
        const auto cols = map_columns(map);
        const int dx = int(cell % cols) - int(next % cols), dz = int(cell / cols) - int(next / cols);
        check(abs(dx) + abs(dz) == 1, "orthogonal step never crosses a row boundary");
        uint16_t cost = 0;
        uint32_t after{};
        uint64_t remaining{};
        check(map_cell_cost(map, next, &cost) && cost &&
                  (flow_next(field, map, next, &after, &remaining) == FlowStatus::step || next == goal) &&
                  distance == uint64_t(cost) + remaining,
              "strictly descending shortest route");
        accumulated += cost;
        cell = next;
    }
    check(false, "route cycle");
    return 0;
}
void obstacles() {
    uint16_t costs[25];
    for (auto &c : costs)
        c = 1;
    for (uint32_t z = 0; z < 4; ++z)
        costs[2 + 5 * z] = 0;
    auto *map = make(costs, 5, 5);
    auto *field = flow_create(25, budget);
    check(map_footprints_share_cells(map, -2.25f, 0, .25f, .25f, -1.75f, 0, .25f, .25f),
          "geometrically separate footprints share raster cell");
    check(!map_footprints_share_cells(map, -1.75f, 0, .5f, .5f, -1.25f, 0, .5f, .5f),
          "touching grid boundary does not share cells");

    check(field && flow_build(field, map, 4), "build shared field around ridge");
    check(trace(field, map, 0, 4) == 12 && trace(field, map, 15, 4) == 9,
          "multiple starts share one optimal field");
    uint32_t cell = 77;
    check(map_world_to_cell(map, -2.5f, -2.5f, &cell) && cell == 0 &&
              !map_world_to_cell(map, 2.5f, 0, &cell) && cell == 0 && !map_world_to_cell(map, NAN, 0, &cell),
          "inclusive minimum, exclusive maximum, invalid coordinates");
    for (uint32_t i = 0; i < 25; ++i) {
        float x{}, z{};
        check(map_cell_center(map, i, &x, &z) && map_world_to_cell(map, x, z, &cell) && cell == i,
              "cell-center roundtrip");
    }
    const auto revision = map_revision(map);
    check(map_set_cost(map, 22, 0) && map_revision(map) == revision + 1 && map_set_cost(map, 22, 0) &&
              map_revision(map) == revision + 1,
          "effective terrain change bumps revision once");
    uint32_t next = 71;
    uint64_t distance = 92;
    check(flow_next(field, map, 0, &next, &distance) == FlowStatus::stale && next == 71 && distance == 92,
          "stale field never exposes old step");
    check(flow_build(field, map, 4) &&
              flow_next(field, map, 0, &next, &distance) == FlowStatus::unreachable && next == 71 &&
              distance == 92,
          "sealed ridge no path");
    auto *foreign = make(costs, 5, 5);
    check(flow_next(field, foreign, 0, &next) == FlowStatus::stale, "foreign map identity rejected");
    map_destroy(foreign);
    check(map_set_cost(map, 22, 7), "restore weighted gap base terrain");
    float x{}, z{};
    check(map_cell_center(map, 22, &x, &z) && map_footprint_clear(map, x, z, 1, 1), "gap footprint clear");
    check(map_block_footprint(map, x, z, 1, 1, true) && map_block_footprint(map, x, z, 1, 1, true),
          "overlapping blockers");
    uint16_t effective = 0, base = 0;
    check(map_cell_cost(map, 22, &effective) && !effective && map_base_cost(map, 22, &base) && base == 7,
          "dynamic overlay preserves base terrain cost");
    check(map_block_footprint(map, x, z, 1, 1, false) && map_cell_cost(map, 22, &effective) && !effective,
          "remove only one blocker");
    check(map_block_footprint(map, x, z, 1, 1, false) && map_cell_cost(map, 22, &effective) && effective == 7,
          "last blocker restores base cost");
    const auto rev = map_revision(map);
    check(!map_block_footprint(map, x, z, 1, 1, false) && map_revision(map) == rev &&
              !map_block_footprint(map, x, z, 100, 1, true) && map_revision(map) == rev,
          "overlay failure atomic");
    check(!flow_build(field, map, 2) && flow_next(field, map, 0, &next) == FlowStatus::invalid,
          "blocked goal invalidates old field");
    flow_destroy(field);
    map_destroy(map);
}
void occupancy_transactions(){
    const uint16_t costs[]{7,1,1,1,1,1,1,0,1,1,1,1,1,1,1,1,1,1,1,0};
    auto *map=make(costs,5,4);auto *foreign=make(costs,5,4);
    TerrainCellRect first{};check(map_footprint_cells(map,-1.5f,-1,2,2,&first)&&first.x0==0&&first.x1==2&&first.z0==0&&first.z1==2,"exact raster saved from physical footprint");
    const TerrainCellRect moved{1,0,3,2},overlap{2,0,4,2},blocked{4,3,5,4},empty{4,0,5,1},invalid{0,0,6,2};
    auto count=[&](uint32_t x,uint32_t z){uint16_t out{};check(map_occupancy_count(map,x+z*5,&out),"read independent overlay count");return out;};
    const auto start=map_revision(map);
    check(map_replace_occupancy(map,nullptr,&first)&&map_revision(map)==start+1,"install opens occupancy transaction once");
    auto *field=flow_create(map_cell_count(map),budget);uint32_t step{};
    check(field&&flow_build(field,map,4),"shared route survives count-only changes");
    check(map_replace_occupancy(map,nullptr,&first)&&map_revision(map)==start+1&&count(0,0)==2&&
          flow_next(field,map,9,&step)==FlowStatus::step&&step==4,"same raster second owner does not invalidate real flow");
    MapOccupancyChange stale{};check(map_prepare_occupancy_change(map,&first,nullptr,&stale),"prepared release");
    check(map_replace_occupancy(map,nullptr,&first)&&map_revision(map)==start+1&&count(0,0)==3&&
          !map_commit_occupancy_change(map,stale)&&!map_commit_occupancy_change(foreign,stale)&&count(0,0)==3,
          "count-only mutation and foreign map reject prepared changes");
    check(map_replace_occupancy(map,&first,nullptr)&&map_replace_occupancy(map,&first,nullptr)&&count(0,0)==1&&map_revision(map)==start+1,"remaining owner preserved");
    const auto before_base=map_revision(map);
    check(map_replace_occupancy(map,nullptr,&blocked)&&count(4,3)==1&&map_revision(map)==before_base&&
          map_replace_occupancy(map,&blocked,nullptr)&&count(4,3)==0&&map_revision(map)==before_base,
          "overlay on permanently blocked ground does not invalidate routes");
    check(map_replace_occupancy(map,nullptr,&overlap)&&flow_next(field,map,9,&step)==FlowStatus::stale,"effective occupancy invalidates real flow");
    flow_destroy(field);
    const auto before_move=map_revision(map);MapOccupancyChange move{};
    check(map_prepare_occupancy_change(map,&first,&moved,&move)&&move.changed&&move.effective_changed&&
          map_revision(map)==before_move&&count(0,0)==1&&count(2,0)==1,"prepared relocation is read-only");
    check(map_commit_occupancy_change(map,move)&&map_revision(map)==before_move+1&&
          count(0,0)==0&&count(0,1)==0&&count(1,0)==1&&count(1,1)==1&&count(2,0)==2&&count(2,1)==2&&count(3,0)==1,
          "relocation applies old-only/new-only delta and preserves intersection/other owners");
    uint16_t restored{};check(map_cell_cost(map,0,&restored)&&restored==7,"old footprint restores authored weighted cost");
    const auto before_fail=map_revision(map);
    MapOccupancyChange failed{};failed.map_identity=123;
    check(!map_prepare_occupancy_change(map,&first,&moved,&failed)&&failed.map_identity==123&&
          !map_replace_occupancy(map,&moved,&invalid)&&!map_replace_occupancy(map,&empty,nullptr)&&
          map_revision(map)==before_fail&&count(1,0)==1&&count(2,0)==2,"invalid/underflow transaction writes nothing");
    check(map_replace_occupancy(map,&moved,&moved)&&map_revision(map)==before_fail&&count(2,0)==2,"identical footprint stays unchanged");
    check(map_replace_occupancy(map,&moved,nullptr)&&count(1,0)==0&&count(2,0)==1&&count(3,0)==1&&map_revision(map)==before_fail+1,
          "final harvest releases exact moved stamp, not original or neighbour");
    check(map_replace_occupancy(map,&overlap,nullptr)&&count(2,0)==0&&count(3,0)==0,"last surviving owner releases independently");
    check(!map_replace_occupancy(map,&overlap,nullptr),"double release rejected");
    // Saturation is possible when many overlapping owners share a raster;
    // failed destination must not first remove a valid source contribution.
    const TerrainCellRect source{0,0,1,1},destination{4,0,5,1};
    check(map_replace_occupancy(map,nullptr,&source),"source for saturation test");
    for(uint32_t n=0;n<UINT16_MAX;++n)check(map_replace_occupancy(map,nullptr,&destination),"bounded count increment");
    const auto saturated=map_revision(map);
    check(!map_replace_occupancy(map,&source,&destination)&&count(0,0)==1&&count(4,0)==UINT16_MAX&&
          map_revision(map)==saturated,"overflow preflight leaves source and saturated destination intact");
    check(map_replace_occupancy(map,&destination,&destination)&&map_revision(map)==saturated,"saturated shared intersection is unchanged, not overflow");
    for(uint32_t n=0;n<UINT16_MAX;++n)check(map_replace_occupancy(map,&destination,nullptr),"bounded count release");
    check(count(4,0)==0&&map_revision(map)==saturated+1&&map_replace_occupancy(map,&source,nullptr),"only final count removal changes topology");
    map_destroy(map);map_destroy(foreign);
}
void occupancy_reference(){
    constexpr uint32_t cols=9,rows=7,owners=21;
    uint16_t costs[cols*rows],reference[cols*rows]{};for(uint32_t i=0;i<cols*rows;++i)costs[i]=i%7?1:0;
    TerrainCellRect stamps[owners]{};bool active[owners]{};auto *map=make(costs,cols,rows);uint32_t seed=9871;
    auto random=[&](){seed=seed*1664525u+1013904223u;return seed;};
    for(uint32_t iteration=0;iteration<2000;++iteration){
        const uint32_t owner=random()%owners,x=random()%cols,z=random()%rows;
        const TerrainCellRect next{x,z,x+1+random()%(cols-x),z+1+random()%(rows-z)};
        const bool installed=random()%3!=0;
        uint16_t previous[cols*rows];memcpy(previous,reference,sizeof(previous));
        auto adjust=[&](const TerrainCellRect &r,int delta){for(uint32_t iz=r.z0;iz<r.z1;++iz)for(uint32_t ix=r.x0;ix<r.x1;++ix)reference[ix+iz*cols]=uint16_t(int(reference[ix+iz*cols])+delta);};
        if(active[owner])adjust(stamps[owner],-1);
        if(installed)adjust(next,1);
        bool changed=false;for(uint32_t i=0;i<cols*rows;++i)changed|=costs[i]&&((previous[i]==0)!=(reference[i]==0));
        const auto revision=map_revision(map);
        check(map_replace_occupancy(map,active[owner]?&stamps[owner]:nullptr,installed?&next:nullptr)&&
              map_revision(map)==revision+uint64_t(changed),"exact effective revision equals independent model");
        stamps[owner]=next;active[owner]=installed;
        for(uint32_t i=0;i<cols*rows;++i){uint16_t count{},cost{};check(map_occupancy_count(map,i,&count)&&count==reference[i]&&
            map_cell_cost(map,i,&cost)&&cost==(reference[i]?0:costs[i]),"every cell matches independently accumulated owner stamps");}
    }
    map_destroy(map);
}
void weighted() {
    const uint16_t costs[]{1, 9, 1, 1, 1, 1};
    auto *map = make(costs, 3, 2);
    auto *field = flow_create(6, budget);
    uint32_t next{};
    check(field && flow_build(field, map, 2) && flow_next(field, map, 0, &next) == FlowStatus::step &&
              next == 3,
          "weighted search chooses cheap detour");
    check(trace(field, map, 0, 2) == 4 && trace(field, map, 1, 2) == 1, "edge cost is destination cost");
    flow_destroy(field);
    map_destroy(map);
}
void radius() {
    uint16_t costs[49];
    for (auto &cost : costs)
        cost = 1;
    for (uint32_t z = 0; z < 7; ++z)
        if (z != 3)
            costs[3 + z * 7] = 0;
    auto *map = make(costs, 7, 7);
    auto *field = flow_create(49, budget);
    const uint32_t start = 1 + 3 * 7, target = 5 + 3 * 7;
    uint32_t next{};
    check(flow_build(field, map, target, .5f) && trace(field, map, start, target) == 4,
          "exactly one-cell-wide footprint fits gap");
    check(flow_build(field, map, target, .51f) &&
              flow_next(field, map, start, &next) == FlowStatus::unreachable,
          "larger footprint cannot pass one-cell gap");
    check(flow_build(field, map, target, 0) && trace(field, map, start, target) == 4, "point route restored");
    check(!flow_build(field, map, target, NAN) && !flow_build(field, map, target, 100),
          "invalid clearance rejected");
    check(!map_footprint_clear(map, 0, 0, 1.02f, 1.02f) && map_footprint_clear(map, 0, 0, 1, 1),
          "actual footprint respects blocked boundary contact");
    flow_destroy(field);
    map_destroy(map);
}
void fractional_grid_clearance(){
    constexpr uint32_t cols=7,rows=5;uint16_t costs[cols*rows];for(uint32_t i=0;i<cols*rows;++i)costs[i]=i%9?1:0;
    const float size=.3f;auto *map=map_create({cols,rows,size,costs},budget);auto *field=flow_create(cols*rows,budget);
    check(map&&field,"fractional grid");
    const float radii[]{nextafterf(size*.5f,0),size*.5f,nextafterf(size*.5f,INFINITY),size*1.5f};
    for(float radius:radii)for(uint32_t cell=0;cell<cols*rows;++cell){float x{},z{};check(map_cell_center(map,cell,&x,&z),"physical center");
        const bool physical=map_bounds_clear(map,double(x)-radius,double(z)-radius,double(x)+radius,double(z)+radius);
        check(flow_build(field,map,cell,radius)==physical,"fractional grid field and actual rounded center raster agree");}
    flow_destroy(field);map_destroy(map);
}
void integral_clearance_windows(){
    // Non-square maps, radii crossing multiple cell edges, exact boundary
    // contact, occupancy mutation and field reuse. Direct raster is the
    // independent footprint oracle, not the optimized sliding window.
    constexpr uint32_t dimensions[][2]{{13,17},{17,13},{3,21},{21,3}};
    const float radii[]{.25f,.5f,nextafterf(.5f,INFINITY),1.5f,2.25f,3.5f,6.f};
    for(const auto &dims:dimensions){
        const uint32_t cols=dims[0],rows=dims[1],count=cols*rows;
        uint16_t costs[13*17]{};
        for(uint32_t i=0;i<count;++i)costs[i]=uint16_t(1+(i%3));
        auto *map=make(costs,cols,rows);auto *field=flow_create(count,budget);
        check(map&&field,"integral clearance fixture");
        for(unsigned revision=0;revision<3;++revision){
            if(revision==1)check(map_set_cost(map,cols*(rows/2)+cols/2,0),"integral clearance mutation");
            if(revision==2)check(map_set_cost(map,cols*(rows/2)+cols/2,3),"integral clearance restore");
            for(float radius:radii)for(uint32_t cell=0;cell<count;++cell){
                float x{},z{};check(map_cell_center(map,cell,&x,&z),"integral physical center");
                const bool expected=map_bounds_clear(map,double(x)-radius,double(z)-radius,double(x)+radius,double(z)+radius);
                check(flow_build(field,map,cell,radius)==expected,"integral clearance matches independent raster");
            }
        }
        flow_destroy(field);map_destroy(map);
    }
}
void compare_reference() {
    // Independent Bellman-Ford reference on a small deterministic weighted
    // terrain validates all reachable starts and several different goals.
    constexpr uint32_t cols = 8, rows = 7, count = cols * rows;
    uint16_t costs[count];
    uint32_t random = 17;
    for (auto &c : costs) {
        random = random * 1664525u + 1013904223u;
        c = uint16_t((random >> 24) % 10);
    }
    auto *map = make(costs, cols, rows);
    auto *field = flow_create(count, budget);
    for (uint32_t goal = 0; goal < count; goal += 11) {
        check(map_set_cost(map, goal, 1), "reference passable goal");
        costs[goal] = 1;
        uint64_t reference[count];
        for (auto &d : reference)
            d = UINT64_MAX;
        reference[goal] = 0;
        for (uint32_t pass = 0; pass < count; ++pass) {
            bool changed = false;
            for (uint32_t from = 0; from < count; ++from) {
                if (!costs[from])
                    continue;
                const uint32_t x = from % cols, z = from / cols;
                const uint32_t neighbors[]{x ? from - 1 : count, x + 1 < cols ? from + 1 : count,
                                           z ? from - cols : count, z + 1 < rows ? from + cols : count};
                for (uint32_t to : neighbors)
                    if (to < count && costs[to] && reference[to] != UINT64_MAX &&
                        reference[to] + costs[to] < reference[from]) {
                        reference[from] = reference[to] + costs[to];
                        changed = true;
                    }
            }
            if (!changed)
                break;
        }
        check(flow_build(field, map, goal), "reference field build");
        for (uint32_t from = 0; from < count; ++from) {
            uint32_t next = 97;
            uint64_t d = 98;
            const auto result = flow_next(field, map, from, &next, &d);
            if (reference[from] == UINT64_MAX)
                check(result == FlowStatus::unreachable && next == 97 && d == 98,
                      "reference disconnected cell");
            else
                check((result == FlowStatus::step || result == FlowStatus::reached) && d == reference[from] &&
                          trace(field, map, from, goal) == d,
                      "matches independent shortest-path cost");
        }
    }
    flow_destroy(field);
    map_destroy(map);
}
void shared_tree_destinations(){
    // Weighted, connected routes on both sides of a wall. Verify all pairs
    // against cardinal adjacency and monotone rank; no per-target field.
    constexpr uint32_t cols=7,rows=7,count=cols*rows;
    uint16_t costs[count];
    for(uint32_t i=0;i<count;++i)costs[i]=uint16_t(1+(i%5));
    for(uint32_t z=0;z<rows-1;++z)costs[3+z*cols]=0;
    auto *map=make(costs,cols,rows);auto *field=flow_create(count,budget);
    const uint32_t root=5+3*cols;
    check(field&&flow_build(field,map,root,.35f),"formation anchor field");
    const auto bytes=flow_allocated_bytes(field);
    check(flow_prepare_tree(field,map)&&flow_prepare_tree(field,map)&&flow_allocated_bytes(field)==bytes,
          "shared tree uses completed heap buffers only");
    for(uint32_t from=0;from<count;++from)for(uint32_t dest=0;dest<count;++dest){
        uint32_t ignored{};
        if(flow_next(field,map,from,&ignored)==FlowStatus::unreachable||
           flow_next(field,map,dest,&ignored)==FlowStatus::unreachable)continue;
        uint32_t cell=from;uint64_t prior=UINT64_MAX,actual_cost=0,reported_cost=UINT64_MAX;
        check(flow_path_cost(field,map,from,dest,&reported_cost),"actual numeric tree path cost");
        bool reached=false;
        for(uint32_t i=0;i<count;++i){
            uint32_t next{};uint64_t rank{};
            const auto result=flow_step_to(field,map,cell,dest,&next,&rank);
            check(rank<prior,"tree step strictly descends slot-specific phase rank");
            if(result==FlowStatus::reached){check(cell==dest&&next==dest&&rank==0,"exact arbitrary destination");reached=true;break;}
            check(result==FlowStatus::step&&next<count&&costs[next]&&
                  abs(int(cell%cols)-int(next%cols))+abs(int(cell/cols)-int(next/cols))==1,
                  "tree edge stays on cardinal traversable terrain");
            actual_cost+=costs[next];prior=rank;cell=next;
        }
        check(reached&&actual_cost==reported_cost,"every reachable pair terminates with exact weighted cost in both directions");
    }
    uint32_t out=123;uint64_t progress=456;
    check(map_set_cost(map,root-1,0)&&flow_step_to(field,map,0,1,&out,&progress)==FlowStatus::stale&&
          flow_check_to(field,map,0,1,&progress)==FlowStatus::stale&&
          out==123&&progress==456&&!flow_prepare_tree(field,map),"stale tree never exposes intervals or status-only rank");
    check(flow_build(field,map,root,.35f)&&flow_step_to(field,map,0,1,&out,&progress)==FlowStatus::invalid&&
          flow_check_to(field,map,0,1,&progress)==FlowStatus::invalid&&progress==456&&
          flow_prepare_tree(field,map)&&flow_step_to(field,map,0,1,&out,&progress)==FlowStatus::step,
          "tree index explicitly rebuilt after terrain revision");
    progress=789;
    check(flow_check_to(field,map,count,1,&progress)==FlowStatus::invalid&&
          flow_check_to(field,map,0,count,&progress)==FlowStatus::invalid&&
          flow_check_to(nullptr,map,0,1,&progress)==FlowStatus::invalid&&
          flow_check_to(field,nullptr,0,1,&progress)==FlowStatus::invalid&&progress==789,"invalid status-only queries preserve output");
    auto *foreign=make(costs,cols,rows);
    check(flow_check_to(field,foreign,0,1,&progress)==FlowStatus::stale&&progress==789,"foreign map status-only rejection");
    map_destroy(foreign);
    flow_destroy(field);map_destroy(map);
}
// Same deterministic digest is run against the original and compact field.
// Compare public parents, costs, arbitrary tree steps/ranks and swept costs,
// never hash the private storage representation or release-build padding.
void bounded_weight_decrease(){
    // With root (0,0), the low-cost east and higher-cost south
    // are both one unit from root. A LIFO equal-key bucket can discover
    // southeast first through south, then must remove that pending key
    // and decrease it through east. Positive weights preserve parent tie.
    const uint16_t costs[]{1,1,2,1};
    auto *map=make(costs,2,2);auto *field=flow_create(4,budget);
    uint32_t next{};uint64_t distance{};
    check(field&&flow_build(field,map,0)&&flow_next(field,map,3,&next,&distance)==FlowStatus::step&&
          next==1&&distance==2&&trace(field,map,3,0)==2,"bounded weighted tentative key decreases exactly");
    check(flow_prepare_tree(field,map),"bounded weighted tree");
    // A weight above floor(log2(cells)) selects the established heap;
    // rebuilding the same field back to the small-cost queue is exact.
    check(map_set_cost(map,2,UINT16_MAX)&&flow_build(field,map,0)&&flow_next(field,map,3,&next,&distance)==FlowStatus::step&&
          next==1&&distance==2&&map_set_cost(map,2,2)&&flow_build(field,map,0)&&
          flow_prepare_tree(field,map)&&flow_next(field,map,3,&next,&distance)==FlowStatus::step&&next==1&&distance==2,
          "high-weight heap and low-weight queue rebuild reuse exact state");
    flow_destroy(field);map_destroy(map);
}
void graph_digest(){
    uint64_t hash=UINT64_C(14695981039346656037),queries=0;
    auto add=[&](uint64_t x){for(unsigned b=0;b<8;++b)hash=(hash^uint8_t(x>>(b*8)))*UINT64_C(1099511628211);};
    constexpr uint32_t dimensions[][2]{{1,1},{1,17},{17,1},{3,7},{9,7}};
    const float sizes[]{1.f,.3f};const float radii[]{0.f,.2f,.55f};
    // Unweighted BFS, small authored edge costs for the bounded monotone
    // queue, and higher weights retaining the binary heap.
    const uint16_t modes[]{1,3,17};
    for(const auto &dims:dimensions)for(float size:sizes)for(uint16_t weights:modes){
        const uint32_t cols=dims[0],rows=dims[1],count=cols*rows;
        uint16_t costs[9*7]{};
        for(uint32_t i=0;i<count;++i)costs[i]=i%11==4?0:uint16_t(1+(i*5)%weights);
        auto *map=map_create({cols,rows,size,costs},budget);auto *field=flow_create(count,budget);
        check(map&&field,"exact graph digest fixture");
        const auto bytes=flow_allocated_bytes(field);check(bytes&& !flow_create(count,bytes-1),"exact memory budget minus one");
        auto *exact=flow_create(count,bytes);check(exact&&flow_allocated_bytes(exact)==bytes,"exact memory budget success");flow_destroy(exact);
        for(float radius:radii)for(uint32_t goal=0;goal<count;++goal){
            const bool valid=flow_build(field,map,goal,radius);add(valid);
            uint32_t parent=123;uint64_t dist=456;
            if(!valid){check(flow_next(field,map,0,&parent,&dist)==FlowStatus::invalid&&parent==123&&dist==456,"failed build invalidates prior field");continue;}
            check(flow_prepare_tree(field,map),"digest tree preparation");
            for(uint32_t from=0;from<count;++from){
                parent=123;dist=456;const auto state=flow_next(field,map,from,&parent,&dist);
                uint64_t checked_root_rank=456;
                check(flow_check_to(field,map,from,goal,&checked_root_rank)==state&&checked_root_rank==dist&&
                      flow_check_to(field,map,from,goal)==state,"status/rank-only root query equals actual next");
                add(uint8_t(state));add(parent);add(dist);++queries;
                if(state==FlowStatus::unreachable){check(parent==123&&dist==456,"unreachable preserves outputs");continue;}
                check((state==FlowStatus::reached&&parent==from&&from==goal&&dist==0)||
                      (state==FlowStatus::step&&parent<count&&
                       abs(int(from%cols)-int(parent%cols))+abs(int(from/cols)-int(parent/cols))==1),
                      "decoded actual cardinal parent, no wrap");
                float x{},z{};check(map_cell_center(map,from,&x,&z),"digest exact cell center");
                for(float physical:radii){
                    uint16_t cost=UINT16_MAX;
                    const bool swept=flow_swept_cell_cost(field,map,from,double(x)-physical,double(z)-physical,double(x)+physical,double(z)+physical,&cost);
                    add(swept);add(cost);
                    check(swept==map_bounds_clear(map,double(x)-physical,double(z)-physical,double(x)+physical,double(z)+physical),"exact graph swept result");
                }
                for(uint32_t dest=0;dest<count;++dest){
                    uint32_t next=789;uint64_t rank=987,path=654;
                    const auto step=flow_step_to(field,map,from,dest,&next,&rank);
                    uint64_t checked_rank=987;
                    check(flow_check_to(field,map,from,dest,&checked_rank)==step&&checked_rank==rank&&
                          flow_check_to(field,map,from,dest)==step,"status/rank-only arbitrary tree equals actual edge");
                    const bool has_cost=flow_path_cost(field,map,from,dest,&path);
                    add(uint8_t(step));add(next);add(rank);add(has_cost);add(path);++queries;
                    if(step==FlowStatus::step)check(next<count&&abs(int(from%cols)-int(next%cols))+abs(int(from/cols)-int(next/cols))==1,"tree decoded edge");
                    if(step==FlowStatus::reached)check(next==dest&&rank==0&&path==0,"tree goal root or arbitrary slot");
                    if(step==FlowStatus::unreachable)check(!has_cost&&next==789&&rank==987&&path==654,"tree unreachable outputs");
                }
            }
        }
        // Revisions and failed builds exercise reused byte state, not just
        // fresh allocations. A weighted mutation also changes route algorithm.
        uint32_t parent=123;uint64_t dist=456;
        check(map_set_cost(map,0,UINT16_MAX)&&flow_next(field,map,0,&parent,&dist)!=FlowStatus::step,"stale or invalid after mutation");
        check(flow_build(field,map,0,0)&&flow_prepare_tree(field,map),"rebuild weighted map");
        for(uint32_t from=0;from<count;++from){parent=123;dist=456;add(uint8_t(flow_next(field,map,from,&parent,&dist)));add(parent);add(dist);}
        flow_destroy(field);map_destroy(map);
    }
    printf("Exact flow public graph digest %016llx, %llu parent/tree queries\n",(unsigned long long)hash,(unsigned long long)queries);
}
void heightfield() {
    const uint16_t costs[]{1,1};
    float heights[]{0,0,4,0,1,4};
    const TerrainDefinition def{2,1,1,costs,heights,2};
    uint32_t count{};
    float y{},normal[3]{};
    check(terrain_vertex_count(def,&count) && count==6 &&
          terrain_vertex_height(def,2,1,&y) && y==4 &&
          !terrain_vertex_height(def,3,1,&y),"inclusive vertex indexing");
    auto *map=map_create(def,budget);
    check(map && map_sample(map,-.75f,.25f,&y,normal) && fabsf(y-.25f)<1e-6f &&
          fabsf(normal[0]+sqrtf(.5f))<1e-6f && fabsf(normal[1]-sqrtf(.5f))<1e-6f &&
          normal[2]==0,"triangle z>=x exact height and normal");
    check(map_sample(map,-.25f,-.25f,&y,normal) && fabsf(y-.25f)<1e-6f &&
          normal[0]==0 && fabsf(normal[2]+sqrtf(.5f))<1e-6f,"triangle x>z exact");
    check(map_sample(map,-.5f,0,&y) && y==.5f &&
          !map_sample(map,1,0,&y) && y==.5f,"diagonal continuity and half-open bounds");
    uint16_t cost{};
    check(map_base_cost(map,1,&cost) && !cost && !map_set_cost(map,1,1) &&
          !map_footprint_clear(map,.5f,0,.2f,.2f),"steep cell blocked permanently");
    check(map_foundation_clear(map,-.75f,-.25f,.2f,.2f,.21f) &&
          !map_foundation_clear(map,-.75f,-.25f,.2f,.2f,.19f),"clipped foundation extrema");
    const auto bytes=map_allocated_bytes(map);
    check(!map_create(def,bytes-1),"height storage budget included");
    heights[0]=NAN;
    check(!map_create(def,budget) && map_sample(map,-1,-.5f,&y) && y==0,"map owns validated immutable height copy");
    map_destroy(map);
}
} // namespace
int main() {
    const uint16_t one[]{1};
    check(!map_create({0, 1, 1, one}, budget) && !map_create({UINT32_MAX, UINT32_MAX, 1, one}, budget) &&
              !map_create({1, 1, NAN, one}, budget) && !map_create({1, 1, 1, one}, 1) &&
              !flow_create(0, budget) && !flow_create(10, 1),
          "invalid configuration and memory budgets");
    heightfield();
    obstacles();
    occupancy_transactions();occupancy_reference();
    weighted();
    radius();
    fractional_grid_clearance();integral_clearance_windows();
    compare_reference();
    shared_tree_destinations();bounded_weight_decrease();graph_digest();
    puts("Veinbash navigation: shared shortest paths, weighted/blocked cells, clearance, stale and overlay "
         "verified");
}
