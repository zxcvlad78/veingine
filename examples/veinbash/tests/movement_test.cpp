#include "simulation/actors/actors.hpp"
#include "simulation/actors/navigation.hpp"
#include "simulation/actors/movement_detail.hpp"
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/jobs/pool.hpp"
#include "veingine/spatial/grid.hpp"
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace v = veingine::examples::veinbash;
namespace e = veingine::ecs;
namespace j = veingine::jobs;
namespace s = veingine::scene;
namespace sp = veingine::spatial;
static void check(bool valid, const char *description) {
    if (!valid) { fprintf(stderr, "Veinbash movement: %s\n", description); exit(1); }
}
static s::Vec3 pos(const v::World &w, e::EcsEntity entity) {
    const auto *t = static_cast<const s::Transform *>(e::ecs_get_const(w.ecs, entity, w.scene.local));
    check(t, "transform"); return t->translation;
}
static v::MoveOrder order(const v::World &w, e::EcsEntity entity) {
    const auto *m = static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs, entity, w.movement));
    check(m, "move order"); return *m;
}
static bool same_pos(s::Vec3 a, s::Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
static uint64_t now_ns() {
    timespec t{}; check(clock_gettime(CLOCK_MONOTONIC, &t) == 0, "clock");
    return uint64_t(t.tv_sec) * 1000000000 + uint64_t(t.tv_nsec);
}
static void scenario(v::Content *content, uint32_t cols, uint32_t rows, float size, bool obstacle,bool scaled=false) {
    // Test-authored data, not a balance preset. The same validated Lua schema as the game is exercised.
    char source[4096]{};
    int n = snprintf(source, sizeof(source),
       "local w,h,sz=%u,%u,%.9g; local costs={} for i=1,w*h do costs[i]=1 end;%s return {version=3,prefabs={{id='walker',components={identity={name="
    "'Walker'},mesh={key='walker.mesh'},health={hp=100},motion={speed=2,radius=.35}%s}},\n"
    "{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=w,rows=h,ce"
    "ll_size=sz,costs=costs,starts={{id='start',building='hall',x=-sz*w/2+sz,z=-sz*h/2+sz}}}}",
       cols, rows, double(size), obstacle ? "for z=0,h-2 do costs[math.floor(w/2)+z*w+1]=0 end;" : "",
       scaled?",appearance={race=\"human\",scale_min=.8,scale_max=1.2}":"");
    check(n > 0 && size_t(n) < sizeof(source), "format fixture");
    const v::ContentLimits limits{1000000, 64*1024*1024, 64*1024*1024, sizeof(source), 20000000};
    char error[512]{};
    if (!v::content_load(content, source, size_t(n), limits, error, sizeof(error))) {
        fprintf(stderr, "%s\n", error); exit(1);
    }
}
static void logic() {
    v::Content content{}; scenario(&content, 16, 12, 1, true);
    v::World w{}; check(v::world_create(&w, &content, {{32,32,32}, 1024*1024}), "world create");
    auto *actors = v::actors_create(&w, {16, 4, 1024*1024, 64}); check(actors, "runtime create");
    e::EcsEntity player{}, enemy{}, unit{}, other{};
    check(v::world_add_player(&w, 0, &player) == e::ECS_OK && v::world_add_player(&w, 0, &enemy) == e::ECS_OK,
          "players");
    v::ActorSpawn spawn{player,0,-5.5f,-3.5f};
    check(v::actors_spawn(actors,&spawn,1,&unit) == v::ACTORS_OK, "spawn unit");
    e::EcsEntity sentinel{UINT32_MAX, UINT32_MAX};
    check(v::actors_spawn(actors,&spawn,1,&sentinel) == v::ACTORS_OCCUPIED && sentinel.generation == UINT32_MAX,
          "overlapping spawn rejected transactionally");
    v::ActorSpawn blocked{player,0,.5f,-3.5f};
    check(v::actors_spawn(actors,&blocked,1,&sentinel) == v::ACTORS_OCCUPIED,
          "blocked terrain rejected");
    check(v::actors_move(actors,enemy,&unit,1,5.5f,-3.5f) == v::ACTORS_INVALID &&
          order(w,unit).state == v::MOVE_IDLE, "unauthorized command rejected");
    check(v::actors_move(actors,player,&unit,1,.5f,-3.5f) == v::ACTORS_NO_PATH,
          "blocked destination rejected");
    check(v::actors_move(actors,player,&unit,1,5.5f,-3.5f) == v::ACTORS_OK, "route around ridge");
    bool crossed_gap = false;
    uint32_t ticks = 0;
    for (; ticks < 250 && order(w,unit).state != v::MOVE_ARRIVED; ++ticks) {
        const auto before = pos(w,unit);
        check(v::actors_tick(actors,.2f), "fixed movement tick");
        const auto after = pos(w,unit);
        check(hypot(double(after.x)-before.x,double(after.z)-before.z) <= .40001, "no teleport");
        check(v::map_footprint_clear(w.map,after.x,after.z,.7f,.7f), "unit kept off blocked terrain");
        if (after.x >= .0f && after.x <= 1.f && after.z > 5.f) crossed_gap = true;
    }
    check(crossed_gap && order(w,unit).state == v::MOVE_ARRIVED && same_pos(pos(w,unit),{5.5f,0,-3.5f}),
          "reached goal only via open ridge gap");
    // Blocking a previously accepted goal forces replan; it cannot use a stale route.
    check(v::actors_move(actors,player,&unit,1,6.5f,-3.5f) == v::ACTORS_OK, "second order");
    uint32_t goal{}; check(v::map_world_to_cell(w.map,6.5f,-3.5f,&goal), "goal cell");
    auto before_block = pos(w,unit);
    check(v::map_set_cost(w.map,goal,0) && v::actors_tick(actors,.2f) &&
          order(w,unit).state == v::MOVE_NO_PATH && same_pos(before_block,pos(w,unit)), "stale route cannot advance");
    check(v::map_set_cost(w.map,goal,1), "open goal");
    for (unsigned i=0; i<10 && order(w,unit).state != v::MOVE_ARRIVED; ++i)
        check(v::actors_tick(actors,.2f), "replanned route");
    check(order(w,unit).state == v::MOVE_ARRIVED, "route resumes after edit");
    // Oncoming agents are never allowed to cross one another inside a tick.
    v::ActorSpawn opposite{enemy,0,4.5f,-3.5f};
    check(v::actors_spawn(actors,&opposite,1,&other) == v::ACTORS_OK, "opposite spawn");
    check(v::actors_move(actors,player,&unit,1,4.5f,-3.5f) == v::ACTORS_OK &&
          v::actors_move(actors,enemy,&other,1,6.5f,-3.5f) == v::ACTORS_OK, "opposite orders");
    for (unsigned i=0;i<20;++i) {
        check(v::actors_tick(actors,.5f), "conflict tick");
        const auto p=pos(w,unit), q=pos(w,other);
        check(hypot(double(p.x)-q.x,double(p.z)-q.z) >= .7 - 1e-6 && p.x >= q.x,
              "no overlap or pass-through");
    }
    check(v::actors_stop(actors,player,&unit,1) == v::ACTORS_OK && order(w,unit).state == v::MOVE_IDLE,
          "cancel order");
    // Two perpendicular trajectories simultaneously claim one empty cell.
    // The lower stable entity handle wins; the loser remains at its old position.
    v::ActorSpawn convergence[]{{player,0,-5.5f,-4.5f},{player,0,-4.5f,-5.5f}};
    e::EcsEntity pair[2]{};
    check(v::actors_spawn(actors,convergence,2,pair)==v::ACTORS_OK &&
          v::actors_move(actors,player,pair,2,-4.5f,-4.5f)==v::ACTORS_OK &&
          v::actors_tick(actors,.5f),"simultaneous target cell conflict");
    const uint32_t winner=pair[0].index<pair[1].index?0:1, loser=1-winner;
    check(same_pos(pos(w,pair[winner]),{-4.5f,0,-4.5f}) && order(w,pair[winner]).state==v::MOVE_ARRIVED &&
          same_pos(pos(w,pair[loser]),{convergence[loser].x,0,convergence[loser].z}) &&
          order(w,pair[loser]).state==v::MOVE_BLOCKED,"stable conflict arbitration without overlap");
    v::actors_destroy(actors); v::world_destroy(&w); v::content_destroy(&content);
    printf("Navigation detour in %u ticks; placement, command authority, stale goal and swept conflict passed.\n",ticks);
}
static void stationary_detour() {
    v::Content content{};scenario(&content,16,12,1,false);
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1024*1024}),"stationary detour world");
    auto *actors=v::actors_create(&w,{8,4,1024*1024,64});
    e::EcsEntity owner{},pair[2]{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"stationary detour player");
    const v::ActorSpawn spawn[]{{owner,0,-5.5f,.5f},{owner,0,-4.5f,.5f}};
    check(v::actors_spawn(actors,spawn,2,pair)==v::ACTORS_OK&&
          v::actors_move(actors,owner,pair,1,-1.5f,.5f)==v::ACTORS_OK,"stationary blocker route");
    bool deviated=false,active_repair=false;
    for(unsigned i=0;i<80&&order(w,pair[0]).state!=v::MOVE_ARRIVED;++i){
        const auto before=pos(w,pair[0]);
        check(v::actors_tick(actors,.2f),"detour tick");
        const auto after=pos(w,pair[0]),blocker=pos(w,pair[1]);
        check(hypotf(after.x-before.x,after.z-before.z)<=.40001f&&
              hypotf(after.x-blocker.x,after.z-blocker.z)>=.7f-1e-6f&&
              same_pos(blocker,{-4.5f,0,.5f}),"safe swept detour without moving stationary actor");
        deviated|=after.z!=.5f;
        active_repair|=order(w,pair[0]).detour_goal!=UINT32_MAX;
        check(order(w,pair[0]).state!=v::MOVE_BLOCKED,"local route avoids pausing logistics");
    }
    check(deviated&&active_repair&&order(w,pair[0]).state==v::MOVE_ARRIVED&&
          same_pos(pos(w,pair[0]),{-1.5f,0,.5f})&&order(w,pair[0]).detour_goal==UINT32_MAX,
          "persistent local route resumes shared flow and clears repair state");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
