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
bool update_minimap_marks(Client &c){
    const auto &terrain=c.content->terrain;
    const size_t bytes=size_t(map_cell_count(c.match->world.map))*4;
    memset(c.map_marks,0,bytes);
    const auto owner=c.match->players[c.local_player].entity;
    const auto *fog=fog_cells(c.match->fog,c.local_player);
    const auto memory=c.config->fog_memory_darkness;
    const auto &palette=c.config->colors;
    bool ok=true;
    auto center=[&](float x,float z,TerrainCellRect *rect){
        uint32_t cell{};if(!map_world_to_cell(c.match->world.map,x,z,&cell))return false;
        const uint32_t col=cell%terrain.columns,row=cell/terrain.columns;
        *rect={col,row,col+1,row+1};return true;
    };
    auto stamp=[&](TerrainCellRect rect,const float rgb[3],uint8_t priority,const uint8_t *visibility){
        ok=minimap_stamp(terrain,c.map_marks,bytes,rect,rgb,priority,visibility,memory)&&ok;
    };
    // Observed resources: fog_present updates deposit_seen from actual stock
    // only while visible. Do not query hidden current amounts here; depleted
    // deposits disappear at the same time as their observed world silhouette.
    for(uint32_t i=0;i<c.match->economy.deposit_count;++i){
        if(!c.deposit_seen[i])continue;
        LogisticsAccess access{};TerrainCellRect point{};
        if(!logistics_deposit_access(c.match->logistics,i,&access)||!center(access.x,access.z,&point)||
           !fog||fog[point.z0*terrain.columns+point.x0]==FOG_UNKNOWN)continue;
        const auto e=logistics_deposit_entity(c.match->logistics,i);
        // Keep the last observed outline even if a hidden source depleted.
        // deposit_seen changes only in currently visible cells.
        if(const auto *placed=world_placed_footprint(c.match->world,e)){
            stamp(placed->cells,palette.map_obstacle,112,fog);
            stamp(point,palette.ui_accent,160,fog);continue;
        }
        // Passable fiber/plants are actual point resources, lower visual
        // priority so a meadow does not obscure roads/structures/units.
        stamp(point,palette.ui_accent,100,fog);
    }
    auto marker=[&](ecs::EcsEntity e,ecs::EcsEntity side,const scene::Transform &t,bool building,float width,float depth){
        if(!scene::scene_visible(c.match->world.ecs,e,c.match->world.scene))return;
        TerrainCellRect rect{};
        if(building){if(!terrain_footprint_cells(terrain,t.translation.x,t.translation.z,width,depth,&rect))return;}
        else if(!center(t.translation.x,t.translation.z,&rect))return;
        const bool friendly=side==owner;
        // Preserve original visible marker precedence: owned before foreign,
        // structure over actor when same ownership. Known own assets ignore fog.
        const uint8_t priority=uint8_t(176+unsigned(friendly)*40+unsigned(building)*39);
        const auto color=owner_color(c,side);const float rgb[]{color.r,color.g,color.b};
        stamp(rect,rgb,priority,friendly?nullptr:fog);
    };
    visit_buildings(c,[&](ecs::EcsEntity e,const BuildingView &b,const scene::Transform &t){
        if(!world_alive(c.match->world,e)||b.definition>=c.content->building_count)return;
        const auto &def=*c.content->buildings[b.definition];marker(e,b.owner,t,true,prefab_width(def),prefab_depth(def));
    });
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){if(world_alive(c.match->world,e))marker(e,a.owner,t,false,0,0);});
    if(!ok)return false;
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
    // Actual projected view polygon, one clipped quad per edge instead of a
    // pixel-stamped line that could bleed into the map frame.
    if(ui::ui_push_clip(c.hud,map)){
        for(uint32_t i=0;i<4;++i)ui::ui_line(c.hud,points[i],points[(i+1)%4],1.3f,tint);
        ui::ui_pop_clip(c.hud);
    }
}
} // namespace veingine::examples::veinbash::client
