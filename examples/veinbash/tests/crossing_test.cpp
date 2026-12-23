#include "simulation/actors/actors.hpp"
#include "asset_wait.hpp"
#include "content/content.hpp"
#include "simulation/actors/navigation.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool valid,const char *label,const char *error="") {
    if(!valid){fprintf(stderr,"Crossing: %s (%s)\n",label,error);exit(1);}
}
constexpr v::ContentLimits limits{4096,1<<20,4<<20,1<<16,1000000};
static bool load(v::Content *out,const char *mutation,char *error,size_t error_size) {
    char source[4096]{};
    const int n=snprintf(source,sizeof(source),R"LUA(
local costs,heights={},{}
for i=1,48 do costs[i]=1 end
for z=0,6 do for x=0,8 do heights[#heights+1]=(x>=3 and x<=5) and -2 or 1 end end
local m={columns=8,rows=6,cell_size=2,costs=costs,heights=heights,max_gradient=2,water_level=0,
 starts={{id='start',building='hall',x=-7,z=-5}},
 paths={{x0=-7,z0=-5,x1=7,z1=-5,width=1,cost=1}},
 bridges={{x0=2,z0=2,x1=6,z1=4,height=1,cost=1,along_x=true}}}
%s
return {version=3,prefabs={{id='walker',components={identity={name='Walker'},mesh={key='walker.mesh'},health={hp=100},motion={speed=2,radius=.35}}},
{id='hall',components={identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map=m}
)LUA",mutation);
    check(n>0&&size_t(n)<sizeof(source),"fixture size");
    return v::content_load(out,source,size_t(n),limits,error,error_size);
}
static uint16_t cost(const v::TerrainMap *map,uint32_t cell) {
    uint16_t result{};
    check(v::map_cell_cost(map,cell,&result),"cell cost");
    return result;
}
static s::Vec3 position(const v::World &w,e::EcsEntity actor) {
    const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(w.ecs,actor,w.scene.local));
    check(t,"actor transform");return t->translation;
}
static v::MoveState state(const v::World &w,e::EcsEntity actor) {
    const auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs,actor,w.movement));
    check(move,"move order");return move->state;
}
static void shipped(const char *root) {
    namespace a=veingine::assets;
    const v::ContentLimits actual_limits{4096,16*1024*1024,16*1024*1024,1024*1024,8000000};
    auto *server=a::asset_server_create({root,4,1,1,1,128,actual_limits.max_source_bytes,32*1024*1024,4096});
    a::AssetTypeId type{};a::AssetHandle handle{};a::AssetInfo info{};
    check(server&&a::asset_register(server,v::content_asset_loader(&actual_limits),&type)==a::ASSET_OK&&
          a::asset_request(server,type,"veinbash.lua",0,&handle)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,handle,&info,5000)&&info.state==a::ASSET_READY,
          "actual scenario via confined AssetServer");
    const auto *c=a::asset_get(server,a::TypedAssetHandle<v::Content>{handle,type});
    check(c&&c->terrain.water_enabled&&c->terrain.bridge_count&&c->actor_count,"actual scenario water/bridge/actors");
    v::World w{};
    check(c->object_count<=UINT32_MAX-64&&v::world_create(&w,c,{{64+c->object_count,32,32},16*1024*1024}),"actual world with all authored blockers and roads");
    const auto &def=c->terrain;const auto &bridge=def.bridges[0];
    float sx{},sz{},gx{},gz{},x0{},z0{},x1{},z1{};
    check(v::terrain_bridge_rect(def,bridge,&x0,&z0,&x1,&z1),"actual deck coordinates");
    // A physical worker may be wider than one navigation cell. Pick a
    // clearance-valid lane within the authored approach strips (not the
    // outermost cell whose radius could intersect water alongside the deck).
    const float radius=prefab_radius(*c->actors[0]);
    uint32_t first=UINT32_MAX,last=UINT32_MAX;double best=INFINITY;
    const uint32_t lane_begin=bridge.along_x?bridge.z0:bridge.x0,
                   lane_end=bridge.along_x?bridge.z1:bridge.x1;
    auto *probe=v::flow_create(v::map_cell_count(w.map),16*1024*1024);
    check(probe!=nullptr,"approach reachability field");
    for(uint32_t lane=lane_begin;lane<lane_end;++lane){
        const uint32_t source=bridge.along_x?(bridge.x0-1)+lane*def.columns:
                             lane+(bridge.z0-1)*def.columns;
        const uint32_t target=bridge.along_x?bridge.x1+lane*def.columns:
                             lane+bridge.z1*def.columns;
        float px{},pz{},qx{},qz{};
        uint32_t step{};
        if(!v::map_cell_center(w.map,source,&px,&pz)||!v::map_cell_center(w.map,target,&qx,&qz)||
           !v::map_footprint_clear(w.map,px,pz,2*radius,2*radius)||
           !v::map_footprint_clear(w.map,qx,qz,2*radius,2*radius)||
           !v::flow_build(probe,w.map,target,radius)||v::flow_next(probe,w.map,source,&step)!=v::FlowStatus::step)
            continue;
        const double offset=fabs(double(lane)+.5-(double(lane_begin)+lane_end)*.5);
        if(offset<best){best=offset;first=source;last=target;}
    }
    v::flow_destroy(probe);
    check(first!=UINT32_MAX&&last!=UINT32_MAX&&v::map_cell_center(w.map,first,&sx,&sz)&&
          v::map_cell_center(w.map,last,&gx,&gz),"actual traversable approach lane");
    auto *actors=v::actors_create(&w,{8,4,16*1024*1024,64});
    e::EcsEntity owner{},actor{};
    check(actors&&v::world_add_player(&w,0,&owner)==e::ECS_OK,"actual actor runtime");
    const v::ActorSpawn spawn{owner,0,sx,sz};
    check(v::actors_spawn(actors,&spawn,1,&actor)==v::ACTORS_OK,"spawn actual actor at declared bridge approach");
    bool checked_water=false;
    for(uint32_t cell=0;cell<v::map_cell_count(w.map);++cell)
        if(v::terrain_cell_flooded(def,cell)&&!cost(w.map,cell)){
            float x{},z{};
            check(v::map_cell_center(w.map,cell,&x,&z)&&
                  v::actors_move(actors,owner,&actor,1,x,z)==v::ACTORS_NO_PATH,"shipped water rejects actual order");
            checked_water=true;break;
        }
    check(checked_water&&v::actors_move(actors,owner,&actor,1,gx,gz)==v::ACTORS_OK,"native shipped bridge route");
    bool crossed=false;
    uint32_t steps=0;
    for(;steps<400&&state(w,actor)!=v::MOVE_ARRIVED;++steps){
        check(v::actors_tick(actors,.2f),"shipped crossing tick");
        const auto p=position(w,actor);
        if(p.x>=x0&&p.x<x1&&p.z>=z0&&p.z<z1){check(p.y==bridge.height,"actual authored deck elevation");crossed=true;}
    }
    const auto arrived=position(w,actor);
    check(crossed&&state(w,actor)==v::MOVE_ARRIVED&&arrived.x==gx&&arrived.z==gz,"actual actor crossed shipped bridge");
    printf("Shipped native crossing: (%.1f,%.1f) -> (%.1f,%.1f), deck %.2fm, %u ticks.\n",sx,sz,gx,gz,bridge.height,steps);
    v::actors_destroy(actors);v::world_destroy(&w);
    check(a::asset_release(server,handle)==a::ASSET_OK,"release actual content");
    a::asset_server_destroy(server);
}
int main(int argc,char **argv) {
    check(argc==1||argc==2,"optional shipped asset root");
    char error[512]{};
    v::Content c{};
    check(load(&c,"",error,sizeof(error)),"valid creek and crossing Lua",error);
    const auto &def=c.terrain;
    check(def.water_enabled&&def.water_level==0&&def.bridge_count==1&&def.bridges,"surface data");
    float x0{},z0{},x1{},z1{},raw{},walk{},normal[3]{};
    check(v::terrain_bridge_rect(def,def.bridges[0],&x0,&z0,&x1,&z1)&&x0==-4&&x1==4&&z0==-2&&z1==2,
          "grid-aligned world rectangle");
    const uint32_t water=3,deck=3+2*8,left=1,right=6;
    check(v::terrain_cell_flooded(def,water)&&v::terrain_cell_flooded(def,deck)&&
          !v::terrain_cell_flooded(def,left)&&def.costs[water]==0&&def.costs[deck]==1&&
          !v::terrain_cell_walkable(def,water)&&v::terrain_cell_walkable(def,deck),"raw flooding and deck override");
    check(v::terrain_sample(def,-1,-1,&raw)&&raw==-2,"underlying raw ground retained");
    v::World w{};
    check(v::world_create(&w,&c,{{32,32,32},1024*1024}),"authoritative world");
    check(v::map_sample(w.map,-1,-1,&walk,normal)&&walk==1&&normal[0]==0&&normal[1]==1&&normal[2]==0&&
          v::map_sample(w.map,-1,-5,&walk)&&walk==-2,"actual elevated walk surface only on deck");
    check(cost(w.map,water)==0&&cost(w.map,deck)==1&&!v::map_set_cost(w.map,water,1),
          "path or runtime cost cannot reopen flooded ground");
    check(v::map_footprint_clear(w.map,0,0,.7f,.7f)&&
          !v::map_foundation_clear(w.map,0,0,.7f,.7f,100)&&
          !v::terrain_foundation_clear(def,0,0,.7f,.7f,100)&&
          !v::map_foundation_clear(w.map,0,-5,.7f,.7f,100),"walkable deck rejects foundations and water");
    auto *flow=v::flow_create(48,1024*1024);
    check(flow&&v::flow_build(flow,w.map,right,.35f),"build true crossing flow");
    uint32_t cell=left,steps=0,next{};
    bool crossed=false;
    for(;steps<48&&cell!=right;++steps){
        check(v::flow_next(flow,w.map,cell,&next)==v::FlowStatus::step,"reachable flow");
        const uint32_t x=next%8,z=next/8;
        if(x>=2&&x<6){check(z>=2&&z<4,"flow uses only actual bridge");crossed=true;}
        cell=next;
    }
    check(cell==right&&crossed,"crossing route reaches far bank");
    v::flow_destroy(flow);
    auto *actors=v::actors_create(&w,{8,4,1024*1024,64});
    e::EcsEntity player{},actor{},building{};
    check(actors&&v::world_add_player(&w,0,&player)==e::ECS_OK,"player");
    check(v::world_place_headquarters(&w,player,0,0,&building)==v::PLACEMENT_BLOCKED,
          "actual HQ refuses deck");
    const v::ActorSpawn spawn{player,0,-5,-5};
    check(v::actors_spawn(actors,&spawn,1,&actor)==v::ACTORS_OK,"spawn on dry bank");
    check(v::actors_move(actors,player,&actor,1,1,-5)==v::ACTORS_NO_PATH,"reject underwater destination");
    check(v::actors_move(actors,player,&actor,1,5,-5)==v::ACTORS_OK,"issue crossing order");
    crossed=false;
    for(steps=0;steps<200&&state(w,actor)!=v::MOVE_ARRIVED;++steps){
        const auto before=position(w,actor);
        check(v::actors_tick(actors,.2f),"simulation tick");
        const auto after=position(w,actor);
        check(hypotf(after.x-before.x,after.z-before.z)<=.40001f&&
              v::map_footprint_clear(w.map,after.x,after.z,.7f,.7f),"continuous actor clearance");
        if(after.x>=-4&&after.x<4){check(after.z>=-2&&after.z<2&&after.y==1,"actual actor uses deck elevation");crossed=true;}
    }
    const auto arrived=position(w,actor);
    check(crossed&&state(w,actor)==v::MOVE_ARRIVED&&arrived.x==5&&arrived.z==-5&&arrived.y==1,
          "actor reaches far bank only across deck");
    v::actors_destroy(actors);v::world_destroy(&w);
    auto *owned=v::map_create(def,1024*1024);
    check(owned&&v::map_allocated_bytes(owned)>1&&!v::map_create(def,v::map_allocated_bytes(owned)-1),
          "optional bridge lookup counted in terrain budget");
    const auto *old_bridges=def.bridges;
    const auto old_bytes=c.allocated_bytes;
    const char *invalid[]{
        "m.water_level=0/0","m.water_level='0'","m.bridges[1].x0=2.5","m.bridges[1].x0=0",
        "m.bridges[1].x1=9","m.bridges[1].height=0","m.bridges[1].height=2",
        "m.bridges[1].cost=0","m.bridges[1].along_x=1","m.bridges[1].along_x=false",
        "m.bridges[2]=m.bridges[1]","costs[3+2*8]=0",
        "m.starts[1].x=0; m.starts[1].z=0","m.starts[1].x=0; m.starts[1].z=-5"
    };
    for(const char *mutation:invalid){
        error[0]=0;
        check(!load(&c,mutation,error,sizeof(error))&&*error&&c.terrain.bridges==old_bridges&&
              c.allocated_bytes==old_bytes,"reject malformed/discontinuous bridge transactionally",mutation);
    }
    v::Content sealed{};
    check(load(&sealed,"m.objects={{mesh='block.mesh',x=-5,z=0,yaw=0,scale=1,width=1,depth=1}}",error,sizeof(error))&&
          !v::world_create(&w,&sealed,{{32,32,32},1024*1024}),"static blocker may not seal initial bridge approach");
    v::content_destroy(&sealed);
    check(load(&sealed,"m.bridges=nil",error,sizeof(error))&&v::world_create(&w,&sealed,{{32,32,32},1024*1024}),
          "same map without bridge");
    flow=v::flow_create(48,1024*1024);
    check(flow&&v::flow_build(flow,w.map,right,.35f)&&
          v::flow_next(flow,w.map,left,&next)==v::FlowStatus::unreachable,"without deck no route across water");
    v::flow_destroy(flow);v::world_destroy(&w);v::content_destroy(&sealed);
    check(load(&sealed,"m.water_level=nil; for x=2,5 do costs[x+8+1]=0; costs[x+32+1]=0 end",error,sizeof(error))&&
          v::world_create(&w,&sealed,{{32,32,32},1024*1024}),"dry elevated deck with blocked sides",error);
    check(!v::map_set_cost(w.map,3+8,1),"cannot reopen a discontinuous formerly blocked side");
    v::world_destroy(&w);v::content_destroy(&sealed);
    const float flat_heights[]{0,0,0,0};const uint16_t flat_cost[]{1};
    const v::TerrainDefinition flat{1,1,1,flat_cost,flat_heights,1,true,0};
    check(!v::terrain_cell_flooded(flat,0)&&v::terrain_cell_walkable(flat,0),"datum equality is dry");
    v::content_destroy(&c);
    check(v::map_sample(owned,0,0,&walk)&&walk==1,"runtime owns deck after source destroyed");
    v::map_destroy(owned);
    puts("Water/crossing Lua validation, budgets, real navigation and actors, continuous deck elevations, foundations passed.");
    if(argc==2)shipped(argv[1]);
}