// A stationary formation occupies twelve metres of a straight route.
// The legacy four-cell repair cannot escape its center on a 1m grid.
// An authored eight-metre repair must preserve actual swept actor clearance.
static void physical_detour_radius() {
    v::Content content{};scenario(&content,32,24,1,false);
    v::World w{};check(v::world_create(&w,&content,{{32,32,32},1024*1024}),"wide physical detour world");
    check(!v::actors_create(&w,{16,4,1024*1024,64,4,17})&&
          !v::actors_create(&w,{16,4,1024*1024,64,8,4})&&
          !v::actors_create(&w,{16,4,1024*1024,64,0,8}),"reject invalid or unbounded physical repair budget");
    auto *actors=v::actors_create(&w,{16,4,1024*1024,64,4,8});
    e::EcsEntity owner{},ids[13]{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"physical radius runtime");
    v::ActorSpawn spawn[13]{{owner,0,-1.5f,.5f}};
    for(unsigned i=1;i<13;++i)spawn[i]={owner,0,-.5f,float(i)-6.5f};
    check(v::actors_spawn(actors,spawn,13,ids)==v::ACTORS_OK&&
          v::actors_move(actors,owner,ids,1,7.5f,.5f)==v::ACTORS_OK,"route through actual stationary formation");
    bool bypassed=false;
    for(unsigned tick=0;tick<300&&order(w,ids[0]).state!=v::MOVE_ARRIVED;++tick){
        const auto before=pos(w,ids[0]);
        check(v::actors_tick(actors,.2f),"wide detour tick");
        const auto after=pos(w,ids[0]);
        check(hypotf(after.x-before.x,after.z-before.z)<=.40001f,"wide detour legitimate step");
        for(unsigned j=1;j<13;++j){
            const auto body=pos(w,ids[j]);
            check(same_pos(body,{spawn[j].x,0,spawn[j].z})&&
                  hypotf(after.x-body.x,after.z-body.z)>=.7f-1e-6f,"wide detour does not move or overlap stationary units");
        }
        bypassed|=after.z<=-6.5f||after.z>=6.5f;
    }
    const auto end=pos(w,ids[0]);const auto final=order(w,ids[0]);
    if(final.state!=v::MOVE_ARRIVED)fprintf(stderr,"wide physical detour final (%.3f,%.3f) state %u waypoint %u repair %u\n",
                                         end.x,end.z,unsigned(final.state),final.waypoint,final.detour_goal);
    check(bypassed&&final.state==v::MOVE_ARRIVED&&same_pos(end,{7.5f,0,.5f}),"wide physical detour crosses the actual formation");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
static void retained_detour_repair() {
    v::Content content{};scenario(&content,16,12,1,false);
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1024*1024}),"retained repair world");
    auto *actors=v::actors_create(&w,{8,4,1024*1024,64});
    e::EcsEntity owner{},entities[3]{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"retained repair player");
    const v::ActorSpawn initial[]{{owner,0,-5.5f,.5f},{owner,0,-4.5f,.5f}};
    check(v::actors_spawn(actors,initial,2,entities)==v::ACTORS_OK&&
          v::actors_move(actors,owner,entities,1,-1.5f,.5f)==v::ACTORS_OK,"retained repair order");
    uint32_t retained=UINT32_MAX,goal{};
    check(v::map_world_to_cell(w.map,-1.5f,.5f,&goal),"retained repair final goal");
    for(unsigned i=0;i<20;++i){
        check(v::actors_tick(actors,.2f),"advance initial detour");
        const auto m=order(w,entities[0]);
        check(m.state!=v::MOVE_BLOCKED,"initial detour not blocked");
        // Observe an actual intermediate waypoint completion; do not
        // fabricate route handles or mutate the order under test.
        if(m.detour_goal!=UINT32_MAX&&m.waypoint==UINT32_MAX){retained=m.detour_goal;break;}
    }
    float rx{},rz{};
    check(retained!=UINT32_MAX&&retained!=goal&&v::map_cell_center(w.map,retained,&rx,&rz),
          "observed retained goal after safe intermediate waypoint");
    const v::ActorSpawn obstruction{owner,0,rx,rz};
    check(v::actors_spawn(actors,&obstruction,1,entities+2)==v::ACTORS_OK,
          "new actual stationary blocker occupies old retained target");
    const auto before=pos(w,entities[0]);
    check(v::actors_tick(actors,.2f),"replan after target occupancy changes");
    const auto replacement=order(w,entities[0]);const auto after=pos(w,entities[0]);
    check(replacement.state==v::MOVE_TRAVELLING&&replacement.detour_goal!=retained&&!same_pos(after,before),
          "stale retained target falls back to reachable progress without blocked tick");
    for(unsigned i=0;i<100&&order(w,entities[0]).state!=v::MOVE_ARRIVED;++i){
        const auto p=pos(w,entities[0]);
        check(v::actors_tick(actors,.2f),"replacement route tick");
        const auto q=pos(w,entities[0]);
        check(hypotf(q.x-p.x,q.z-p.z)<=.40001f&&order(w,entities[0]).state!=v::MOVE_BLOCKED&&
              hypotf(q.x-initial[1].x,q.z-initial[1].z)>=.7f-1e-6f&&
              hypotf(q.x-rx,q.z-rz)>=.7f-1e-6f&&same_pos(pos(w,entities[1]),{initial[1].x,0,initial[1].z})&&
              same_pos(pos(w,entities[2]),{rx,0,rz}),"safe replacement without moving stationary actors");
    }
    check(order(w,entities[0]).state==v::MOVE_ARRIVED&&same_pos(pos(w,entities[0]),{-1.5f,0,.5f})&&
          order(w,entities[0]).detour_goal==UINT32_MAX,"replacement repair delivered actual actor to final goal");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
// A failed local edge is not a blocked destination. Off-center bodies can
// obstruct one predecessor but leave a different approach to the same
// cell open. This actual maze stalls if the first collision permanently
// marks the destination unreachable instead of revalidating its witness.
static void detour_incoming_edge_repair(){
    // Two actual authored mazes: the second requires a fresh wide-search
    // queue even when the narrow search has already visited its interior.
    const float layout[][9][2]{
        {{-5.5f,.5f},{-4.5f,.5f},{-.75f,3},{-.75f,1.75f},{-2.25f,1},
         {-3.75f,0},{-2.25f,3.25f},{1,3},{-1.5f,3.25f}},
        {{-5.5f,.5f},{-4.5f,.5f},{-.25f,-.5f},{1.75f,-2},{1.75f,2},
         {-3.5f,3},{.25f,0},{-2.5f,1.25f},{.75f,3.25f}}
    };
    for(unsigned fixture=0;fixture<2;++fixture){
        v::Content content{};scenario(&content,16,12,1,false);
        v::World w{};check(v::world_create(&w,&content,{{24,32,32},1<<20}),"incoming edge repair world");
        auto *actors=v::actors_create(&w,{16,4,1<<20,64,3,6});e::EcsEntity owner{},ids[9]{};
        check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"incoming edge repair runtime");
        v::ActorSpawn initial[9]{};
        for(unsigned j=0;j<9;++j)initial[j]={owner,0,layout[fixture][j][0],layout[fixture][j][1]};
        check(v::actors_spawn(actors,initial,9,ids)==v::ACTORS_OK&&
              v::actors_move(actors,owner,ids,1,4.5f,.5f)==v::ACTORS_OK,"incoming edge repair command");
        for(unsigned tick=0;tick<80&&order(w,ids[0]).state!=v::MOVE_ARRIVED;++tick){
            const auto before=pos(w,ids[0]);check(v::actors_tick(actors,.2f),"incoming edge repair tick");
            const auto after=pos(w,ids[0]);
            check(hypotf(after.x-before.x,after.z-before.z)<=.40001f&&
                  v::map_footprint_clear(w.map,after.x,after.z,.7f,.7f),"incoming edge repair safe step");
            for(unsigned j=1;j<9;++j){const auto body=pos(w,ids[j]);
                check(same_pos(body,{initial[j].x,0,initial[j].z})&&
                      hypotf(after.x-body.x,after.z-body.z)>=.7f-1e-6f,"incoming edge repair respects stationary bodies");}
        }
        check(order(w,ids[0]).state==v::MOVE_ARRIVED&&same_pos(pos(w,ids[0]),{4.5f,0,.5f}),
              fixture==0?"failed incoming edge does not prevent a different valid approach":"wide search restarts visitation while retaining exact geometric evidence");
        v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
    }
}
static void blocked_player_click(){
    v::Content content{};scenario(&content,16,12,1,true);
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1024*1024}),"blocked click world");
    auto *actors=v::actors_create(&w,{8,1,1024*1024,64});e::EcsEntity owner{},ids[2]{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"blocked click runtime");
    const v::ActorSpawn initial[]{{owner,0,-5.5f,-3.5f},{owner,0,-5.5f,-2.5f}};
    check(v::actors_spawn(actors,initial,2,ids)==v::ACTORS_OK&&
          v::actors_move(actors,owner,ids,2,-4.5f,-3.5f)==v::ACTORS_OK,"only route shared by two actual actors");
    const auto old=order(w,ids[0]);const auto bytes=v::actors_stats(actors).route_bytes;
    check(v::actors_move_formation(actors,owner,ids,1,.5f,-3.5f)==v::ACTORS_LIMIT&&
          order(w,ids[0]).route.generation==old.route.generation&&order(w,ids[1]).route.generation==old.route.generation,
          "cannot evict an active order held by unselected member");
    check(v::actors_stop(actors,owner,ids+1,1)==v::ACTORS_OK&&
          v::actors_move_formation(actors,owner,ids,1,.5f,-3.5f)==v::ACTORS_OK,
          "single blocked-ground click resolves nearest reachable cell and replaces exclusive route");
    const auto next=order(w,ids[0]);float x{},z{};
    check(next.route.index==old.route.index&&next.route.generation!=old.route.generation&&
          v::map_cell_center(w.map,next.destination,&x,&z)&&x==-.5f&&z==-3.5f&&
          v::actors_stats(actors).route_bytes==bytes,"nearest legal click cell and no persistent extra flow memory");
    for(unsigned i=0;i<80&&order(w,ids[0]).state!=v::MOVE_ARRIVED;++i){
        const auto before=pos(w,ids[0]);
        check(v::actors_tick(actors,.2f),"blocked click movement tick");
        const auto p=pos(w,ids[0]);
        check(v::map_footprint_clear(w.map,p.x,p.z,.7f,.7f)&&hypotf(p.x-before.x,p.z-before.z)<=.40001f,
              "blocked click fallback never crosses blocked cells or teleports");
    }
    check(order(w,ids[0]).state==v::MOVE_ARRIVED&&same_pos(pos(w,ids[0]),{x,0,z})&&
          same_pos(pos(w,ids[1]),{initial[1].x,0,initial[1].z}),"actual one-unit fallback arrival; other actor unchanged");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
