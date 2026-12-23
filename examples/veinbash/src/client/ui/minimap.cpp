#include "client/ui/ui_draw.hpp"
#include "client/ui/minimap_data.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/scene/visibility.hpp"
#include "veingine/graphics/device.hpp"
#include <string.h>

namespace veingine::examples::veinbash::client {
ui::UiColor owner_color(const Client &c, ecs::EcsEntity owner) {
    if (owner.index < c.match->world.max_entities && c.match->owner_index[owner.index]) {
        const uint32_t i = c.match->owner_index[owner.index] - 1;
        if (i < c.match_config->player_count && (owner == c.match->players[i].entity))
            return color(c.config->player_colors[i].tint);
    }
    return color(c.config->colors.ui_muted);
}
namespace {
bool center_rect(const Client &c,float x,float z,TerrainCellRect *rect){
    uint32_t cell{};if(!map_world_to_cell(c.match->world.map,x,z,&cell))return false;
    const uint32_t columns=c.content->terrain.columns,col=cell%columns,row=cell/columns;
    *rect={col,row,col+1,row+1};return true;
}
bool observe_stamp(Client &c,TerrainCellRect rect,const float rgb[3],uint8_t priority,bool fog){
    return minimap_markers_add(&c.minimap_cache,{rect,{rgb[0],rgb[1],rgb[2]},priority,fog});
}
}
bool minimap_observe_deposit(Client &c,ecs::EcsEntity entity,const LogisticsAccess &access,FogCell visibility,bool observed){
    // Never derive visible stock from hidden actual quantities. The existing
    // observed deposit memory determines the marker for explored terrain.
    TerrainCellRect point{};
    if(!observed||visibility==FOG_UNKNOWN||!center_rect(c,access.x,access.z,&point))return true;
    const auto &palette=c.config->colors;
    if(const auto *placed=world_placed_footprint(c.match->world,entity))
        return observe_stamp(c,placed->cells,palette.map_obstacle,112,true)&&observe_stamp(c,point,palette.ui_accent,160,true);
    return observe_stamp(c,point,palette.ui_accent,100,true);
}
bool minimap_observe_entity(Client &c,ecs::EcsEntity e,ecs::EcsEntity side,const scene::Transform &t,bool building,float width,float depth){
    if(!world_alive(c.match->world,e)||!view_visible(c,e))return true;
    TerrainCellRect rect{};
    if(building){if(!terrain_footprint_cells(c.content->terrain,t.translation.x,t.translation.z,width,depth,&rect))return true;}
    else if(!center_rect(c,t.translation.x,t.translation.z,&rect))return true;
    const bool friendly=side==c.match->players[c.local_player].entity;
    // Identical owned/structure priority and original last-wins ties.
    const uint8_t priority=uint8_t(176+unsigned(friendly)*40+unsigned(building)*39);
    const auto color=owner_color(c,side);const float rgb[]{color.r,color.g,color.b};
    return observe_stamp(c,rect,rgb,priority,!friendly);
}
bool update_minimap_marks(Client &c){
    if(!c.minimap_cache.dirty)return true;
    const auto &terrain=c.content->terrain;
    const size_t bytes=size_t(map_cell_count(c.match->world.map))*4;
    const auto *fog=fog_cells(c.match->fog,c.local_player);
    if(!minimap_markers_compose(&c.minimap_cache,terrain,c.map_marks,bytes,fog))return false;
    if(memcmp(c.map_marks,c.map_marks_previous,bytes)){
        if(!gfx::texture_update(c.minimap_marks,c.map_marks,bytes,&c.error))return false;
        auto *previous=c.map_marks_previous;c.map_marks_previous=c.map_marks;c.map_marks=previous;
    }
    minimap_markers_accept(&c.minimap_cache);return true;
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
    // Actual projected view polygon, one clipped quad per edge instead of a
    // pixel-stamped line that could bleed into the map frame.
    if(ui::ui_push_clip(c.hud,map)){
        for(uint32_t i=0;i<4;++i)ui::ui_line(c.hud,points[i],points[(i+1)%4],1.3f,tint);
        ui::ui_pop_clip(c.hud);
    }
}
} // namespace veingine::examples::veinbash::client
