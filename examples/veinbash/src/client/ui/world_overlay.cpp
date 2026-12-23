#include "client/ui/ui_draw.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/commands.hpp"
#include "client/app/world_runtime.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/ui/draw.hpp"

namespace veingine::examples::veinbash::client {
void text(Client &c, float x, float y, const char *s, ui::UiColor ink, float scale) {
    ui::ui_text_scaled(c.hud, c.font.font, {x, y}, s, strlen(s), ink, scale);
}
void tile(Client &c, ui::UiRect r, ui::UiColor fill, ui::UiColor edge) {
    ui::ui_fill(c.hud, r, fill);
    ui::ui_border(c.hud, r, 1, edge);
}
void marker(Client &c, float x, float z, ui::UiColor ink) {
    r3::ScreenPoint3D p{};
    if (project_ground(c,x,z,&p,.06f)) {
        ui::ui_fill(c.hud, {p.x - 9, p.y - 1, 18, 2}, ink);
        ui::ui_fill(c.hud, {p.x - 1, p.y - 9, 2, 18}, ink);
    }
}
// A continuous world-ground projected ring (not detached screen-space dots).
// Project each sample independently over the real terrain/deck.
void selection_ring(Client &c,float x,float z,float radius,ui::UiColor tint,uint32_t samples){
    if(!(radius>0)||!samples)return;
    const float width=c.config->selection_ring_width;
    const ui::UiColor border{.015f,.025f,.015f,.85f};
    r3::ScreenPoint3D previous{};bool prior=false;
    for(uint32_t i=0;i<=samples;++i){
        const float angle=float(i% samples)*6.28318530718f/samples;
        r3::ScreenPoint3D point{};
        const bool ok=project_ground(c,x+cosf(angle)*radius,z+sinf(angle)*radius,&point,.08f);
        if(ok&&prior){
            const ui::UiPoint a{previous.x,previous.y},b{point.x,point.y};
            ui::ui_line(c.hud,a,b,width+2,border);
            ui::ui_line(c.hud,a,b,width,tint);
        }
        prior=ok;previous=point;
    }
}
// Preview only bounded nearby candidates. Each coloured cell means the
// complete chosen building can actually be placed at this cell centre,
// not that one isolated cell of its foundation happens to be empty.
void placement_grid(Client &c,uint32_t definition,float x,float z,bool initial,const ClientPalette &p){
    uint32_t center{};if(!map_world_to_cell(c.match->world.map,x,z,&center))return;
    const auto columns=map_columns(c.match->world.map),rows=map_rows(c.match->world.map);
    const float cell=map_cell_size(c.match->world.map),half=cell*.5f;
    const int64_t cx=center%columns,cz=center/columns;
    // At most 441 candidates/13230 UI vertices, even on a finer nav grid.
    // The limit concerns only the preview, never simulation placement.
    constexpr int64_t max_grid_ring=10;
    const int64_t ring=int64_t(fmin(double(max_grid_ring),ceil(double(c.config->placement_grid_radius)/cell)));
    const float radius=c.config->placement_grid_radius;
    for(int64_t dz=-ring;dz<=ring;++dz)for(int64_t dx=-ring;dx<=ring;++dx){
        const auto ix=cx+dx,iz=cz+dz;
        if(ix<0||iz<0||ix>=columns||iz>=rows)continue;
        float px{},pz{};
        if(!map_cell_center(c.match->world.map,uint32_t(ix)+uint32_t(iz)*columns,&px,&pz)||hypotf(px-x,pz-z)>radius||
           !surveyed(c,px,pz))continue;
        const auto state=placement_preview(c,definition,px,pz,initial);
        const auto tint=state==PLACEMENT_OK?color(p.ui_valid):color(p.ui_warning);
        const float xs[]{px-half,px+half,px+half,px-half},zs[]{pz-half,pz-half,pz+half,pz+half};
        ui::UiPoint points[4]{};bool ok=true;
        for(unsigned j=0;j<4;++j){
            r3::ScreenPoint3D at{};
            if(!project_ground(c,xs[j],zs[j],&at,.075f)){ok=false;break;}
            points[j]={at.x,at.y};
        }
        if(!ok)continue;
        auto fill=tint;fill.a=state==PLACEMENT_OK?.24f:.09f;auto edge=tint;edge.a=state==PLACEMENT_OK?.82f:.36f;
        ui::ui_quad(c.hud,points,fill);
        for(unsigned j=0;j<4;++j)ui::ui_line(c.hud,points[j],points[(j+1)%4],1.2f,edge);
    }
}
void world_overlay(Client &c){
    const auto &p=c.config->colors;
    const auto panel=color(p.ui_panel,.98f),accent=color(p.ui_accent),
        friendly=color(c.config->player_colors[c.local_player].tint),enemy=color(p.ui_warning);
    auto *stock=logistics_inventory(c.match->logistics);
    if(c.selected_deposit!=UINT32_MAX&&!deposit_available(c,c.selected_deposit))c.selected_deposit=UINT32_MAX;
    // Inspect only the actual object under the cursor. Dense harvestable forests
    // must not turn into a wall of floating resource labels.
    const uint32_t hovered_deposit=c.my>=c.config->header_height&&c.my<c.h-c.config->hud_height?
        pick_deposit(c,c.mx,c.my):UINT32_MAX;
    c.cursor_role=CURSOR_DEFAULT;
    if(c.my>=c.config->header_height&&c.my<c.h-c.config->hud_height){
        if(c.command_mode==HUD_HAUL)c.cursor_role=CURSOR_HAUL;
        else if(c.command_mode==HUD_MOVE||c.selection.count)c.cursor_role=CURSOR_MOVE;
        else if(hovered_deposit!=UINT32_MAX)c.cursor_role=CURSOR_INSPECT;
        if(c.selection.count&&hovered_deposit!=UINT32_MAX&&(c.command_mode==HUD_ACTION_COUNT||c.command_mode==HUD_GATHER)){
            const auto &d=c.match->economy.deposits[hovered_deposit];
            bool equipped=false;
            for(uint32_t i=0;i<c.selection.count;++i){
                if(eligible_order(c,c.selection.entries[i],ORDER_GATHER,d.required_tool)){equipped=true;break;}
            }
            c.cursor_role=equipped?CURSOR_GATHER:CURSOR_INVALID;
            if(equipped&&d.required_tool<c.content->resource_count){
                const auto &art=c.config->cursor_art;
                for(uint32_t i=0;i<art.tool_count;++i)
                    if(!strcmp(art.tools[i].key,c.content->resources[d.required_tool]->id))c.cursor_role=CursorRole(art.tools[i].tile);
            }
        }
        double enemy_depth=INFINITY,building_depth=INFINITY,source_depth=INFINITY;
        const auto target=pick_building(c,c.mx,c.my,&building_depth);BuildingView b_data{};const auto *b=owned_building(c,target,&b_data);
        const auto hostile=pick(c,c.mx,c.my,&enemy_depth,true);
        if(hovered_deposit!=UINT32_MAX)pick_deposit(c,c.mx,c.my,&source_depth);
        if(b&&c.selection.count&&c.command_mode==HUD_ACTION_COUNT)c.cursor_role=b->finished?CURSOR_MOVE:CURSOR_CONSTRUCT;
        if(c.command_mode==HUD_GATHER&&hovered_deposit==UINT32_MAX)c.cursor_role=CURSOR_INVALID;
        if(c.command_mode==HUD_CONSTRUCT)c.cursor_role=b&&!b->finished?CURSOR_CONSTRUCT:CURSOR_INVALID;
        if(c.command_mode==HUD_ATTACK)c.cursor_role=hostile.generation&&action_enabled(c,HUD_ATTACK)?CURSOR_ATTACK:CURSOR_INVALID;
        else if(c.command_mode==HUD_ACTION_COUNT&&c.selection.count&&hostile.generation&&enemy_depth<building_depth&&enemy_depth<source_depth)
            c.cursor_role=action_enabled(c,HUD_ATTACK)?CURSOR_ATTACK:CURSOR_INVALID;
    }
    if(hovered_deposit!=UINT32_MAX){
        const auto &d=c.match->economy.deposits[hovered_deposit];uint64_t left{};
        if(inventory_deposit_remaining(stock,logistics_deposit_entity(c.match->logistics,hovered_deposit),&left)){
            char label[144]{};
            snprintf(label,sizeof(label),"%s: %llu",prefab_name(*c.content->resources[d.resource]),(unsigned long long)left);
            text(c,fminf(c.mx+12,float(c.w)-180),fmaxf(c.my-24,c.config->header_height),label,accent,.8f);
        }
    }
    // Selection indicators are derived from actual actor ECS positions/HP and
    // mesh height, not from separately simulated proxies.
    constexpr uint32_t ring_samples=32;
    constexpr uint32_t ring_budget=hud_vertex_budget/3/(12*(ring_samples+8));
    uint32_t rings=0;
    for (uint32_t i = 0; i < c.selection.count&&rings<ring_budget; ++i) {
        auto e = c.selection.entries[i];
        ActorView a_data{};const auto *a=actor(c,e,&a_data);
        const auto *t = local(c, e);
        if (!a || !t)continue;
        r3::ScreenPoint3D center{};
        if(!project(c,actor_center(c,*a,*t),&center)||
           !hud_world_marker_visible(center.x,center.y,float(c.w),float(c.h),c.config->header_height,c.config->hud_height,48.f))continue;
        ++rings;
        r3::ScreenPoint3D pt{};
        auto v = t->translation;
        const auto *bounds=actor_bounds(c,*a);
        v.y += bounds?bounds->max[1]+.12f:1;
        const float max_hp=prefab_hp(*c.content->actors[a->definition]);
        if (max_hp>0&&project(c,v,&pt)&&pt.y>c.config->header_height&&pt.y<c.h-c.config->hud_height) {
            tile(c, {pt.x - 20, pt.y, 40, 5}, panel, accent);
            ui::ui_fill(
                c.hud,
                {pt.x - 19, pt.y + 1, 38 * clamp(world_health(c.match->world,e)/max_hp,0,1), 3},
                friendly);
        }
        // Warcraft-style continuous green ring at foot level.
        const float radius=actor_collision_radius(c.match->world,c.selection.entries[i])+c.config->selection_ring_padding;
        selection_ring(c,t->translation.x,t->translation.z,radius,color(p.ui_valid),ring_samples);
    }
    if(c.selected_deposit<c.match->economy.deposit_count){
        LogisticsAccess d{};const auto entity=logistics_deposit_entity(c.match->logistics,c.selected_deposit);
        float radius=c.config->selection_ring_padding;
        if(const auto *o=static_cast<const Footprint *>(ecs::ecs_get_const(c.match->world.ecs,entity,c.match->world.footprint)))
            radius+=fmaxf(o->width,o->depth)*.5f;
        if(radius<=c.config->selection_ring_padding&&c.deposit_bounds_valid[c.selected_deposit]){
            const auto &bounds=c.deposit_bounds[c.selected_deposit];
            radius=fmaxf(bounds.max[0]-bounds.min[0],bounds.max[2]-bounds.min[2])*.5f+c.config->selection_ring_padding;
        }
        if(logistics_deposit_access(c.match->logistics,c.selected_deposit,&d))selection_ring(c,d.x,d.z,radius,accent,ring_samples);
    }
    if(c.target_valid){
        const float u=clamp(c.target_age/c.config->order_marker_seconds,0,1);
        const float radius=map_cell_size(c.match->world.map)*(.25f+.45f*u);
        constexpr uint32_t segments=24;
        const auto tint=color(c.target_hostile?p.ui_warning:p.ui_valid,1-u);
        for(uint32_t i=0;i<segments;++i){
            const float angle=float(i)*6.28318530718f/segments;r3::ScreenPoint3D point{};
            if(project_ground(c,c.target_x+cosf(angle)*radius,c.target_z+sinf(angle)*radius,&point,.07f))
                ui::ui_fill(c.hud,{point.x-1.6f,point.y-1.6f,3.2f,3.2f},tint);
        }
    }
    if(needs_headquarters(c)||c.build_definition!=UINT32_MAX){
        const auto *start=c.match->players[c.local_player].start;
        const uint32_t definition=needs_headquarters(c)?start->building:c.build_definition;
        const auto &def=*c.content->buildings[definition];
        auto outline=[&](float x,float z,ui::UiColor tint){
            const float dx=prefab_width(def)*.5f,dz=prefab_depth(def)*.5f;
            const float xs[]{x-dx,x+dx,x+dx,x-dx},zs[]{z-dz,z-dz,z+dz,z+dz};
            r3::ScreenPoint3D points[4]{};bool all=true;
            for(unsigned i=0;i<4;++i){all&=project_ground(c,xs[i],zs[i],points+i,.08f);marker(c,xs[i],zs[i],tint);}
            if(all){
                ui::UiPoint quad[4]{};
                for(unsigned i=0;i<4;++i)quad[i]={points[i].x,points[i].y};
                auto fill=tint;fill.a=.20f;
                ui::ui_quad(c.hud,quad,fill);
                for(unsigned i=0;i<4;++i)ui::ui_line(c.hud,quad[i],quad[(i+1)%4],3,tint);
            }
        };
        if(needs_headquarters(c)){
            const auto checked=placement_preview(c,definition,start->x,start->z,true);
            const auto tint=checked==PLACEMENT_OK?color(p.ui_valid):enemy;
            outline(start->x,start->z,tint);
            r3::ScreenPoint3D pt{};
            if(project_ground(c,start->x,start->z,&pt)){
                char label[144];snprintf(label,sizeof(label),"SUGGESTED HQ [%s]",c.config->actions[HUD_FOUND].hint);
                const ui::UiRect suggested{pt.x-8,pt.y-30,ui::ui_measure_text(c.font.font,label,strlen(label)).x*.71f+16,25};
                const ui::UiRect cursor_label{clamp(c.mx+12,0,float(c.w)-280),
                    clamp(c.my-30,float(c.config->header_height),float(c.h-c.config->hud_height)-27),272,25};
                const bool cursor_in_field=c.my>c.config->header_height&&c.my<c.h-c.config->hud_height;
                const bool overlaps=cursor_in_field&&suggested.x<cursor_label.x+cursor_label.width&&
                    cursor_label.x<suggested.x+suggested.width&&suggested.y<cursor_label.y+cursor_label.height&&
                    cursor_label.y<suggested.y+suggested.height;
                // When aiming at the suggested site its real cursor status
                // takes priority; two overlapping labels are unreadable.
                if(!overlaps){tile(c,suggested,panel,tint);text(c,pt.x,pt.y-27,label,tint,.71f);}
            }
        }
        float x{},z{};
        if(c.my>c.config->header_height&&c.my<c.h-c.config->hud_height&&ground(c,c.mx,c.my,&x,&z)){
            // The grid and nearest legal candidate share one read-only actual
            // actor footprint snapshot. The click's eventual commit checks live.
            struct Preview {Client *c;const ClientPalette *palette;uint32_t definition;float x,z;bool initial;PlacementChoice choice;};
            Preview preview{&c,&p,definition,x,z,needs_headquarters(c),{x,z,PLACEMENT_INVALID}};
            world_placement_batch(&c.match->world,[](void *opaque){auto &v=*static_cast<Preview *>(opaque);auto &c=*v.c;
                ui::ui_push_clip(c.hud,{0,float(c.config->header_height),float(c.w),float(c.h-c.config->header_height-c.config->hud_height)});
                placement_grid(c,v.definition,v.x,v.z,v.initial,*v.palette);
                ui::ui_pop_clip(c.hud);
                v.choice=snap_placement(c,v.definition,v.x,v.z,v.initial);
            },&preview);
            const auto picked=preview.choice;
            const auto checked=picked.status;
            c.cursor_role=checked==PLACEMENT_OK?CURSOR_CONSTRUCT:CURSOR_INVALID;
            const auto tint=checked==PLACEMENT_OK?color(p.ui_valid):enemy;
            outline(picked.x,picked.z,tint);
            const float label_x=clamp(c.mx+12,0,float(c.w)-280);
            const float label_y=clamp(c.my-30,float(c.config->header_height),float(c.h-c.config->hud_height)-27);
            tile(c,{label_x,label_y,272,25},panel,tint);
            char label[144]{};
            const float distance=hypotf(picked.x-x,picked.z-z);
            if(checked==PLACEMENT_OK&&c.snap_enabled&&distance>.1f)snprintf(label,sizeof(label),"GRID: AVAILABLE %.1fm [%s]",distance,c.config->snap_toggle_input);
            else if(checked==PLACEMENT_OK)snprintf(label,sizeof(label),"%s: AVAILABLE [%s]",c.snap_enabled?"GRID":"FREE",c.config->snap_toggle_input);
            else snprintf(label,sizeof(label),"%s",placement_label(checked));
            text(c,label_x+6,label_y+2,label,tint,.74f);
        }
    }
    if (c.dragging) {
        ui::UiRect box{fminf(c.press_x, c.mx), fminf(c.press_y, c.my), fabsf(c.mx - c.press_x),
                       fabsf(c.my - c.press_y)};
        if (box.width > 1 && box.height > 1)
            tile(c, box, color(p.ui_accent, .12f), accent);
    }
}
} // namespace veingine::examples::veinbash::client