static void formation_through_gap(){
    // Eight actual actors in two approaching columns, one shared route
    // cache slot. The old group move sent every actor to one exact cell and
    // left all but one stuck; distinct destinations must all be reached.
    constexpr uint32_t members=6;
    v::Content content{};scenario(&content,16,12,1,true);
    v::World w{};check(v::world_create(&w,&content,{{24,32,32},1024*1024}),"formation world");
    auto *actors=v::actors_create(&w,{12,1,1024*1024,64});
    e::EcsEntity owner{},enemy{},ids[members]{},foreign{},blocker{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK&&v::world_add_player(&w,0,&enemy)==e::ECS_OK,
          "formation owners");
    const v::ActorSpawn initial[members]{{owner,0,-1.5f,5.5f},{owner,0,-2.5f,5.5f},{owner,0,-3.5f,5.5f},
                                        {owner,0,-1.5f,4.5f},{owner,0,-2.5f,4.5f},{owner,0,-3.5f,4.5f}};
    const v::ActorSpawn outsider{enemy,0,4.5f,3.5f};
    check(v::actors_spawn(actors,initial,members,ids)==v::ACTORS_OK&&v::actors_spawn(actors,&outsider,1,&foreign)==v::ACTORS_OK,
          "formation entities and occupied center");
    const e::EcsEntity wrong[]{ids[0],foreign},duplicate[]{ids[0],ids[0]};
    check(v::actors_move_formation(actors,owner,wrong,2,4.5f,3.5f)==v::ACTORS_INVALID&&
          v::actors_move_formation(actors,owner,duplicate,2,4.5f,3.5f)==v::ACTORS_INVALID&&
          order(w,ids[0]).state==v::MOVE_IDLE&&order(w,foreign).state==v::MOVE_IDLE,"group authority and duplicates atomic");
    // Command list deliberately reversed. Stable route-distance/entity
    // ordering must not depend on selection enumeration order.
    e::EcsEntity reversed[members]{};
    for(uint32_t i=0;i<members;++i)reversed[i]=ids[members-1-i];
    check(v::actors_move_formation(actors,owner,reversed,members,4.5f,3.5f)==v::ACTORS_OK,"group accepted with one shared route field");
    uint32_t destinations[members]{};float final_x[members]{},final_z[members]{};
    const auto field=order(w,ids[0]).route;
    for(uint32_t i=0;i<members;++i){
        const auto m=order(w,ids[i]);destinations[i]=m.destination;
        check(m.route.index==field.index&&m.route.generation==field.generation&&
              m.destination!=UINT32_MAX&&v::map_cell_center(w.map,m.destination,final_x+i,final_z+i)&&
              hypotf(final_x[i]-outsider.x,final_z[i]-outsider.z)>=.7f,"distinct free reserved cell; same field");
        for(uint32_t j=0;j<i;++j)check(destinations[i]!=destinations[j],"unique formation slots");
    }
    // Real stationary obstruction introduced after issuing orders, and a
    // terrain revision on the exit bank. The exact slot assignments remain
    // reachable; the shared tree must reindex and local repair go around.
    const v::ActorSpawn obstruction{enemy,0,2.5f,5.5f};uint32_t blocked_cell{};
    check(v::actors_spawn(actors,&obstruction,1,&blocker)==v::ACTORS_OK&&
          v::map_world_to_cell(w.map,2.5f,4.5f,&blocked_cell)&&v::map_set_cost(w.map,blocked_cell,0),"dynamic exit obstruction");
    uint32_t arrived=0;
    for(uint32_t tick=0;tick<600&&arrived!=members;++tick){
        s::Vec3 before[members]{};for(uint32_t i=0;i<members;++i)before[i]=pos(w,ids[i]);
        check(v::actors_tick(actors,.2f),"formation movement tick");
        arrived=0;
        for(uint32_t i=0;i<members;++i){
            const auto p=pos(w,ids[i]);const auto m=order(w,ids[i]);
            check(m.state!=v::MOVE_NO_PATH&&m.state!=v::MOVE_STALE&&
                  hypotf(p.x-before[i].x,p.z-before[i].z)<=.40001f&&v::map_footprint_clear(w.map,p.x,p.z,.7f,.7f)&&
                  hypotf(p.x-obstruction.x,p.z-obstruction.z)>=.7f-1e-6f&&
                  hypotf(p.x-outsider.x,p.z-outsider.z)>=.7f-1e-6f,"group respects terrain, stationary blockers and step budget");
            for(uint32_t j=0;j<i;++j){const auto q=pos(w,ids[j]);check(hypotf(p.x-q.x,p.z-q.z)>=.7f-1e-6f,"group separation");}
            if(m.state==v::MOVE_ARRIVED){++arrived;check(p.x==final_x[i]&&p.z==final_z[i]&&m.destination==UINT32_MAX,
                                                      "formed unit stopped at its own exact slot");}
        }
    }
    if(arrived!=members)for(uint32_t i=0;i<members;++i){
        const auto p=pos(w,ids[i]);const auto m=order(w,ids[i]);
        fprintf(stderr,"Formation %u position %.3f %.3f destination %.3f %.3f state %u waypoint %u repair %u\n",
                i,p.x,p.z,final_x[i],final_z[i],unsigned(m.state),m.waypoint,m.detour_goal);
    }
    check(arrived==members,"all group members traverse narrow gap and occupy distinct formation");
    check(same_pos(pos(w,foreign),{outsider.x,0,outsider.z})&&same_pos(pos(w,blocker),{obstruction.x,0,obstruction.z}),
          "group does not move unselected/enemy blockers");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
// Mixed selection on occupied ground includes selected actors, stationary
// outsiders and a separate pending reservation. Compare actual orders and
// positions, not just the number of accepted cells.
static bool same_order(const v::MoveOrder &a,const v::MoveOrder &b){
    return a.route==b.route&&a.waypoint==b.waypoint&&a.state==b.state&&
        a.detour_goal==b.detour_goal&&a.destination==b.destination&&
        a.detour_steps==b.detour_steps&&a.authorized_owner==b.authorized_owner&&a.direct_checked==b.direct_checked;
}
static void formation_selection(uint32_t count){
    const uint32_t cols=count<=127?32:512,rows=cols,cells=cols*rows;
    check(count>=10&&count<cells-cols-1,"mixed formation fixture capacity");
    v::Content content{};scenario(&content,cols,rows,2,false);
    v::World worlds[2]{};v::Actors *runtime[2]{};e::EcsEntity *ids[2]{},owners[2]{};
    auto *spawn=static_cast<v::ActorSpawn *>(malloc(size_t(count)*sizeof(v::ActorSpawn)));
    auto *selection=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    auto *slots=static_cast<uint8_t *>(calloc(cells,1));
    check(spawn&&selection&&slots,"mixed formation storage");
    uint64_t ns[2]{},digest=14695981039346656037ull;
    const uint32_t claimed=count+cols+1;
    for(unsigned side=0;side<2;++side){
        auto &w=worlds[side];
        check(v::world_create(&w,&content,{{count+2,32,32},16*1024*1024,size_t(16)*1024*1024}),"mixed formation world");
        runtime[side]=v::actors_create(&w,{count,3,16*1024*1024,64});
        ids[side]=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
        e::EcsEntity enemy{};
        check(runtime[side]&&ids[side]&&v::world_add_player(&w,0,owners+side)==e::ECS_OK&&
              v::world_add_player(&w,0,&enemy)==e::ECS_OK,"mixed formation actors and owners");
        for(uint32_t i=0;i<count;++i){
            float x{},z{};check(v::map_cell_center(w.map,i,&x,&z),"mixed formation spawn cell");
            // Include friendly but unselected blockers in the small regression;
            // the large benchmark preserves its original 80/20 owner split.
            const bool friendly=i%5||(count<=127&&i%10==5);
            spawn[i]={friendly?owners[side]:enemy,0,x,z};
        }
        check(v::actors_spawn(runtime[side],spawn,count,ids[side])==v::ACTORS_OK,"mixed formation bulk spawn");
        float x{},z{};check(v::map_cell_center(w.map,claimed,&x,&z)&&
            v::actors_move(runtime[side],enemy,ids[side],1,x,z)==v::ACTORS_OK,"outsider pending reservation");
        const auto outsider=order(w,ids[side][0]);
        uint32_t members=0;
        for(uint32_t i=0;i<count;++i)if(i%5)selection[members++]=ids[side][i];
        if(side)for(uint32_t i=0;i<members/2;++i){
            const auto temp=selection[i];selection[i]=selection[members-1-i];selection[members-1-i]=temp;
        }
        check(v::map_cell_center(w.map,count/2,&x,&z),"occupied mixed target");
        if(count<=127){
            const e::EcsEntity duplicate[]{ids[side][1],ids[side][1]}, foreign[]{ids[side][1],ids[side][0]};
            const e::EcsEntity stale[]{ids[side][1],{ids[side][2].index,ids[side][2].generation+1}};
            check(v::actors_move_formation(runtime[side],owners[side],duplicate,2,x,z)==v::ACTORS_INVALID&&
                  v::actors_move_formation(runtime[side],owners[side],foreign,2,x,z)==v::ACTORS_INVALID&&
                  v::actors_move_formation(runtime[side],owners[side],stale,2,x,z)==v::ACTORS_INVALID&&
                  order(w,ids[side][1]).state==v::MOVE_IDLE&&same_order(outsider,order(w,ids[side][0])),
                  "mixed selection rejects invalid handles without changing orders");
        }
        const uint64_t start=now_ns();
        check(v::actors_move_formation(runtime[side],owners[side],selection,members,x,z)==v::ACTORS_OK,"mixed formation order");
        ns[side]=now_ns()-start;
        memset(slots,0,cells);
        for(uint32_t i=0;i<count;++i){
            const auto m=order(w,ids[side][i]);
            if(i%5){
                const auto dest=m.destination;
                check(dest<cells&&!slots[dest]&&dest!=claimed&&(dest>=count||dest%5),
                      "mixed formation exact unique slots avoid outsiders and pending claim");
                slots[dest]=1;
                if(!side){digest^=dest;digest*=1099511628211ull;}
            }else if(!i)check(same_order(m,outsider),"outsider pending order unchanged");
            else check(m.state==v::MOVE_IDLE,"outsider remains idle");
            if(side)check(same_order(m,order(worlds[0],ids[0][i])),"mixed orders independent of selection enumeration");
        }
    }
    if(count<=127)for(unsigned side=0;side<2;++side){
        uint32_t members=0;
        for(uint32_t i=0;i<count;++i)if(i%5)selection[members++]=ids[side][i];
        // Reissue a different command using the same membership scratch.
        float x{},z{};
        check(v::map_cell_center(worlds[side].map,count/2+cols,&x,&z)&&
              v::actors_move_formation(runtime[side],owners[side],selection,members,x,z)==v::ACTORS_OK,
              "mixed second formation");
    }
    for(uint32_t tick=0;tick<(count<=127?8u:1u);++tick){
        for(unsigned side=0;side<2;++side)check(v::actors_tick(runtime[side],.05f),"mixed formation actual tick");
        for(uint32_t i=0;i<count;++i){
            check(same_pos(pos(worlds[0],ids[0][i]),pos(worlds[1],ids[1][i]))&&
                  same_order(order(worlds[0],ids[0][i]),order(worlds[1],ids[1][i])),
                  "mixed formation trajectory and order deterministic");
        }
    }
    const auto stats=v::actors_stats(runtime[0]);
    printf("mixed formation %u actors: sorted %.3f ms reversed %.3f ms digest %016llx ECS %zu scratch %zu route %zu spatial %zu\n",
        count,ns[0]/1e6,ns[1]/1e6,(unsigned long long)digest,e::ecs_stats(worlds[0].ecs).allocated_bytes,
        stats.scratch_bytes,stats.route_bytes,stats.spatial_bytes);
    for(unsigned side=0;side<2;++side){v::actors_destroy(runtime[side]);v::world_destroy(&worlds[side]);free(ids[side]);}
    free(slots);free(selection);free(spawn);v::content_destroy(&content);
}
struct CollisionCheck { const sp::Point *self; double min2; };
static bool separated(const sp::Point *other, void *opaque) {
    const auto &c=*static_cast<const CollisionCheck *>(opaque);
    if(other->key==c.self->key) return true;
    const double dx=double(other->x)-c.self->x,dz=double(other->z)-c.self->z;
    return dx*dx+dz*dz>=c.min2;
}
static void scale(uint32_t count,bool formation=false,bool addressed=false) {
    // Real game movement code, dense but initially disjoint agents. No combat/graphics.
    // Layout chosen for the fixture; no runtime content or entity-count cap in code.
    const uint32_t columns=512, rows=512;
    check(count && count <= columns*(rows-2), "scale fixture capacity");
    v::Content content{}; scenario(&content,columns,rows,2,false);
    v::World worlds[2]{}; v::Actors *runtime[2]{}; e::EcsEntity *entities[2]{};
    uint64_t command_ns[2]{};
    auto *spawn = static_cast<v::ActorSpawn *>(malloc(size_t(count)*sizeof(v::ActorSpawn)));
    check(spawn, "scale spawns");
    for (unsigned side=0; side<2; ++side) {
        auto &w = worlds[side];
        check(v::world_create(&w,&content,{{count+1,32,32},16*1024*1024,addressed?size_t(16)*1024*1024:0}), "scale world");
        runtime[side]=v::actors_create(&w,{count,1,16*1024*1024,64}); check(runtime[side],"scale runtime");
        entities[side]=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
        e::EcsEntity player{}; check(entities[side] && v::world_add_player(&w,0,&player)==e::ECS_OK,"scale players");
        for (uint32_t i=0; i<count; ++i) {
            float x{},z{}; check(v::map_cell_center(w.map,i,&x,&z),"scale cell");
            spawn[i]={player,0,x,z};
        }
        check(v::actors_spawn(runtime[side],spawn,count,entities[side])==v::ACTORS_OK,"bulk spawn all live actors");
        float x{},z{}; check(v::map_cell_center(w.map,columns*rows-1,&x,&z),"scale target");
        const auto started=now_ns();
        check((formation?v::actors_move_formation(runtime[side],player,entities[side],count,x,z):
                         v::actors_move(runtime[side],player,entities[side],count,x,z))==v::ACTORS_OK,"shared flow/formation command");
        command_ns[side]=now_ns()-started;
        if(formation){
            auto *slots=static_cast<uint8_t *>(calloc(columns*rows,1));check(slots,"formation verification cells");
            for(uint32_t i=0;i<count;++i){const auto dest=order(w,entities[side][i]).destination;
                check(dest<columns*rows&&!slots[dest],"100k distinct formation destination slots");slots[dest]=1;}
            free(slots);
        }
    }
    j::JobPool pool{}; check(j::job_pool_open(&pool,{2,16,256,512,1024}).status==j::job_ok,"jobs");
    constexpr unsigned samples=10; uint64_t elapsed[2][samples]{};
    const size_t initial_bytes=e::ecs_stats(worlds[0].ecs).allocated_bytes;
    const auto initial_runtime=v::actors_stats(runtime[0]);
    uint64_t total_moved=0;
    for (unsigned tick=0;tick<samples;++tick) {
        for (unsigned side=0;side<2;++side) {
            const uint64_t start=now_ns();
            check(v::actors_tick(runtime[side],.05f,side?&pool:nullptr),"scale movement tick");
            elapsed[side][tick]=now_ns()-start;
        }
        const auto a=v::actors_stats(runtime[0]), b=v::actors_stats(runtime[1]);
        check(a.actors==count && a.moved==b.moved && a.blocked==b.blocked && a.travelling==b.travelling,
              "identical unit processing counts");
        total_moved+=a.moved;
    }
    check(total_moved>uint64_t(count)*samples/2,"majority of live actors actually moved");
    for (uint32_t i=0;i<count;++i) {
        const auto a=pos(worlds[0],entities[0][i]), b=pos(worlds[1],entities[1][i]);
        const auto oa=order(worlds[0],entities[0][i]), ob=order(worlds[1],entities[1][i]);
        check(same_pos(a,b) && oa.state==ob.state && oa.waypoint==ob.waypoint &&
              oa.route.index==ob.route.index && oa.route.generation==ob.route.generation && oa.destination==ob.destination,
              "serial and parallel exact movement state");
    }
    check(e::ecs_stats(worlds[0].ecs).allocated_bytes==initial_bytes &&
          e::ecs_stats(worlds[1].ecs).allocated_bytes==initial_bytes,"ECS storage stable");
    auto *points=static_cast<sp::Point *>(malloc(size_t(count)*sizeof(sp::Point)));
    auto *grid=sp::grid_create({-content.map_width*.5f,-content.map_depth*.5f,content.terrain.cell_size,
                              columns,rows,count});
    check(points && grid,"independent separation index");
    for(uint32_t i=0;i<count;++i){const auto p=pos(worlds[0],entities[0][i]);points[i]={i,p.x,p.z};}
    check(sp::grid_rebuild(grid,points,count)==sp::SPATIAL_OK,"verify final spatial snapshot");
    const double diameter=double(prefab_radius(*content.actors[0]))*2;
    for(uint32_t i=0;i<count;++i){
        CollisionCheck c{points+i,diameter*diameter};
        auto r=sp::grid_visit_radius(grid,points[i].x,points[i].z,nextafterf(float(diameter),INFINITY),separated,&c);
        check(r.status==sp::SPATIAL_OK&&!r.stopped,"final circles do not overlap");
    }
    sp::grid_destroy(grid);free(points);
    auto stats=v::actors_stats(runtime[0]);
    check(stats.route_bytes==initial_runtime.route_bytes && stats.spatial_bytes==initial_runtime.spatial_bytes &&
          stats.scratch_bytes==initial_runtime.scratch_bytes && stats.terrain_bytes==initial_runtime.terrain_bytes,
          "runtime reserved storage stable");
    for (unsigned side=0;side<2;++side) {
        for (unsigned i=1;i<samples;++i) {
            auto val=elapsed[side][i]; unsigned p=i;
            while (p && elapsed[side][p-1]>val) {elapsed[side][p]=elapsed[side][p-1];--p;}
            elapsed[side][p]=val;
        }
    }
    printf("%u live actors, %llu actual moves, ECS %zu bytes, spatial %zu bytes, scratch %zu bytes, route %zu bytes, terrain %zu bytes; p50/p95 serial %.3f/%.3f ms, jobs %.3f/%.3f ms\n",
           count,(unsigned long long)total_moved,initial_bytes,stats.spatial_bytes,stats.scratch_bytes,stats.route_bytes,stats.terrain_bytes,
           elapsed[0][samples/2-1]/1e6,elapsed[0][samples-1]/1e6,elapsed[1][samples/2-1]/1e6,elapsed[1][samples-1]/1e6);
    printf("%s command %.3f/%.3f ms (first/second world)\n",formation?"formation":"exact",command_ns[0]/1e6,command_ns[1]/1e6);
    check(j::job_pool_close(&pool).status==j::job_ok,"close jobs");
    for(unsigned side=0;side<2;++side){ v::actors_destroy(runtime[side]);v::world_destroy(&worlds[side]);free(entities[side]); }
    free(spawn); v::content_destroy(&content);
}
static void elevated() {
    constexpr char source[]=
        "local costs,heights={},{}; for i=1,32 do costs[i]=1 end;for z=0,4 do for x=0,8 do heights[#heights+1]=3+math.max(0,x-2)*.25 end end;return {"
    "version=3,prefabs={{id='walker',components={identity={name='Walker'},mesh={key='walker.mesh'},health={hp=100},motion={speed=2,radius=.35}}},"
    "\n"
    "{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=8,rows=4,ce"
    "ll_size=1,costs=costs,heights=heights,max_gradient=.5,starts={{id='start',building='hall',x=-2.5,z=-.5}}}}";
    const v::ContentLimits limits{1000,1<<20,4<<20,sizeof(source),100000};
    char error[512]{};
    v::Content content{};
    check(v::content_load(&content,source,sizeof(source)-1,limits,error,sizeof(error)),"elevated content");
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1<<20}),"elevated world");
    auto *actors=v::actors_create(&w,{4,4,1<<20,64});check(actors,"elevated actors");
    e::EcsEntity owner{},other{},hall{},unit{};
    check(v::world_add_player(&w,0,&owner)==e::ECS_OK &&
          v::world_add_player(&w,0,&other)==e::ECS_OK,"elevated players");
    check(v::world_place_headquarters(&w,other,1.5f,-.5f,&hall)==v::PLACEMENT_BLOCKED &&
          v::world_place_headquarters(&w,owner,-2.5f,-.5f,&hall)==v::PLACEMENT_OK &&
          pos(w,hall).y==3,"foundation validation and elevated building");
    const v::ActorSpawn spawn{owner,0,-1.5f,.5f};
    check(v::actors_spawn(actors,&spawn,1,&unit)==v::ACTORS_OK &&
          pos(w,unit).y==3.125f && v::actors_move(actors,owner,&unit,1,2.5f,.5f)==v::ACTORS_OK,
          "elevated spawn and order");
    for(unsigned i=0;i<60 && order(w,unit).state!=v::MOVE_ARRIVED;++i) {
        check(v::actors_tick(actors,.1f),"elevated tick");
        const auto p=pos(w,unit);
        check(fabsf(p.y-(3+fmaxf(0,p.x+2)*.25f))<1e-6f,"actor feet on authoritative height");
    }
    check(order(w,unit).state==v::MOVE_ARRIVED && same_pos(pos(w,unit),{2.5f,4.125f,.5f}),
          "elevated destination");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
