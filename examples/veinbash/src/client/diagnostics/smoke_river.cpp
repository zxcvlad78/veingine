#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/app/world_runtime.hpp"
#include "client/render/view.hpp"
#include "client/render/render.hpp"
#include "simulation/world/map.hpp"
#include "veingine/renderer3d/system.hpp"
namespace veingine::examples::veinbash::client {
bool smoke_river(Client &c,const char *capture_path){
    const auto fail=[&](const char *why){fprintf(stderr,"River smoke: %s (%s)\n",why,c.status);return false;};
    if(!c.smoke||!c.match||!c.content||!capture_path||!c.content->terrain.water_enabled||
       !c.content->terrain.bridge_count||c.local_player>=c.match->player_count)return fail("no river match");
    const auto &terrain=c.content->terrain;const auto &bridge=terrain.bridges[0];
    float x0{},z0{},x1{},z1{};if(!terrain_bridge_rect(terrain,bridge,&x0,&z0,&x1,&z1))return fail("bridge rectangle");
    const auto owner=c.match->players[c.local_player].entity;const auto &site=*c.match->players[c.local_player].start;
    if(needs_headquarters(c)&&!place(c,c.local_player,site.x,site.z))return fail("place HQ");
    const float cx=(x0+x1)*.5f,cz=(z0+z1)*.5f;
    uint32_t target{};float x{},z{};
    if(!map_world_to_cell(c.match->world.map,cx,cz,&target)||!map_cell_center(c.match->world.map,target,&x,&z)||
       !terrain_cell_flooded(terrain,target))return fail("target not flooded deck");
    ecs::EcsEntity subject{};float distance=FLT_MAX,speed=0;
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &pos){
        if(a.owner!=owner)return;
        const auto *m=world_motion(c.match->world,e);const float d=hypotf(pos.translation.x-x,pos.translation.z-z);
        if(m&&m->speed>0&&d<distance){subject=e;distance=d;speed=m->speed;}
    });
    if(!subject.generation||!(speed>0))return fail("local actor");
    OrderCommand move{};move.kind=ORDER_MOVE;move.x=x;move.z=z;
    const auto issued=match_issue(c.match,owner,&subject,1,move,false);
    if(issued.accepted!=1){fprintf(stderr,"River issue status=%u native=%u\n",unsigned(issued.status),issued.native_status);return fail("move order");}
    const double limit=(double(distance)/speed*4+30)*1e9/c.match->step_ns;
    if(!(limit>0&&limit<UINT32_MAX))return fail("tick limit");
    const uint32_t max_ticks=uint32_t(ceil(limit));
    for(uint32_t i=0;i<max_ticks;++i){
        if(!smoke_tick(c,c.match->step_ns))return fail("fixed tick");
        const auto *pos=local(c,subject);uint32_t cell{};
        if(!pos||!map_world_to_cell(c.match->world.map,pos->translation.x,pos->translation.z,&cell))return fail("actor transform");
        if(cell==target&&hypotf(pos->translation.x-x,pos->translation.z-z)<terrain.cell_size*.25f){
            // Real vision comes from the moved simulation entity. Neither
            // fog nor the water/bridge render state is overridden.
            if(!match_visible(*c.match,owner,x,z))return fail("actor did not reveal bridge");
            c.cx=cx;c.cz=cz;c.height=c.config->camera_height;
            if(!draw(&c,nullptr)||!capture(c,capture_path))return fail("rendered capture");
            const auto render=r3::render_stats(c.render);const auto asset=assets::asset_stats(c.assets.server);
            printf("River metrics: %u submitted meshes, %u draw calls, %llu triangles, %zu render scratch bytes, %zu asset payload bytes\n",
                   render.submitted,render.draw_calls,(unsigned long long)render.triangles,render.allocated_bytes,asset.payload_bytes);
            printf("River smoke: real ordered actor reached the flooded deck in %u ticks; revealed actual bridge and water PASS\n",i+1);
            return true;
        }
    }
    const auto *pos=local(c,subject);if(pos)fprintf(stderr,"River actor at %.3f,%.3f goal %.3f,%.3f after %u ticks\n",pos->translation.x,pos->translation.z,x,z,max_ticks);
    return fail("actor did not arrive");
}
}
