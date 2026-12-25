#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/render/render.hpp"
#include "client/render/stain_overlay.hpp"
#include "client/render/view.hpp"
#include "simulation/surface/stain_runtime.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/animation/player.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace veingine::examples::veinbash::client {
bool smoke_stain_restored(Client &c,const char *prefix){
#define CHECK(x) do{if(!(x)){fprintf(stderr,"Stain visual smoke %d: %s (%s)\n",__LINE__,#x,c.status);return false;}}while(0)
    CHECK(prefix&&*prefix&&c.stain_overlay&&c.match&&c.match->stains);
    const auto *state=stain_runtime_state(c.match->stains);
    surface::StainRecord rows[16]{};surface::StainClock clock{};uint32_t count{};
    CHECK(surface::stain_capture(state,rows,16,&count,&clock)&&count==1&&rows[0].wet_ul==rows[0].volume_ul&&clock.rain_ns==0);
    const auto key=rows[0].key;StainSurfaceLocation location{};
    CHECK(stain_surface_location(c.content->terrain,c.match_config->stains,key.cell,key.subcell,&location));
    c.cx=float(location.x);c.cz=float(location.z);c.height=c.config->min_height;
    CHECK(surveyed(c,c.cx,c.cz));
    // Restored dead actors are already in their authored static pose on the
    // first actual frame. No simulation tick should be needed to lie them down.
    const auto &world=c.match->world;ecs::EcsQuery dead{};ecs::EcsBatch batch{};uint32_t corpses{};
    CHECK(ecs::ecs_query_begin(world.ecs,{&world.corpse,1},{},&dead)==ecs::ECS_OK);
    ecs::EcsStatus query_status{};while((query_status=ecs::ecs_query_next(&dead,&batch))==ecs::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
        ActorView actor{};CHECK(world_body_view(world,batch.entities[i],&actor)&&actor.definition<c.assets.actor_count);
        const auto &skin=c.assets.skins[actor.definition];const auto proxy=presentation_proxy(c.present,batch.entities[i]);
        const auto *player=static_cast<const animation::AnimationPlayer *>(ecs::ecs_get_const(c.present.ecs,proxy,c.actor_visual_ids.animation));
        CHECK(player&&skin.corpse_clip!=UINT32_MAX&&player->clip==skin.corpse_clip&&player->time==skin.corpse_time);++corpses;
    }
    CHECK(query_status==ecs::ECS_END&&corpses==2);
    // Compare the same camera/light/pose/tick with and without the real
    // surface overlay. Actual RGB changes, not merely a submitted draw call.
    auto visible_pixels=[&](uint32_t *changed){
        constexpr int side=64;uint8_t before[side*side*4]{},after[side*side*4]{};
        if(c.pw<side||c.ph<side||!c.h)return false;
        const int center_y=(c.ph+int((double(c.config->hud_height)-c.config->header_height)*c.ph/c.h))/2;
        const graphics::Viewport area{c.pw/2-side/2,center_y-side/2,side,side};
        if(!graphics::read_rgba(area,before,sizeof(before),&c.error))return false;
        auto *overlay=c.stain_overlay;c.stain_overlay=nullptr;
        const bool ok=draw(&c,nullptr)&&graphics::read_rgba(area,after,sizeof(after),&c.error);
        c.stain_overlay=overlay;
        if(!ok||!draw(&c,nullptr))return false;
        uint32_t n=0;for(size_t i=0;i<sizeof(before);i+=4)if(abs(int(before[i])-after[i])>2||abs(int(before[i+1])-after[i+1])>2||abs(int(before[i+2])-after[i+2])>2)++n;
        *changed=n;return true;
    };
    auto frame=[&](const char *label){
        char file[1024]{};const int n=snprintf(file,sizeof(file),"%s-%s.bmp",prefix,label);
        return n>0&&size_t(n)<sizeof(file)&&draw(&c,nullptr)&&capture(c,file);
    };
    CHECK(frame("wet"));uint32_t wet_pixels{},dry_pixels{},washed_pixels{};
    CHECK(visible_pixels(&wet_pixels)&&wet_pixels>0);
    const auto wet=client_stain_overlay_stats(c.stain_overlay);
    CHECK(wet.marks==1&&wet.draws==1&&wet.uploads&&wet.gpu_bytes);
    CHECK(draw(&c,nullptr));const auto idle=client_stain_overlay_stats(c.stain_overlay);
    CHECK(idle.uploads==wet.uploads&&idle.cell_reads==wet.cell_reads&&idle.due_reads==wet.due_reads);
    const uint64_t step=c.match->step_ns;
    surface::StainRecord current{};
    const uint64_t dry_limit=10000000000ULL/step;
    bool dried=false;
    for(uint64_t i=0;i<dry_limit;++i){
        CHECK(smoke_tick(c,step)&&surface::stain_find(state,key,&current));
        if(!current.wet_ul){dried=true;break;}
    }
    CHECK(dried&&current.volume_ul==rows[0].volume_ul&&surface::stain_clock(state).rain_ns==0&&frame("dry"));
    CHECK(visible_pixels(&dry_pixels)&&dry_pixels>0);
    const auto dry=client_stain_overlay_stats(c.stain_overlay);
    CHECK(dry.marks==1&&dry.draws==1&&dry.uploads>wet.uploads);
    const uint64_t wash_limit=40000000000ULL/step;
    for(uint64_t i=0;i<wash_limit&&surface::stain_count(state);++i)CHECK(smoke_tick(c,step));
    CHECK(!surface::stain_count(state)&&surface::stain_clock(state).rain_ns&&frame("washed"));
    CHECK(visible_pixels(&washed_pixels)&&washed_pixels==0);
    const auto washed=client_stain_overlay_stats(c.stain_overlay);
    CHECK(washed.marks==0&&washed.draws==0&&washed.uploads>dry.uploads);
    printf("Actual stain rendering: committed saved mark wet=%u uL, dry retained=%u uL, natural rain removes mark; actual changed pixels wet=%u dry=%u washed=%u, first restored corpse poses=%u; idle uploads/cell/due reads unchanged; three actual terrain frames PASS\n",
           rows[0].wet_ul,current.volume_ul,wet_pixels,dry_pixels,washed_pixels,corpses);
#undef CHECK
    return true;
}
}