static void equal_cost_corner(){
    v::Content content{};scenario(&content,12,12,1,false);
    v::World w{};check(v::world_create(&w,&content,{{8,32,32},1<<20}),"corner world");
    auto *actors=v::actors_create(&w,{4,4,1<<20,64});
    e::EcsEntity owner{},unit{};
    const v::ActorSpawn spawn{owner,0,-.5f,-.5f};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"corner owner");
    auto actual=spawn;actual.owner=owner;
    check(v::actors_spawn(actors,&actual,1,&unit)==v::ACTORS_OK&&v::actors_move(actors,owner,&unit,1,.5f,.5f)==v::ACTORS_OK,"diagonal order");
    check(v::actors_tick(actors,.2f),"diagonal tick");
    const auto at=pos(w,unit);
    check(at.x>-.5f&&at.z>-.5f&&hypotf(at.x+.5f,at.z+.5f)<=.40001f,"smooth diagonal on open equal-cost corner");
    for(unsigned i=0;i<20&&order(w,unit).state!=v::MOVE_ARRIVED;++i)check(v::actors_tick(actors,.2f),"smooth route");
    check(same_pos(pos(w,unit),{.5f,0,.5f}),"smooth route arrival");
    uint32_t blocked{};check(v::map_world_to_cell(w.map,.5f,-.5f,&blocked)&&v::map_set_cost(w.map,blocked,0),"block corner");
    check(v::actors_move(actors,owner,&unit,1,-.5f,-.5f)==v::ACTORS_OK&&v::actors_tick(actors,.2f),"obstructed corner order");
    const auto p=pos(w,unit);
    check(p.z==.5f||p.x==.5f,"must not cut blocked corner");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
    puts("Smooth equal-cost diagonal and blocked-corner preservation PASS");
}
// A real off-centre actor should not first retreat to a grid centre or
// follow Manhattan bends on clear terrain. Verify eight headings, irregular
// slopes, exact physical arrivals and bounded integrated travel distance.
static void straight_targets(){
    v::Content content{};scenario(&content,40,40,1,false);
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1<<20}),"straight world");
    auto *actors=v::actors_create(&w,{4,4,1<<20,64,4,8});
    e::EcsEntity owner{},unit{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"straight owner");
    const v::ActorSpawn spawn{owner,0,-10.2f,-6.7f};
    check(v::actors_spawn(actors,&spawn,1,&unit)==v::ACTORS_OK,"off-centre spawn");
    const float destinations[][2]={{8.5f,4.5f},{-3.5f,13.5f},{-14.5f,1.5f},{-8.5f,-13.5f},
                                   {12.5f,-10.5f},{2.5f,-2.5f},{13.5f,11.5f},{-10.5f,-6.5f}};
    for(const auto &goal:destinations){
        const auto start=pos(w,unit);const double dx=double(goal[0])-start.x,dz=double(goal[1])-start.z;
        const double expected=hypot(dx,dz);double walked=0,last_projection=0;
        check(v::actors_move(actors,owner,&unit,1,goal[0],goal[1])==v::ACTORS_OK,"straight exact target");
        for(unsigned i=0;i<500&&order(w,unit).state!=v::MOVE_ARRIVED;++i){
            const auto before=pos(w,unit);check(v::actors_tick(actors,.1f),"straight tick");const auto at=pos(w,unit);
            walked+=hypot(double(at.x)-before.x,double(at.z)-before.z);
            const double x=double(at.x)-start.x,z=double(at.z)-start.z;
            const double projection=(x*dx+z*dz)/expected;
            check(fabs(x*dz-z*dx)/expected<.002&&projection+1e-5>=last_projection,"no lateral grid zigzag or retreat");
            last_projection=projection;
        }
        check(order(w,unit).state==v::MOVE_ARRIVED&&same_pos(pos(w,unit),{goal[0],0,goal[1]})&&
              fabs(walked-expected)<.005,"straight physical path equals Euclidean distance");
    }
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
// Four workers approach the same real blocked resource/building footprint
// from different sides. Reservation uses one shared tree, but each should
// walk straight to its own accessible near-side cell instead of visiting
// the common anchor and circling back around the object.
static void access_near_side(){
    v::Content content{};scenario(&content,24,24,1,false);
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1<<20}),"access world");
    check(v::map_block_footprint(w.map,.5f,.5f,2,2,true),"solid interaction target");
    auto *actors=v::actors_create(&w,{8,1,1<<20,64,4,8});
    e::EcsEntity owner{},ids[4]{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"access owner");
    const v::ActorSpawn spawns[]{{owner,0,-8.2f,.2f},{owner,0,8.2f,.8f},{owner,0,.2f,-8.2f},{owner,0,.8f,8.2f}};
    check(v::actors_spawn(actors,spawns,4,ids)==v::ACTORS_OK&&v::actors_access_begin(actors),"actual four-way access");
    for(auto id:ids)check(v::actors_move_access(actors,owner,id,.5f,.5f,3.2f)==v::ACTORS_OK,"reserve distinct access");
    v::actors_access_end(actors);
    const auto shared=order(w,ids[0]).route;
    double expected[4]{},walked[4]{};float gx[4]{},gz[4]{};
    for(unsigned i=0;i<4;++i){
        const auto m=order(w,ids[i]);
        check(m.route==shared&&v::map_cell_center(w.map,m.destination,gx+i,gz+i),"one real shared tree, actual reserved destination");
        for(unsigned j=0;j<i;++j)check(m.destination!=order(w,ids[j]).destination,"distinct slots");
        expected[i]=hypot(double(gx[i])-spawns[i].x,double(gz[i])-spawns[i].z);
        check((spawns[i].x-.5f)*(gx[i]-.5f)+(spawns[i].z-.5f)*(gz[i]-.5f)>0,"near-side access, not behind target");
    }
    unsigned complete=0;
    for(unsigned tick=0;tick<200&&complete<4;++tick){
        s::Vec3 before[4]{};for(unsigned i=0;i<4;++i)before[i]=pos(w,ids[i]);
        check(v::actors_tick(actors,.1f),"access travel tick");complete=0;
        for(unsigned i=0;i<4;++i){
            const auto p=pos(w,ids[i]);walked[i]+=hypot(double(p.x)-before[i].x,double(p.z)-before[i].z);
            for(unsigned j=0;j<i;++j){const auto other=pos(w,ids[j]);check(hypotf(p.x-other.x,p.z-other.z)>=.7f-1e-6f,"physical spacing");}
            complete+=order(w,ids[i]).state==v::MOVE_ARRIVED;
        }
    }
    check(complete==4,"all actual approaches arrive");
    for(unsigned i=0;i<4;++i)check(same_pos(pos(w,ids[i]),{gx[i],0,gz[i]})&&walked[i]<=expected[i]+.02,
        "no circles or common-anchor backtracking at interaction target");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
