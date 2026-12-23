#include "client/ui/ui_draw.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/scene/visibility.hpp"
#include "veingine/graphics/device.hpp"
#include <string.h>

namespace veingine::examples::veinbash::client {
ui::UiColor owner_color(const Client &c, ecs::EcsEntity owner) {
    if (owner.index < c.world.max_entities && c.owner_index[owner.index]) {
        const uint32_t i = c.owner_index[owner.index] - 1;
        if (i < c.config->player_count && (owner == c.players[i].entity))
            return color(c.config->players[i].tint);
    }
    return color(c.config->colors.ui_muted);
}
bool update_minimap_marks(Client &c){
    const size_t bytes=size_t(map_cell_count(c.world.map))*4;
    memset(c.map_marks,0,bytes);
    const auto owner=c.players[c.config->local_player].entity;
    auto mark=[&](ecs::EcsEntity e,ecs::EcsEntity side,const scene::Transform &t,bool building){
        if(!scene::scene_visible(c.world.ecs,e,c.world.scene))return;
        uint32_t cell{};if(!map_world_to_cell(c.world.map,t.translation.x,t.translation.z,&cell))return;
        // A terrain cell displays at most one marker; owned/structure
        // markers take precedence. No unbounded UI quads for crowds.
        auto *pixel=c.map_marks+size_t(cell)*4;const bool friendly=(side == owner);
        const uint8_t priority=uint8_t(176+unsigned(friendly)*40+unsigned(building)*39);
        if(pixel[3]>priority)return;
        const auto color=owner_color(c,side);
        pixel[0]=uint8_t(lroundf(clamp(color.r,0,1)*255));pixel[1]=uint8_t(lroundf(clamp(color.g,0,1)*255));
        pixel[2]=uint8_t(lroundf(clamp(color.b,0,1)*255));pixel[3]=priority;
    };
    visit_actors(c,[&](ecs::EcsEntity e,const Actor &a,const scene::Transform &t){if(a.hp>0)mark(e,a.owner,t,false);});
    visit_buildings(c,[&](ecs::EcsEntity e,const Building &b,const scene::Transform &t){if(b.hp>0)mark(e,b.owner,t,true);});
    if(!memcmp(c.map_marks,c.map_marks_previous,bytes))return true;
    if(!gfx::texture_update(c.minimap_marks,c.map_marks,bytes,&c.error))return false;
    auto *previous=c.map_marks_previous;
    c.map_marks_previous=c.map_marks;
    c.map_marks=previous;
    return true;
}
void minimap_viewport(Client &c,ui::UiRect map,ui::UiColor tint){
    const float xs[]{0,float(c.w),float(c.w),0},ys[]{float(c.config->header_height),float(c.config->header_height),float(c.h-c.config->hud_height),float(c.h-c.config->hud_height)};
    ui::UiPoint points[4]{};
    for(uint32_t i=0;i<4;++i){
        float x{},z{};
        if(!ground(c,xs[i],ys[i],&x,&z)){
            r3::Ray3D ray{};if(!r3::camera3d_ray(&ray,c.view,xs[i],ys[i],float(c.w),float(c.h))||ray.direction.y>=0)return;
            const float distance=(c.view.target.y-ray.origin.y)/ray.direction.y;
            x=ray.origin.x+ray.direction.x*distance;z=ray.origin.z+ray.direction.z*distance;
        }
        points[i]={map.x+clamp(x/c.content->map_width+.5f,0,1)*map.width,
                   map.y+clamp(z/c.content->map_depth+.5f,0,1)*map.height};
    }
    for(uint32_t i=0;i<4;++i){
        const auto a=points[i],b=points[(i+1)%4];
        const float dx=b.x-a.x,dy=b.y-a.y;const uint32_t n=uint32_t(fmaxf(1,ceilf(hypotf(dx,dy))));
        for(uint32_t j=0;j<=n;++j){const float u=float(j)/n;ui::ui_fill(c.hud,{a.x+u*dx-0.5f,a.y+u*dy-0.5f,1,1},tint);}
    }
}
} // namespace veingine::examples::veinbash::client
