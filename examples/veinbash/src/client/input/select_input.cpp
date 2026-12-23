#include "client/input/select_input.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/commands.hpp"
#include "simulation/economy/logistics.hpp"
#include "client/ui/hud.hpp"
#include "veingine/scene/visibility.hpp"

namespace veingine::examples::veinbash::client {
// Presentation reads the actual selected entity; no copy of the world's model.
ecs::EcsEntity portrait_subject(const Client &c){
    if(needs_headquarters(c)||c.build_definition!=UINT32_MAX)return {};
    if(c.selection.count)return c.selection.entries[0];
    if(c.selected_building.generation)return c.selected_building;
    return c.selected_deposit<c.match->economy.deposit_count?
        logistics_deposit_entity(c.match->logistics,c.selected_deposit):ecs::EcsEntity{};
}
void choose_building(Client &c,ecs::EcsEntity e){
    selection_clear(c.selection);c.selected_deposit=UINT32_MAX;c.selected_building=e;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
    if(!owned_building(c,e))return;
    c.delivery_target=c.haul_source=e;c.haul_resource=UINT32_MAX;c.recipe_choice=UINT32_MAX;
    cycle_resource(c);cycle_recipe(c);c.recruitment_choice=UINT32_MAX;
}
bool contains(const Client &c, ecs::EcsEntity e) {return selection_contains(c.selection,e);}
bool selectable(void *ctx,ecs::EcsEntity e){
    auto &c=*static_cast<Client *>(ctx);ActorView a_data{};const auto *a=actor(c,e,&a_data);
    return a&&world_alive(c.match->world,e)&&(a->owner == c.match->players[c.local_player].entity);
}
void select_one(Client &c, ecs::EcsEntity e, bool add) {
    c.selected_building={};c.selected_deposit=UINT32_MAX;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
    if (!add)selection_clear(c.selection);
    if(selectable(&c,e))selection_add(c.selection,e);
}
void select_box(Client &c, float x, float y, bool add) {
    c.selected_building={};c.selected_deposit=UINT32_MAX;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
    if (!add)selection_clear(c.selection);
    const float l = fminf(c.press_x, x), r = fmaxf(c.press_x, x), t = fmaxf(c.config->header_height,fminf(c.press_y, y)),
                b = fminf(c.h-c.config->hud_height,fmaxf(c.press_y, y));
    visit_actors(c, [&](ecs::EcsEntity e, const ActorView &a, const scene::Transform &tr) {
        if(a.definition>=c.assets.actor_count||!c.assets.actors[a.definition].generation)return;
        if ((a.owner != c.match->players[c.local_player].entity) || !world_alive(c.match->world,e))return;
        r3::ScreenPoint3D p{};
        if (project(c, actor_center(c, a, tr), &p) && p.x >= l && p.x <= r && p.y >= t && p.y <= b)
            selection_add(c.selection,e);
    });
}
void select_type(Client &c,ecs::EcsEntity clicked,bool add){
    ActorView selected_data{};const auto *selected=actor(c,clicked,&selected_data);if(!selected||!selectable(&c,clicked))return;
    const uint32_t definition=selected->definition;
    select_one(c,clicked,add);
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){
        if(a.definition!=definition||!world_alive(c.match->world,e)||(a.owner != c.match->players[c.local_player].entity))return;
        r3::ScreenPoint3D p{};
        if(project(c,actor_center(c,a,t),&p)&&p.x>=0&&p.x<c.w&&p.y>=c.config->header_height&&p.y<c.h-c.config->hud_height)
            selection_add(c.selection,e);
    });
    selection_promote(c.selection,clicked);
}
void choose_deposit(Client &c,uint32_t i){
    if(!deposit_available(c,i))return;
    c.selected_building={};selection_clear(c.selection);c.selected_deposit=i;
    c.inventory_offset=c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;
    const auto &d=c.match->economy.deposits[i];uint64_t left{};
    inventory_deposit_remaining(logistics_inventory(c.match->logistics),logistics_deposit_entity(c.match->logistics,i),&left);
    snprintf(c.status,sizeof(c.status),"%s: %llu units. Select workers, right-click this resource.",
             prefab_name(*c.content->resources[d.resource]),(unsigned long long)left);
}
ui::UiRect minimap(const Client &c) {
    return hud_map_fit(hud_layout(float(c.w),float(c.h),*c.config).map,c.content->map_width,c.content->map_depth);
}
void pan_to(Client &c, float x, float z) {
    const float w=c.content->map_width*.5f,d=c.content->map_depth*.5f;
    c.cx=clamp(x,-w,nextafterf(w,-INFINITY));
    c.cz=clamp(z,-d,nextafterf(d,-INFINITY));
    if(c.view_valid)c.view_valid=camera_view(c);
}
void focus_selection(Client &c){
    double x=0,z=0;uint32_t n=0;
    for(uint32_t i=0;i<c.selection.count;++i){
        const auto *t=local(c,c.selection.entries[i]);
        if(t){x+=t->translation.x;z+=t->translation.z;++n;}
    }
    if(n){pan_to(c,float(x/n),float(z/n));return;}
    if(const auto *t=local(c,c.selected_building))pan_to(c,t->translation.x,t->translation.z);
    else if(c.selected_deposit<c.match->economy.deposit_count){LogisticsAccess d{};if(logistics_deposit_access(c.match->logistics,c.selected_deposit,&d))pan_to(c,d.x,d.z);}
}
bool group_command(Client &c,uint32_t group,bool ctrl,bool shift){
    selection_prune(c.selection,selectable,&c);
    if(group>=c.selection.group_count)return false;
    if(ctrl){
        if(!selection_store(c.selection,group))return false;
        snprintf(c.status,sizeof(c.status),"Group %s: %u units assigned.",c.config->group_input[group],c.selection.count);
        c.last_group=UINT32_MAX;return true;
    }
    if(!selection_recall(c.selection,group,shift,selectable,&c)){status(c,"Empty control group.");return false;}
    c.selected_building={};c.selected_deposit=UINT32_MAX;c.inventory_offset=0;c.selection_offset=0;c.choice_mode=HUD_ACTION_COUNT;c.build_definition=UINT32_MAX;c.command_mode=HUD_ACTION_COUNT;
    const uint64_t now=SDL_GetTicksNS();
    if(c.last_group==group&&now-c.last_group_ns<=uint64_t(c.config->group_double_click_ms)*1000000)focus_selection(c);
    c.last_group=group;c.last_group_ns=now;
    snprintf(c.status,sizeof(c.status),"Group %s: %u selected.",c.config->group_input[group],c.selection.count);
    return true;
}
void minimap_world(Client &c,ui::UiRect map,float x,float y,float *gx,float *gz){
    const float w=c.content->map_width,d=c.content->map_depth;
    *gx=clamp((x-map.x)/map.width*w-w*.5f,-w*.5f,nextafterf(w*.5f,-INFINITY));
    *gz=clamp((y-map.y)/map.height*d-d*.5f,-d*.5f,nextafterf(d*.5f,-INFINITY));
}
} // namespace veingine::examples::veinbash::client