static void actual_body_scale(){
    v::Content content{};scenario(&content,16,12,1,false,true);
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1<<20}),"scaled body world");
    auto *actors=v::actors_create(&w,{8,4,1<<20,64});
    e::EcsEntity owner{},large{},small{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"scaled owner");
    const v::ActorSpawn tall{owner,0,-4.5f,.5f,1.2f,11},blocked{owner,0,-3.75f,.5f,1.f,12},
                        short_actor{owner,0,-3.75f,.5f,.8f,13},invalid{owner,0,5.5f,.5f,1.5f,14};
    check(v::actors_spawn(actors,&tall,1,&large)==v::ACTORS_OK&&
          v::actors_spawn(actors,&blocked,1,&small)==v::ACTORS_OCCUPIED&&
          v::actors_spawn(actors,&invalid,1,&small)==v::ACTORS_INVALID&&
          v::actors_spawn(actors,&short_actor,1,&small)==v::ACTORS_OK,"actual scaled circle rejects overlap and out-of-range body");
    v::ActorView a_data{};const auto *a=v::world_actor_view(w,large,&a_data);
    v::ActorView b_data{};const auto *b=v::world_actor_view(w,small,&b_data);
    const auto *tr=static_cast<const s::Transform *>(e::ecs_get_const(w.ecs,large,w.scene.local));
    check(a&&b&&tr&&a->body_scale==1.2f&&b->body_scale==.8f&&a->appearance_seed==11&&
          fabsf(v::actor_collision_radius(w,large)-.42f)<1e-6f&&tr->scale.x==a->body_scale&&
          tr->scale.y==a->body_scale&&tr->scale.z==a->body_scale,"physical radius and visible transform share individual scale");
    // Mixed radii and perpendicular simultaneous proposals. Neither actor's
    // old position blocks the other's individual sweep, but their proposed
    // trajectories conflict. The lowest stable key must win regardless of
    // which spatial snapshot finds the other trajectory first.
    const v::ActorSpawn convergence[]{{owner,0,2.5f,-2.5f,1.2f,21},{owner,0,3.5f,-3.5f,.8f,22}};
    e::EcsEntity pair[2]{};
    check(v::actors_spawn(actors,convergence,2,pair)==v::ACTORS_OK&&
          v::actors_move(actors,owner,pair,1,3.5f,-2.5f)==v::ACTORS_OK&&
          v::actors_move(actors,owner,pair+1,1,3.5f,-2.5f)==v::ACTORS_OK&&
          v::actors_tick(actors,.5f),"mixed-radius simultaneous crossing");
    const uint32_t winner=pair[0].index<pair[1].index?0:1,loser=1-winner;
    check(same_pos(pos(w,pair[winner]),{3.5f,0,-2.5f})&&order(w,pair[winner]).state==v::MOVE_ARRIVED&&
          same_pos(pos(w,pair[loser]),{convergence[loser].x,0,convergence[loser].z})&&
          order(w,pair[loser]).state==v::MOVE_BLOCKED,"same stable physical conflict arbitration with mixed radii");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
