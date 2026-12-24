#include "client/input/input.hpp"
#include "client/input/commands.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/select_input.hpp"
#include "client/app/world_runtime.hpp"
#include "simulation/economy/logistics.hpp"

namespace veingine::examples::veinbash::client {
// The displayed stock uses a shared deterministic slot arrangement. Exact
// inventory quantities come from the ledger on both rendering and clicks.
constexpr float item_size=36,item_gap=5;
uint32_t stock_columns(const HudLayout &layout){return uint32_t(fmaxf(1,floorf((layout.inventory.width+item_gap)/(item_size+item_gap))));}
uint32_t stock_capacity(const HudLayout &layout){return stock_columns(layout)*uint32_t(fmaxf(1,floorf((layout.inventory.height+item_gap)/(item_size+item_gap))));}
ui::UiRect stock_slot(const HudLayout &layout,uint32_t index){
    const uint32_t cols=stock_columns(layout);
    return {layout.inventory.x+float(index%cols)*(item_size+item_gap),layout.inventory.y+float(index/cols)*(item_size+item_gap),item_size,item_size};
}
ecs::EcsEntity displayed_stock(Client &c){
    const auto target=c.selection.count?c.selection.entries[0]:c.selected_building;
    const auto owner=c.match->players[c.local_player].entity;
    return target.generation&&world_owner(c.match->world,target)==owner&&!world_corpse(c.match->world,target)&&
        world_inventory_capacity(c.match->world,target)&&inventory_has_container(logistics_inventory(c.match->logistics),target)?target:ecs::EcsEntity{};
}
bool read_stock(Client &c,ecs::EcsEntity entity,InventoryTotals *out){
    c.hud_stock_entity={};c.hud_stock_offset=c.hud_stock_count=0;
    return entity.generation&&inventory_read_stacks(logistics_inventory(c.match->logistics),
        c.match->players[c.local_player].entity,entity,c.hud_stock_rows,c.content->resource_count,out);
}
bool present_stock_page(Client &c,const HudLayout &layout,ecs::EcsEntity container,StockPage *out){
    if(!out)return false;
    StockPage page{};if(!read_stock(c,container,&page.totals)){c.inventory_offset=0;return false;}
    page.capacity=stock_capacity(layout);
    const uint32_t max=page.totals.stacks>page.capacity?page.totals.stacks-page.capacity:0;
    page.offset=c.inventory_offset=c.inventory_offset<max?c.inventory_offset:max;
    const uint32_t remaining=page.totals.stacks-page.offset;
    page.count=remaining<page.capacity?remaining:page.capacity;
    c.hud_stock_entity=container;c.hud_stock_offset=page.offset;c.hud_stock_count=page.count;
    *out=page;return true;
}
bool group_bar_visible(const Client &c){
    if(needs_headquarters(c))return false;
    for(uint32_t i=0;i<c.selection.group_count;++i)if(c.selection.group_sizes[i])return true;
    return false;
}
uint32_t roster_offset(Client &c,const HudLayout &layout){
    const uint32_t cap=hud_roster_capacity(layout),max=c.selection.count>cap?c.selection.count-cap:0;
    return c.selection_offset=c.selection_offset<max?c.selection_offset:max;
}
bool roster_click(Client &c,const HudLayout &layout,float x,float y){
    if(c.selection.count<2||!hud_contains(layout.roster,x,y))return false;
    const uint32_t offset=roster_offset(c,layout);
    for(uint32_t i=0;i<hud_roster_capacity(layout)&&offset+i<c.selection.count;++i){
        if(!hud_contains(hud_roster_cell(layout,i),x,y))continue;
        const auto e=c.selection.entries[offset+i];
        if(SDL_GetModState()&SDL_KMOD_SHIFT)selection_remove(c.selection,e);
        else {selection_promote(c.selection,e);c.inventory_offset=0;}
        return true;
    }
    return true;
}
bool inventory_scroll(Client &c,float x,float y,float delta){
    const auto layout=hud_layout(float(c.w),float(c.h),*c.config);
    if(hud_contains(layout.top_resources,x,y)){
        const auto page=hud_resource_page(layout,c.assets.top_resource_count,c.resource_offset);
        c.resource_offset=delta?hud_resource_page_step(page,delta<0):page.offset;return true;
    }
    if(c.hud_input.valid&&c.hud_input.mode==c.choice_mode&&hud_contains(c.hud_input.popup,x,y)){
        const uint32_t total=choice_total(c),max=total>choice_rows?total-choice_rows:0;
        c.choice_offset=uint32_t(fmin(double(max),fmax(0.,double(c.choice_offset)+(delta<0?1.:-1.))));return true;
    }
    if(c.hud_input.valid){
        const auto &page=c.hud_input.materials;
        if(hud_contains(page.cells,x,y)||hud_contains(page.previous,x,y)||hud_contains(page.next,x,y)){
            c.material_offset=delta?hud_resource_page_step(page,delta<0):page.offset;return true;
        }
    }
    if(c.selection.count>1&&hud_contains(layout.roster,x,y)){
        const uint32_t cap=hud_roster_capacity(layout),max=c.selection.count>cap?c.selection.count-cap:0;
        const uint32_t offset=roster_offset(c,layout),cols=hud_roster_columns(layout);
        c.selection_offset=uint32_t(fmin(double(max),fmax(0.,double(offset)+(delta<0?double(cols):-double(cols)))));
        return true;
    }
    if(!hud_contains(layout.inventory_frame,x,y))return false;
    const auto e=displayed_stock(c);
    // Scrolling only schedules the next presentation; preserve the currently
    // visible resource identities until the next successful draw.
    InventoryTotals totals{};if(!e.generation||!inventory_totals(logistics_inventory(c.match->logistics),e,&totals))return true;
    const uint32_t cap=stock_capacity(layout),max=totals.stacks>cap?totals.stacks-cap:0;
    const uint32_t offset=c.inventory_offset<max?c.inventory_offset:max;
    const int64_t next=int64_t(offset)+(delta<0?int64_t(stock_columns(layout)):-int64_t(stock_columns(layout)));
    c.inventory_offset=uint32_t(fmin(double(max),fmax(0.,double(next))));
    return true;
}
bool stock_click(Client &c,float x,float y,bool right){
    const auto container=displayed_stock(c);
    if(!container.generation||needs_headquarters(c)||c.build_definition!=UINT32_MAX)return false;
    const auto layout=hud_layout(float(c.w),float(c.h),*c.config);
    if(container!=c.hud_stock_entity)return false;
    auto *stock=logistics_inventory(c.match->logistics);
    for(uint32_t slot=0;slot<c.hud_stock_count;++slot){
        const auto box=stock_slot(layout,slot);
        if(!hud_contains(box,x,y))continue;
        const uint32_t r=c.hud_stock_rows[c.hud_stock_offset+slot].resource;uint64_t count{};
        // A tick can remove/reorder stacks between presentation and click.
        // Resolve only the originally displayed resource; never redirect the
        // click to another stack now occupying the same ordinal.
        if(!inventory_quantity(stock,container,r,&count)||!count){status(c,"Displayed stock changed. Select an available item.");return true;}
        if(right){
            if(!selectable(&c,container))return false;
            const auto owner=c.match->players[c.local_player].entity;
            if(!match_can_change_equipment(*c.match,owner,container)){status(c,"Stop orders before changing equipment.");return true;}
            const InventoryEquipmentSlot *slots{};uint32_t n{};
            if(inventory_equipment_layout(stock,container,&slots,&n))for(uint32_t j=0;j<n;++j){
                uint32_t equipped{};
                if(inventory_slot_resource(stock,container,j,&equipped)&&equipped==r){
                    const auto result=match_unequip_slot(c.match,owner,container,j);
                    snprintf(c.status,sizeof(c.status),"%s: %s (%u). Item stays in inventory.",slots[j].id,
                             result==INVENTORY_OK?"unequipped":"rejected",unsigned(result));return true;
                }
            }
            return false;
        }
        if(owned_building(c,container)){c.haul_source=container;c.haul_resource=r;}
        if(equipment_resource(c,r))c.equipment_choice=r;
        snprintf(c.status,sizeof(c.status),"%s: %llu units, %.1f kg. Selected resource.",prefab_name(*c.content->resources[r]),
            (unsigned long long)count,double(count)*prefab_unit_mass(*c.content->resources[r]));
        return true;
    }
    return false;
}
bool view_input(Client &c, float x, float y, bool right) {
    if (!c.view_valid)
        return false;
    // Never recompute packed command IDs at an input event; the world may
    // have changed since the frame containing that button was presented.
    auto base=hud_layout(float(c.w),float(c.h),*c.config);
    base.map=hud_map_fit(base.map,c.content->map_width,c.content->map_depth);
    const auto &layout=c.hud_input.valid?c.hud_input.layout:base;
    if(!right&&hud_presented_action(c.hud_input,x,y)==HUD_BUILD)return open_choices(c,HUD_BUILD);
    if(!right&&hud_contains(layout.top_resources,x,y)){
        const auto page=hud_resource_page(layout,c.assets.top_resource_count,c.resource_offset);
        if(hud_contains(page.previous,x,y)){c.resource_offset=hud_resource_page_step(page,false);return true;}
        if(hud_contains(page.next,x,y)){c.resource_offset=hud_resource_page_step(page,true);return true;}
    }
    if(!right&&choice_click(c,x,y))return true;
    if(right&&c.choice_mode!=HUD_ACTION_COUNT){c.choice_mode=HUD_ACTION_COUNT;return true;}
    const auto group=hud_group_hit(layout,x,y);
    if(!right&&group_bar_visible(c)&&group!=UINT32_MAX&&c.selection.group_sizes[group])
        return group_command(c,group,(SDL_GetModState()&SDL_KMOD_CTRL)!=0,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);
    const auto map = layout.map;
    if (hud_contains(map,x,y)) {
        float gx{},gz{};minimap_world(c,map,x,y,&gx,&gz);
        if(right&&!needs_headquarters(c)&&c.selection.count){c.command_mode=HUD_ACTION_COUNT;return issue_world_order(c,gx,gz,{},UINT32_MAX,true,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);}
        if(!right){pan_to(c,gx,gz);return true;}
        return false;
    }
    if(y>=c.h-c.config->hud_height){
        if(!right){const auto act=hud_presented_action(c.hud_input,x,y);
            if(action_has_choices(act))return open_choices(c,act);
            if(act!=HUD_ACTION_COUNT)return invoke_action(c,act);
            if(c.hud_input.valid){const auto &page=c.hud_input.materials;
                if(hud_contains(page.previous,x,y)){c.material_offset=hud_resource_page_step(page,false);return true;}
                if(hud_contains(page.next,x,y)){c.material_offset=hud_resource_page_step(page,true);return true;}}
            if(roster_click(c,layout,x,y)||stock_click(c,x,y,false))return true;}
        else if(stock_click(c,x,y,true))return true;
        return false;
    }
    if(y<c.config->header_height)return false;
    if(!right&&c.command_mode!=HUD_ACTION_COUNT){
        const auto mode=action_target_mode(c.command_mode);
        const bool ok=issue_move(c,x,y,mode,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);if(ok)c.command_mode=HUD_ACTION_COUNT;return ok;
    }
    if (right){
        if(c.build_definition!=UINT32_MAX||c.command_mode!=HUD_ACTION_COUNT){
            c.build_definition=UINT32_MAX;c.command_mode=HUD_ACTION_COUNT;status(c,"Target mode cancelled.");return true;
        }
        c.command_mode=HUD_ACTION_COUNT;
        if(needs_headquarters(c)){status(c,"Found your headquarters first: use the suggested site or left click a clear footprint.");return false;}
        return issue_move(c,x,y,OrderMode::context,(SDL_GetModState()&SDL_KMOD_SHIFT)!=0);
    }
    if (needs_headquarters(c)||c.build_definition!=UINT32_MAX) {
        float gx{},gz{};if(!ground(c,x,y,&gx,&gz))return false;
        const auto player=c.local_player,definition=needs_headquarters(c)?c.match->players[player].start->building:c.build_definition;
        const auto choice=snap_placement(c,definition,gx,gz,needs_headquarters(c));
        if(choice.status!=PLACEMENT_OK){status(c,placement_label(choice.status));return false;}
        return needs_headquarters(c)?place(c,player,choice.x,choice.z):place_site(c,definition,choice.x,choice.z);
    }
    return false;
}
// Smoke only: verify the actual ECS rig sample and audio dispatch in the
// same fixed tick. Independent check reads authored phases, not the pose helper.
void input_event(Client &c,const SDL_Event &event){
    if(event.type==SDL_EVENT_WINDOW_MOUSE_LEAVE){c.mx=c.my=-1;SDL_ShowCursor();}
    else if(event.type==SDL_EVENT_WINDOW_MOUSE_ENTER){SDL_GetMouseState(&c.mx,&c.my);SDL_HideCursor();}
    else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_RESIZED ||
        event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        c.dragging = false;c.minimap_drag=false;
        c.view_valid = false;c.hud_input.valid=false;
    } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
        c.mx = event.motion.x;
        c.my = event.motion.y;
        if(c.minimap_drag){float gx{},gz{};minimap_world(c,minimap(c),c.mx,c.my,&gx,&gz);pan_to(c,gx,gz);}
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        float delta = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        if(!inventory_scroll(c,c.mx,c.my,delta)){
            const bool field=c.my>=c.config->header_height&&c.my<c.h-c.config->hud_height;
            float ax{},az{},bx{},bz{};const bool anchor=field&&ground(c,c.mx,c.my,&ax,&az);
            c.height=clamp(c.height*expf(-c.config->zoom_step*delta),c.config->min_height,c.config->max_height);
            if(c.view_valid)c.view_valid=camera_view(c);
            if(anchor&&ground(c,c.mx,c.my,&bx,&bz))pan_to(c,c.cx+ax-bx,c.cz+az-bz);
        }
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        c.mx = event.button.x;
        c.my = event.button.y;
        if (event.button.button == SDL_BUTTON_LEFT) {
            if(hud_contains(minimap(c),c.mx,c.my)){c.minimap_drag=true;view_input(c,c.mx,c.my,false);}
            else if(group_bar_visible(c)&&[&](){const auto g=hud_group_hit(hud_layout(float(c.w),float(c.h),*c.config),c.mx,c.my);return g!=UINT32_MAX&&c.selection.group_sizes[g];}())view_input(c,c.mx,c.my,false);
            else if(c.hud_input.valid&&hud_contains(c.hud_input.popup,c.mx,c.my))view_input(c,c.mx,c.my,false);
            else if (needs_headquarters(c) || c.build_definition!=UINT32_MAX || c.command_mode!=HUD_ACTION_COUNT || c.my<c.config->header_height || c.my>=c.h-c.config->hud_height || hud_contains(minimap(c),c.mx,c.my))
                view_input(c, c.mx, c.my, false);
            else if (c.view_valid && c.my >= c.config->header_height &&
                     c.my < c.h - c.config->hud_height) {
                c.dragging = true;
                c.press_x = c.mx;
                c.press_y = c.my;
            }
        } else if (event.button.button == SDL_BUTTON_RIGHT)
            view_input(c, c.mx, c.my, true);
    } else if(event.type==SDL_EVENT_MOUSE_BUTTON_UP&&event.button.button==SDL_BUTTON_LEFT&&c.minimap_drag){
        c.minimap_drag=false;
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT &&
               c.dragging) {
        c.dragging = false;
        bool add = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        if (hypotf(event.button.x - c.press_x, event.button.y - c.press_y) > c.config->drag_threshold)
            select_box(c, event.button.x, event.button.y, add);
        else if(event.button.y>=c.config->header_height&&event.button.y<c.h-c.config->hud_height){
            double actor_depth=INFINITY,building_depth=INFINITY,deposit_depth=INFINITY;
            const auto unit=pick(c,event.button.x,event.button.y,&actor_depth);
            const auto b=pick_building(c,event.button.x,event.button.y,&building_depth);
            const auto source=pick_deposit(c,event.button.x,event.button.y,&deposit_depth);
            // Real ray hits take precedence over a unit merely within the
            // selection tolerance. Preserve nearest visible surface order.
            if(!add&&source!=UINT32_MAX&&deposit_depth<actor_depth&&deposit_depth<=building_depth)choose_deposit(c,source);
            else if(!add&&b.generation&&building_depth<actor_depth)choose_building(c,b);
            else if(unit.generation&&(event.button.clicks>=2||(SDL_GetModState()&SDL_KMOD_CTRL)))select_type(c,unit,add);
            else if(add&&contains(c,unit))selection_remove(c.selection,unit);
            else select_one(c,unit,add);
        }
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        auto key = event.key.scancode;
        if(key==c.snap_toggle_key&&(needs_headquarters(c)||c.build_definition!=UINT32_MAX)){
            c.snap_enabled=!c.snap_enabled;
            status(c,c.snap_enabled?"Grid placement enabled.":"Free placement enabled; obstacles and foundation checks still apply.");
        }else if(key==SDL_SCANCODE_ESCAPE){
            if(c.choice_mode!=HUD_ACTION_COUNT){c.choice_mode=HUD_ACTION_COUNT;}
            else if(c.build_definition!=UINT32_MAX||c.command_mode!=HUD_ACTION_COUNT){
                c.build_definition=UINT32_MAX;c.command_mode=HUD_ACTION_COUNT;status(c,"Target mode cancelled.");
            }else{selection_clear(c.selection);c.selected_building={};c.selected_deposit=UINT32_MAX;}
            c.dragging=false;c.minimap_drag=false;
        }else if(c.config->actions[HUD_FOCUS].keyboard&&key==c.action_keys[HUD_FOCUS]){
            focus_selection(c);
        }else{
            uint32_t group=UINT32_MAX;
            for(uint32_t i=0;i<c.config->group_count;++i)if(key==c.group_keys[i]){group=i;break;}
            if(group!=UINT32_MAX)group_command(c,group,(event.key.mod&SDL_KMOD_CTRL)!=0,(event.key.mod&SDL_KMOD_SHIFT)!=0);
            else {const auto act=key_action(c,key);if(act!=HUD_ACTION_COUNT)invoke_action(c,act);}
        }
    }
}
} // namespace veingine::examples::veinbash::client