static void exact_corridor(float radius,bool fits){
    v::Content content{};scenario(&content,12,8,1,false);v::World w{};
    check(v::world_create(&w,&content,{{16,32,32},1<<20}),"one-cell physical corridor");
    for(uint32_t row=0;row<8;++row)if(row!=4)for(uint32_t col=0;col<12;++col)check(v::map_set_cost(w.map,col+row*12,0),"corridor block");
    auto *actors=v::actors_create(&w,{4,2,1<<20,64,4,8});e::EcsEntity owner{},unit{};
    const v::ActorSpawn spawn{{},0,-4.5f,.5f};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"corridor owner");auto actual=spawn;actual.owner=owner;
    check(v::actors_spawn(actors,&actual,1,&unit)==v::ACTORS_OK,"real actor in narrow corridor");
    const v::Motion motion{2,radius};check(e::ecs_set(w.ecs,unit,w.motion,&motion)==e::ECS_OK,"adjacent representable native radius");
    const auto result=v::actors_move(actors,owner,&unit,1,4.5f,.5f);
    check((result==v::ACTORS_OK)==fits,"flow clearance equals actual radius contact rule");
    if(fits){for(uint32_t i=0;i<100&&order(w,unit).state!=v::MOVE_ARRIVED;++i){check(v::actors_tick(actors,.1f),"physical corridor tick");check(pos(w,unit).z==.5f,"no lateral escape from exact-width corridor");}
        check(order(w,unit).state==v::MOVE_ARRIVED&&pos(w,unit).x==4.5f,"actual swept motion traverses exact-width corridor");}
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
}
static void shared_clearance_cache(){
    v::Content content{};scenario(&content,24,24,1,false);v::World w{};
    check(v::world_create(&w,&content,{{32,32,32},1<<20}),"cache class world");
    auto *actors=v::actors_create(&w,{12,1,1<<20,64,4,8});e::EcsEntity owner{},ids[9]{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"one-field cache owner");
    v::ActorSpawn spawn[9]{};
    for(uint32_t i=0;i<9;++i)spawn[i]={owner,0,-8.5f,-7.5f+2.f*i};
    check(v::actors_spawn(actors,spawn,9,ids)==v::ACTORS_OK,"separate actual actors");
    uint64_t shared{};check(v::flow_clearance_key(w.map,.25f,&shared),"first exact dilation key");
    for(uint32_t i=0;i<9;++i){
        const float radius=i==8?nextafterf(.5f,INFINITY):.25f+float(i)/32;
        const v::Motion motion{2,radius};uint64_t key{};
        check(e::ecs_set(w.ecs,ids[i],w.motion,&motion)==e::ECS_OK&&v::flow_clearance_key(w.map,radius,&key)&&
            (key==shared)==(i<8),"native radii map to same exact class only");
    }
    const uint64_t start=now_ns();
    for(uint32_t i=0;i<8;++i){
        check(v::actors_move_access(actors,owner,ids[i],.5f,.5f,5.f)==v::ACTORS_OK,"same class access accepted with one field");
        for(uint32_t j=0;j<i;++j)check(order(w,ids[j]).route==order(w,ids[i]).route&&order(w,ids[j]).destination!=order(w,ids[i]).destination,"shared graph distinct access slots");
    }
    const uint64_t elapsed=now_ns()-start;
    check(v::actors_move_access(actors,owner,ids[8],.5f,.5f,5.f)==v::ACTORS_LIMIT&&order(w,ids[8]).state==v::MOVE_IDLE,"adjacent physical radius class cannot steal active field");
    const auto stats=v::actors_stats(actors);
    check(stats.route_requests==9&&stats.route_builds==1&&stats.route_cache_hits==7&&stats.route_cache_full==1,"one real build seven reuse hits one distinct-class refusal");
    uint32_t arrived{};
    for(uint32_t tick=0;tick<300&&arrived<8;++tick){
        check(v::actors_tick(actors,.1f),"shared graph physical movement");arrived=0;
        for(uint32_t i=0;i<8;++i){const auto p=pos(w,ids[i]);const float radius=v::actor_collision_radius(w,ids[i]);
            check(v::map_footprint_clear(w.map,p.x,p.z,radius*2,radius*2),"actual physical footprint stays clear");
            arrived+=order(w,ids[i]).state==v::MOVE_ARRIVED;
        }
    }
    check(arrived==8,"all independently reserved access commands arrive");
    printf("Exact clearance cache: 8/8 access commands, 1 build, 7 hits, adjacent-class limit; issue %.3f ms\n",double(elapsed)/1e6);
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
    scenario(&content,16,12,1.2f,false);check(v::world_create(&w,&content,{{16,32,32},1<<20}),"fractional key world");
    uint64_t first{},second{},repeat{};
    check(v::flow_clearance_key(w.map,.1f,&first)&&v::flow_clearance_key(w.map,nextafterf(.1f,INFINITY),&second)&&
        v::flow_clearance_key(w.map,.1f,&repeat)&&first==repeat&&first!=second,"fractional grid keys preserve exact radii");
    v::world_destroy(&w);v::content_destroy(&content);
}
static void partial_uniform_los(){
    v::Content content{};scenario(&content,16,16,1,false);
    v::World w{};check(v::world_create(&w,&content,{{16,32,32},1<<20}),"partial uniform world");
    uint32_t center{},other{},goal{},weighted{};
    check(v::map_world_to_cell(w.map,.5f,.5f,&center)&&v::map_world_to_cell(w.map,-1.5f,1.5f,&other)&&
          v::map_world_to_cell(w.map,5.5f,5.5f,&goal)&&v::map_world_to_cell(w.map,-6.5f,-6.5f,&weighted)&&
          v::map_set_cost(w.map,center,0)&&v::map_set_cost(w.map,other,0),"two disjoint blockers");
    auto *field=v::flow_create(v::map_cell_count(w.map),1<<20);
    check(field&&v::flow_build(field,w.map,goal,.35f)&&!v::flow_uniform_cost(field,w.map),"actual partially blocked flow");
    check(v::flow_uniform_bounds(field,w.map,3.1,-6.9,6.9,6.9)&&
          !v::flow_uniform_bounds(field,w.map,-6.9,-6.9,6.9,6.9)&&
          !v::flow_uniform_bounds(field,w.map,-2,-1,1,2.1)&&
          !v::flow_uniform_bounds(field,w.map,7,-1,8.01,1),"clear side, crossing bounds, combined obstacles, map boundary");
    check(v::flow_uniform_bounds(field,w.map,1,-1,2,2)&&
          !v::flow_uniform_bounds(field,w.map,nextafter(1.,0.),-1,2,2)&&
          v::flow_uniform_bounds(field,w.map,1.1,.1,1.9,.9)&&
          !v::flow_uniform_bounds(field,w.map,.1,.1,.9,.9),"exact touching bounds, adjacent overlap, clear and blocked same-cell AABB");
    uint32_t inserted{};
    check(v::map_world_to_cell(w.map,4.5f,-3.5f,&inserted)&&v::map_set_cost(w.map,inserted,0)&&
          !v::flow_uniform_bounds(field,w.map,3.1,-6.9,6.9,6.9)&&v::flow_build(field,w.map,goal,.35f)&&
          !v::flow_uniform_bounds(field,w.map,3.1,-6.9,6.9,6.9)&&v::map_set_cost(w.map,inserted,1)&&
          v::flow_build(field,w.map,goal,.35f)&&v::flow_uniform_bounds(field,w.map,3.1,-6.9,6.9,6.9),"insert and remove dynamic blocker");
    check(v::map_set_cost(w.map,weighted,2)&&!v::flow_uniform_bounds(field,w.map,3.1,-6.9,6.9,6.9)&&
          v::flow_build(field,w.map,goal,.35f)&&!v::flow_uniform_bounds(field,w.map,3.1,-6.9,6.9,6.9),"stale and weighted field fallback");
    check(v::map_set_cost(w.map,weighted,1)&&v::flow_build(field,w.map,goal,.6f)&&
          !v::flow_uniform_bounds(field,w.map,3.1,-6.9,6.9,6.9),"nonzero graph dilation fallback");
    v::flow_destroy(field);
    auto *actors=v::actors_create(&w,{4,2,1<<20,64});
    e::EcsEntity owner{},unit{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"partial uniform actor owner");
    const v::ActorSpawn spawn{owner,0,-6.5f,-6.5f};
    check(v::actors_spawn(actors,&spawn,1,&unit)==v::ACTORS_OK&&v::actors_move(actors,owner,&unit,1,5.5f,5.5f)==v::ACTORS_OK,
          "actual route crossing centered obstacle");
    for(unsigned i=0;i<200&&order(w,unit).state!=v::MOVE_ARRIVED;++i){
        check(v::actors_tick(actors,.1f),"actual crossing tick");
        const auto p=pos(w,unit);const float diameter=2*v::actor_collision_radius(w,unit);
        check(v::map_footprint_clear(w.map,p.x,p.z,diameter,diameter),"crossing fallback never enters blocked cell");
    }
    check(order(w,unit).state==v::MOVE_ARRIVED,"crossing arrives via valid route");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
    scenario(&content,16,16,1.2f,false);
    check(v::world_create(&w,&content,{{16,32,32},1<<20}),"fractional bounds world");
    check(v::map_world_to_cell(w.map,.6f,.6f,&center)&&v::map_world_to_cell(w.map,6.6f,6.6f,&goal)&&
          v::map_set_cost(w.map,center,0),"fractional blocker");
    field=v::flow_create(v::map_cell_count(w.map),1<<20);
    check(field&&v::flow_build(field,w.map,goal,.2f)&&!v::flow_uniform_bounds(field,w.map,3,-4,6,6),"fractional grid fallback");
    v::flow_destroy(field);v::world_destroy(&w);v::content_destroy(&content);
    puts("Partial uniform LOS conservative bounds, dynamic blocker, stale/weighted/dilation/fractional fallback and actual obstacle crossing PASS");
}
static void partial_uniform_segment_los(){
    uint32_t seed=UINT32_C(0x56f2119d);
    auto next=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    constexpr uint32_t side=64, trials=12000;
    uint32_t novel=0,accepted=0;
    const float sizes[]{.5f,1.f,2.f};
    for(float size:sizes){
        v::Content content{};scenario(&content,side,side,size,false);
        v::World w{};check(v::world_create(&w,&content,{{16,32,32},1<<20}),"segment proof world");
        uint32_t center{},other{},goal{};
        check(v::map_world_to_cell(w.map,.5f*size,.5f*size,&center)&&
              v::map_world_to_cell(w.map,-1.5f*size,1.5f*size,&other)&&
              v::map_world_to_cell(w.map,20.5f*size,20.5f*size,&goal)&&
              v::map_set_cost(w.map,center,0)&&v::map_set_cost(w.map,other,0),"segment proof blockers");
        auto *field=v::flow_create(v::map_cell_count(w.map),1<<20);
        const float radius=.35f*size;
        check(field&&v::flow_build(field,w.map,goal,radius),"segment proof field");
        auto proof=[&](float ax,float az,float bx,float bz,float r){
            return v::flow_uniform_segment(field,w.map,ax*size,az*size,bx*size,bz*size,r*size);
        };
        check(!v::flow_uniform_bounds(field,w.map,-20.35*size,-2.35*size,2.35*size,20.35*size)&&
              proof(-20,-2,2,20,.35f),"diagonal clear despite bounding box overlap");
        check(!proof(-20,-20,20,20,.35f)&&!proof(-20,0,20,0,.35f)&&
              !proof(-33,-2,2,20,.35f),"crossing/touching/outside fallback");
        for(uint32_t i=0;i<trials;++i){
            sp::Point a{0,0,0},b{1,0,0};
            check(v::map_cell_center(w.map,next()%(side*side),&a.x,&a.z)&&
                  v::map_cell_center(w.map,next()%(side*side),&b.x,&b.z),"random actual centers");
            // Include non-centred binary32 positions and larger actual swept
            // radii than the cached graph's nominal radius.
            const float ox=float(int(next()%9)-4)*size*.125f,oz=float(int(next()%9)-4)*size*.125f;
            a.x+=ox;a.z+=oz;b.x-=oz;b.z+=ox;
            const float r=size*(.1f+float(next()%8)*.1f);
            const bool box=v::flow_uniform_bounds(field,w.map,fmin(double(a.x),b.x)-r,fmin(double(a.z),b.z)-r,
                                                  fmax(double(a.x),b.x)+r,fmax(double(a.z),b.z)+r);
            const bool ok=v::flow_uniform_segment(field,w.map,a.x,a.z,b.x,b.z,r);
            check(!box||ok,"existing rectangle proof unchanged");
            if(!ok)continue;
            double actual{},fast{};
            check(v::detail::terrain_line_cost(w.map,field,r,a,b,0,&actual)&&
                  v::detail::terrain_line_cost(w.map,field,r,a,b,1,&fast)&&
                  fabs(actual-fast)<=8*(2*double(side)+1)*DBL_EPSILON*fmax(1.,fast),
                  "segment proof never skips failing exact DDA or exceeds its cost roundoff gate");
            ++accepted;novel+=!box;
        }
        check(v::map_set_cost(w.map,center,1)&&!proof(-20,-2,2,20,.35f)&&
              v::flow_build(field,w.map,goal,radius)&&proof(-20,-2,2,20,.35f),"stale proof rejects and rebuild refreshes");
        check(v::map_set_cost(w.map,center,2)&&v::flow_build(field,w.map,goal,radius)&&
              !proof(-20,-2,2,20,.35f),"weighted fallback unchanged");
        check(v::map_set_cost(w.map,center,0)&&v::flow_build(field,w.map,goal,.6f*size)&&
              !proof(-20,-2,2,20,.35f),"dilated graph fallback");
        v::flow_destroy(field);v::world_destroy(&w);v::content_destroy(&content);
    }
    check(accepted&&novel>1000,"exercise additional segment proofs");
    printf("Partial uniform segment LOS: %u exact DDA comparisons, %u new proofs, %u tested segments\n",accepted,novel,trials*3);
}
static void swept_graph_cost(){
    const float sizes[]{1.f,1.2f,.5f};
    const float radii[]{.2f,.55f,1.3f};
    for(float size:sizes){
        v::Content content{};scenario(&content,16,16,size,false);
        v::World w{};check(v::world_create(&w,&content,{{16,32,32},1<<20}),"swept graph world");
        constexpr uint32_t cols=16,goal=12+12*cols,inserted=3+3*cols;
        check(v::map_set_cost(w.map,8+8*cols,0)&&v::map_set_cost(w.map,5+9*cols,0)&&
              v::map_set_cost(w.map,4+4*cols,3),"distributed weighted blockers");
        auto *field=v::flow_create(v::map_cell_count(w.map),1<<20);check(field,"swept graph field");
        auto compare=[&](uint32_t c,double left,double bottom,double right,double top){
            uint32_t next{};uint16_t expected_cost{},actual_cost{};
            const auto state=v::flow_next(field,w.map,c,&next);
            const bool expected=(state==v::FlowStatus::step||state==v::FlowStatus::reached)&&
                v::map_cell_cost(w.map,c,&expected_cost)&&expected_cost&&v::map_bounds_clear(w.map,left,bottom,right,top);
            const bool actual=v::flow_swept_cell_cost(field,w.map,c,left,bottom,right,top,&actual_cost);
            check(actual==expected&&(!actual||actual_cost==expected_cost),"exact sweep/cost equivalent to original map raster");
        };
        for(float graph_radius:radii){
            check(v::flow_build(field,w.map,goal,graph_radius),"weighted graph dilation build");
            for(uint32_t c=0;c<v::map_cell_count(w.map);++c){
                float x{},z{};check(v::map_cell_center(w.map,c,&x,&z),"actual graph center");
                // Mixed-size actors and endpoints in/out of cell, exact
                // boundaries, diagonal steps, and map boundary rejection.
                for(float physical:radii)for(int dx=-1;dx<=1;++dx)for(int dz=-1;dz<=1;++dz){
                    const double ex=double(x)+dx*size*.5,ez=double(z)+dz*size*.5;
                    compare(c,fmin(double(x),ex)-physical,fmin(double(z),ez)-physical,
                              fmax(double(x),ex)+physical,fmax(double(z),ez)+physical);
                }
                const double left=(double(c%cols)-1)*size-cols*double(size)*.5;
                const double right=left+3*double(size),bottom=(double(c/cols)-1)*size-cols*double(size)*.5,top=bottom+3*double(size);
                compare(c,left,bottom,right,top);
                compare(c,nextafter(left,-INFINITY),bottom,right,top);
                compare(c,left,bottom,nextafter(right,INFINITY),top);
                compare(c,left,bottom,left,top);
                compare(c,NAN,bottom,right,top);
            }
            check(v::map_set_cost(w.map,inserted,0),"dynamic block");
            compare(goal,3*size,3*size,4*size,4*size); // stale field rejects even unrelated bounds
            check(v::flow_build(field,w.map,goal,graph_radius),"rebuild after dynamic block");
            compare(inserted,-5*size,-5*size,-4*size,-4*size);
            check(v::map_set_cost(w.map,inserted,1)&&v::flow_build(field,w.map,goal,graph_radius),"restore dynamic map");
        }
        v::flow_destroy(field);v::world_destroy(&w);v::content_destroy(&content);
    }
    puts("Weighted dilated swept graph cost matches original raster at boundaries, mixed radii, fractional grids and revisions PASS");
}
// Independent slow oracle: preserve DDA split and rounded binary32
// endpoints, but validate every portion through the public map raster
// and field edge query, never the optimized swept-dilation proof.
static bool reference_line_cost(const v::TerrainMap *map,const v::FlowField *field,float radius,
                                const sp::Point &from,const sp::Point &to,double *out){
    const double dx=double(to.x)-from.x,dz=double(to.z)-from.z,cell=v::map_cell_size(map);
    const double distance=sqrt(dx*dx+dz*dz)/cell;
    if(!isfinite(distance))return false;
    uint32_t first{},last{};
    if(!v::map_world_to_cell(map,from.x,from.z,&first)||!v::map_world_to_cell(map,to.x,to.z,&last))return false;
    auto in_graph=[&](uint32_t c){uint32_t next{};const auto state=v::flow_next(field,map,c,&next);
        return state==v::FlowStatus::step||state==v::FlowStatus::reached;};
    if(!in_graph(first)||!in_graph(last))return false;
    const uint32_t columns=v::map_columns(map),rows=v::map_rows(map);
    const double gx=double(from.x)/cell+columns*.5,gz=double(from.z)/cell+rows*.5;
    const double vx=dx/cell,vz=dz/cell;
    const int64_t sx=vx>0?1:vx<0?-1:0,sz=vz>0?1:vz<0?-1:0;
    int64_t x=first%columns,z=first/columns;
    double tx=sx?(double(x+(sx>0))-gx)/vx:INFINITY;
    double tz=sz?(double(z+(sz>0))-gz)/vz:INFINITY;
    const double step_x=sx?fabs(1/vx):INFINITY,step_z=sz?fabs(1/vz):INFINITY;
    double t=0,cost=0;sp::Point previous=from;
    const uint64_t limit=uint64_t(columns)+rows+1;
    for(uint64_t i=0;i<limit;++i){
        if(x<0||x>=columns||z<0||z>=rows)return false;
        const double end=fmin(1.,fmax(t,fmin(tx,tz)));
        if(end>t||end==1){
            uint16_t weight{};
            const uint32_t crossed=uint32_t(x)+uint32_t(z)*columns;
            const sp::Point point=end==1?to:sp::Point{from.key,float(double(from.x)+dx*end),float(double(from.z)+dz*end)};
            if(!in_graph(crossed)||!v::map_cell_cost(map,crossed,&weight)||!weight||
               !v::map_bounds_clear(map,fmin(double(previous.x),point.x)-radius,fmin(double(previous.z),point.z)-radius,
                                     fmax(double(previous.x),point.x)+radius,fmax(double(previous.z),point.z)+radius))return false;
            cost+=(end-t)*distance*weight;
            previous=point;t=end;
        }
        if(end==1){*out=cost;return true;}
        const bool horizontal=tx<=tz,vertical=tz<=tx;
        if(horizontal){x+=sx;tx+=step_x;}
        if(vertical){z+=sz;tz+=step_z;}
    }
    return false;
}
static void weighted_segment_differential(){
    constexpr uint32_t cols=37,rows=29,count=cols*rows,trials=4096;
    const float sizes[]{.125f,.5f,1.f,1.2f,2.f};
    const float radii[]{0,.25f,.5f,.55f,1.3f};
    uint32_t seed=UINT32_C(0xa6c8d913),tested=0,passed=0;
    auto next=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    for(float size:sizes){
        uint16_t costs[count];for(uint32_t c=0;c<count;++c)costs[c]=uint16_t(1+(c%5));
        const uint32_t goal=(rows/2)*cols+cols/2;
        // A weighted lane and separated obstacles; largest graph radius
        // still admits the center root. Some routes succeed, some fail.
        for(uint32_t z=3;z<rows-3;z+=7)for(uint32_t x=3;x<cols-3;x+=9)
            if(abs(int(x)-int(cols/2))>3||abs(int(z)-int(rows/2))>3)costs[z*cols+x]=0;
        auto *map=v::map_create({cols,rows,size,costs},1<<20);auto *field=v::flow_create(count,1<<20);
        auto *other=v::map_create({cols,rows,size,costs},1<<20);
        check(map&&field&&other,"line differential terrain");
        for(float graph_radius:radii){
            check(v::flow_build(field,map,goal,graph_radius*size),"weighted segment shared field");
            for(uint32_t i=0;i<trials;++i){
                sp::Point a{0,0,0},b{1,0,0};
                check(v::map_cell_center(map,next()%count,&a.x,&a.z)&&v::map_cell_center(map,next()%count,&b.x,&b.z),"random centers");
                // Half-cell offsets include exact borders and excursions
                // beyond the map; the four modes force horizontal, vertical,
                // coincident and ordinary diagonal paths.
                a.x+=float(int(next()%9)-4)*size*.125f;a.z+=float(int(next()%9)-4)*size*.125f;
                b.x+=float(int(next()%9)-4)*size*.125f;b.z+=float(int(next()%9)-4)*size*.125f;
                if(i%8==0)b.z=a.z;else if(i%8==1)b.x=a.x;else if(i%8==2){b.x=a.x;b.z=a.z;}
                const float physical=radii[next()%5]*size;
                double expected=-1,actual=-1;
                const bool ref=reference_line_cost(map,field,physical,a,b,&expected);
                const bool ok=v::flow_line_cost(field,map,physical,a.x,a.z,b.x,b.z,&actual);
                check(ok==ref&&actual==expected,"exact weighted segment matches independent raster and cost");
                ++tested;passed+=ok;
            }
        }
        float x{},z{};check(v::map_cell_center(map,goal,&x,&z),"valid root");double sentinel=123;
        check(!v::flow_line_cost(field,other,.1f,x,z,x,z,&sentinel)&&sentinel==123&&
              !v::flow_line_cost(field,map,-1,x,z,x,z,&sentinel)&&sentinel==123&&
              !v::flow_line_cost(field,map,NAN,x,z,x,z,&sentinel)&&sentinel==123&&
              !v::flow_line_cost(field,map,.1f,NAN,z,x,z,&sentinel)&&sentinel==123&&
              !v::flow_line_cost(field,map,.1f,x,z,x,z,nullptr),"invalid geometry and wrong map fail without writes");
        check(v::map_set_cost(map,goal,99)&&!v::flow_line_cost(field,map,.1f,x,z,x,z,&sentinel)&&sentinel==123&&
              v::flow_build(field,map,goal,.1f)&&v::flow_line_cost(field,map,.1f,x,z,x,z,&sentinel)&&sentinel==0,
              "stale field fails and exact rebuild restores query");
        v::flow_destroy(field);v::map_destroy(other);v::map_destroy(map);
    }
    check(passed>1000&&passed<tested,"exercise both traversable and blocked segments");
    printf("Weighted segment differential: %u exact raster comparisons, %u successful\n",tested,passed);
}
static void swept_circle_differential(){
    // Strict non-overlap at exact tangency, including parallel and
    // coincident trajectories. Compare independent unclipped expression
    // on actual finite binary32 coordinates at many physical scales.
    auto reference=[](double x,double z,double vx,double vz,double r){
        const double speed2=vx*vx+vz*vz;
        const double t=speed2>0?fmax(0.,fmin(1.,-(x*vx+z*vz)/speed2)):0.;
        const double cx=x+vx*t,cz=z+vz*t;
        return cx*cx+cz*cz<r*r;
    };
    auto actual=[](double x,double z,double vx,double vz,double r){
        return v::detail::relative_paths_overlap(x,z,vx,vz,vx*vx+vz*vz,r);
    };
    check(!actual(-2,1,4,0,1)&&actual(-2,nextafterf(1,0),4,0,1)&&
          !actual(-2,nextafterf(1,INFINITY),4,0,1)&&!actual(1,0,0,0,1)&&
          actual(0,0,0,0,1)&&actual(-2,0,4,0,1),"strict swept circle tangent and stationary boundaries");
    const int scales[]{-100,-20,0,20,100};
    uint32_t seed=UINT32_C(0x1c8974b3),hits=0;
    auto next=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    for(int scale:scales)for(uint32_t i=0;i<20000;++i){
        auto coordinate=[&](){return ldexpf(float(int(next()%2049)-1024),scale);};
        const float ax=coordinate(),az=coordinate(),bx=coordinate(),bz=coordinate();
        const float aex=coordinate(),aez=coordinate(),bex=i%2?coordinate():bx,bez=i%2?coordinate():bz;
        const double x=double(ax)-bx,z=double(az)-bz;
        const double vx=(double(aex)-ax)-(double(bex)-bx),vz=(double(aez)-az)-(double(bez)-bz);
        const double r=double(fabsf(coordinate()))+fabsf(coordinate());
        const bool ok=actual(x,z,vx,vz,r);check(ok==reference(x,z,vx,vz,r),"precomputed sweep projection preserves exact overlap");hits+=ok;
    }
    check(hits>1000&&hits<99000,"swept circle oracle covers both outcomes");
    printf("Swept circle differential: 100000 exact comparisons, %u overlaps\n",hits);
}
static void retained_corpse_query(){
    v::Content content{};scenario(&content,16,12,1,false);
    v::World w{};check(v::world_create(&w,&content,{{32,32,32},1024*1024}),"retained body world");
    auto *actors=v::actors_create(&w,{8,4,1024*1024,64});check(actors,"retained body actor runtime");
    e::EcsEntity owner{},units[4]{};
    check(v::world_add_player(&w,0,&owner)==e::ECS_OK,"retained body test owner");
    const v::ActorSpawn spawns[]{{owner,0,-5.5f,-3.5f},{owner,0,-3.5f,-3.5f},
                               {owner,0,-1.5f,-3.5f},{owner,0,.5f,-3.5f}};
    check(v::actors_spawn(actors,spawns,4,units)==v::ACTORS_OK,"retained body test spawn");
    check(v::actors_tick(actors,.2f)&&v::actors_stats(actors).actors==4,"empty corpse pool admits actual living actors");
    // A mod dependency or retirement OOM may retain native Motion/MoveOrder.
    // Mark an intentionally positive-HP retained body, plus a dead actor and
    // a live healthless actor: collection must be equivalent to its prior
    // presence and optional-health policy, even when sparse exclusion splits
    // archetype rows into contiguous chunks.
    const v::Corpse retained{1,true};const v::Health dead{0};
    check(e::ecs_add(w.ecs,units[1],w.corpse,&retained)==e::ECS_OK&&
          e::ecs_has(w.ecs,units[1],w.motion)&&e::ecs_has(w.ecs,units[1],w.movement)&&
          e::ecs_set(w.ecs,units[3],w.health,&dead)==e::ECS_OK&&
          e::ecs_remove(w.ecs,units[2],w.health)==e::ECS_OK,"retain corpse and optional health cases");
    const auto body_pos=pos(w,units[1]),dead_pos=pos(w,units[3]);
    const auto body_order=order(w,units[1]),dead_order=order(w,units[3]);
    check(v::actors_move(actors,owner,&units[0],1,-5.5f,-1.5f)==v::ACTORS_OK&&
          v::actors_move(actors,owner,&units[2],1,-1.5f,-1.5f)==v::ACTORS_OK&&
          v::actors_tick(actors,.2f)&&v::actors_stats(actors).actors==2&&
          v::actors_stats(actors).moved==2,"only healthy and healthless living actor rows move");
    check(same_pos(pos(w,units[1]),body_pos)&&same_pos(pos(w,units[3]),dead_pos)&&
          order(w,units[1]).state==body_order.state&&order(w,units[3]).state==dead_order.state,
          "retained positive-health corpse and dead actor remain inert");
    check(e::ecs_remove(w.ecs,units[1],w.corpse)==e::ECS_OK&&v::actors_tick(actors,.2f)&&
          v::actors_stats(actors).actors==3,"last removed corpse becomes eligible again in a new query");
    v::actors_destroy(actors);v::world_destroy(&w);v::content_destroy(&content);
    puts("Actor collection: empty/populated/emptied corpse pool, healthless live actor and retained body PASS");
}
int main(int argc,char **argv){
    if(argc==1){retained_corpse_query();swept_circle_differential();weighted_segment_differential();swept_graph_cost();partial_uniform_los();partial_uniform_segment_los();shared_clearance_cache();exact_corridor(nextafterf(.5f,0),true);exact_corridor(.5f,true);exact_corridor(nextafterf(.5f,INFINITY),false);straight_targets();access_near_side();actual_body_scale();equal_cost_corner();logic();elevated();stationary_detour();retained_detour_repair();detour_incoming_edge_repair();physical_detour_radius();blocked_player_click();formation_through_gap();formation_selection(127);return 0;}
    check(argc==3 && (!strcmp(argv[1],"--scale")||!strcmp(argv[1],"--formation-scale")||!strcmp(argv[1],"--addressed-formation-scale")||!strcmp(argv[1],"--formation-selection-bench")),"usage: movement_test [--scale|--formation-scale|--addressed-formation-scale|--formation-selection-bench count]");
    char *end{}; unsigned long n=strtoul(argv[2],&end,10); check(*argv[2]&&!*end&&n<=UINT32_MAX,"unit count");
    if(!strcmp(argv[1],"--formation-selection-bench")){formation_selection(uint32_t(n));return 0;}
    scale(uint32_t(n),strcmp(argv[1],"--scale")!=0,!strcmp(argv[1],"--addressed-formation-scale"));
}
