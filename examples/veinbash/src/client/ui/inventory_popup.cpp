#include "client/ui/inventory_popup.hpp"
#include "client/ui/inventory_model.hpp"
#include "client/ui/overlay_tree.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/input/input.hpp"
#include "client/app/util.hpp"
#include "client/app/state.hpp"
#include "client/render/view.hpp"
#include "client/render/render.hpp"
#include "client/app/world_runtime.hpp"
#include "client/app/runtime.hpp"
#include "client/input/select_input.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ui/draw.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace veingine::examples::veinbash::client {
namespace {
template<typename T>T *get(ecs::EcsWorld *w,ecs::EcsEntity e,ecs::EcsComponent id){return static_cast<T *>(ecs::ecs_get(w,e,id));}
struct RowVisual {ecs::EcsEntity entity{},icon{},label{},badge{};char text[192]{},count[32]{};};
}
struct InventoryPopup {
    InventoryModel model{};
    ecs::EcsWorld *world{};ui::UiTree *tree{};ui::UiComponents ids{};
    ecs::EcsEntity root{},title{},summary{},summary_weight{},unit_fill{},weight_fill{},hint{},body{},bag_pane{},equipment_pane{},bag_title{},equipment_title{},bag_empty{},list{},equipment_list{},action{},close{};
    RowVisual *pool{};uint32_t pool_count{};
    SDL_Scancode toggle{};ui::UiInput input{};
    InventoryRowKey item{},slot{};
    InventoryAction presented_action{},pressed_action{};
    InventoryRowKey pressed_item{},pressed_slot{};uint64_t pressed_revision{};
    char title_text[384]{},summary_text[128]{},weight_text[128]{},equipment_text[96]{},detail_text[256]{},action_text[64]{};
    bool swallow_release{};
};
namespace {
bool shown(const InventoryPopup &o){const auto *p=get<ui::Popup>(o.world,o.root,o.ids.popup);return p&&p->open;}
bool label(InventoryPopup &o,ecs::EcsEntity e,const char *s){auto *t=get<ui::Text>(o.world,e,o.ids.text);if(!t)return false;*t={s,strlen(s)};return true;}
bool reset_pointer(Client &c,InventoryPopup &o){
    c.dragging=c.minimap_drag=false;c.hud_input.valid=false;c.mx=c.my=-1;
    o.input={};o.input.mouse={-1,-1};SDL_ShowCursor();return true;
}
bool close(Client &c,InventoryPopup &o){
    o.swallow_release|=o.input.left_down;
    if(shown(o)&&ui::ui_tree_popup_close(o.tree,o.root)!=ui::TREE_OK)return false;
    o.item=o.slot={};o.presented_action=o.pressed_action=InventoryAction::none;o.model.target={};o.model.target_identity=o.model.owner_identity=o.model.inventory_revision=0;
    reset_pointer(c,o);SDL_GetMouseState(&c.mx,&c.my);SDL_HideCursor();return true;
}
const char *resource_name(const Client &c,uint32_t resource){
    return resource<c.content->resource_count?prefab_name(*c.content->resources[resource]):c.config->inventory_popup.empty;
}
const InventoryRow *bound_row(const InventoryPopup &o,ecs::EcsEntity entity){
    const auto *r=entity.generation?get<ui::VirtualRow>(o.world,entity,o.ids.virtual_row):nullptr;
    if(!r||r->revision!=o.model.revision)return nullptr;
    if(r->owner==o.list&&r->item<o.model.carried_count)return o.model.rows+r->item;
    if(r->owner==o.equipment_list&&r->item<o.model.slot_count)return o.model.rows+o.model.carried_count+r->item;
    return nullptr;
}
enum class DragKind:uint64_t {carried=1,worn,slot,bag};
bool token_equal(const ui::DragToken &a,const ui::DragToken &b){
    return a.type==b.type&&a.key[0]==b.key[0]&&a.key[1]==b.key[1]&&a.revision==b.revision;
}
ui::DragToken source_token(InventoryDragScope scope,const InventoryRow &row){
    if(row.key.kind==InventoryRowKind::slot)return {uint64_t(DragKind::worn),{row.slot,row.identity?row.identity:row.resource},scope.revision};
    return {uint64_t(DragKind::carried),{uint64_t(row.key.kind),row.key.id},scope.revision};
}
ui::DragToken target_token(InventoryDragScope scope,const InventoryRow *slot){
    if(slot)return {uint64_t(DragKind::slot),{scope.target,slot->slot},scope.revision};
    return {uint64_t(DragKind::bag),{scope.target,scope.owner},scope.revision};
}
bool bind_drag_targets(Client &c,InventoryPopup &o){
    const auto scope=inventory_model_drag_scope(o.model);
    const auto view=ui::ui_tree_drag_view(o.tree);
    const auto *from=bound_row(o,view.source.entity);
    if(from&&!token_equal(view.source.token,source_token(scope,*from)))from=nullptr;
    const bool bag=from&&inventory_model_drag_action(o.model,*c.match,scope,from->key,{})==InventoryAction::unequip;
    auto *pane=get<ui::DropTarget>(o.world,o.bag_pane,o.ids.drop_target);if(!pane)return false;
    *pane={uint64_t(DragKind::worn),target_token(scope,nullptr),bag};
    auto *background=get<ui::BackgroundColor>(o.world,o.bag_pane,o.ids.background);if(!background)return false;
    const auto *over=bound_row(o,view.target.entity);
    const bool highlight=bag&&view.dragging&&(view.target.entity==o.bag_pane||(over&&over->key.kind!=InventoryRowKind::slot));
    background->color=color(c.config->colors.ui_valid,highlight?float(c.config->inventory_popup.drag_target_percent)/100.f:0.f);
    for(uint32_t i=0;i<o.pool_count*2;++i){
        auto &v=o.pool[i];auto *target=get<ui::DropTarget>(o.world,v.entity,o.ids.drop_target);if(!target)return false;
        const auto *row=bound_row(o,v.entity);
        if(!row){*target={};continue;}
        if(row->key.kind==InventoryRowKind::slot){
            const bool enabled=from&&inventory_model_drag_action(o.model,*c.match,scope,from->key,row->key)==InventoryAction::equip;
            *target={uint64_t(DragKind::carried),target_token(scope,row),enabled};
        }else *target=*pane;
        if(view.dragging){
            auto *border=get<ui::BorderColor>(o.world,v.entity,o.ids.border);const auto *in=get<ui::Interaction>(o.world,v.entity,o.ids.interaction);
            if(!border||!in)return false;
            if(in->hovered&&v.entity!=view.source.entity)
                border->color=color(target->enabled?c.config->colors.ui_valid:c.config->colors.ui_warning);
        }
    }
    return true;
}
void inventory_feedback(Client &c,InventoryStatus result){
    snprintf(c.status,sizeof(c.status),"Inventory action %s (%u).",result==INVENTORY_OK?"completed":"rejected",unsigned(result));
}
bool execute_drag(Client &c,InventoryPopup &o,const ui::UiDragDrop &drop){
    const auto scope=inventory_model_drag_scope(o.model);const auto *source=bound_row(o,drop.source.entity);
    if(!source||!token_equal(drop.source.token,source_token(scope,*source)))return false;
    const auto *destination=bound_row(o,drop.target.entity);
    const bool to_slot=destination&&destination->key.kind==InventoryRowKind::slot;
    if(!to_slot&&drop.target.entity!=o.bag_pane&&!destination)return false;
    if(!token_equal(drop.target.token,target_token(scope,to_slot?destination:nullptr)))return false;
    const auto from=*source;const auto key=to_slot?destination->key:InventoryRowKey{};
    const auto result=inventory_model_drag_execute(o.model,*c.match,scope,from.key,key);
    inventory_feedback(c,result);
    if(result==INVENTORY_OK){
        o.slot=key;
        o.item=to_slot?InventoryRowKey{}:InventoryRowKey{from.identity?InventoryRowKind::instance:InventoryRowKind::commodity,from.identity?from.identity:from.resource};
    }
    return true;
}
bool row_text(Client &c,InventoryPopup &o,const InventoryRow &r,RowVisual &v){
    const auto name=resource_name(c,r.resource);
    if(r.key.kind==InventoryRowKind::slot&&r.slot<o.model.slot_count)
        snprintf(v.text,sizeof(v.text),"%s: %s",o.model.slots[r.slot].id,name);
    else if(r.key.kind==InventoryRowKind::commodity||r.key.kind==InventoryRowKind::instance)
        snprintf(v.text,sizeof(v.text),"%s",name);
    else return false;
    if(r.maximum)snprintf(v.count,sizeof(v.count),"%u%%",unsigned(uint64_t(r.durability)*100/r.maximum));
    else if(r.key.kind==InventoryRowKind::commodity)snprintf(v.count,sizeof(v.count),"%llu",(unsigned long long)r.quantity);
    return true;
}
bool bind(Client &c,InventoryPopup &o){
    const auto &p=c.config->colors;const auto &style=c.config->inventory_popup;
    const auto scope=inventory_model_drag_scope(o.model);
    const bool can_drag=scope.revision&&o.model.slot_count&&match_can_change_equipment(*c.match,o.model.owner,o.model.target);
    for(uint32_t i=0;i<o.pool_count*2;++i){
        auto &v=o.pool[i];v.text[0]=v.count[0]=0;
        const InventoryRow *item=bound_row(o,v.entity);
        if(item&&!row_text(c,o,*item,v))return false;
        if(!label(o,v.label,v.text)||!label(o,v.badge,v.count))return false;
        auto *image=get<ui::ImageNode>(o.world,v.icon,o.ids.image);if(!image)return false;
        const auto &art=c.config->hud_art;
        const uint32_t tile=item&&item->resource<c.content->resource_count?hud_icon(art.resource_icons,art.resource_count,c.content->resources[item->resource]->id,art.fallback):art.frame[HUD_SLOT];
        image->uv=hud_tile_uv(art,tile);
        image->tint=item&&item->resource<c.content->resource_count?ui::UiColor{1,1,1,1}:ui::UiColor{.6f,.6f,.6f,.75f};
        auto *drag=get<ui::DragSource>(o.world,v.entity,o.ids.drag_source);if(!drag)return false;
        *drag={};
        if(can_drag&&item&&item->quantity&&(item->key.kind==InventoryRowKind::slot||!item->maximum||item->durability)){
            auto preview=*image;const float size=float(style.drag_preview_size);preview.intrinsic={size,size};
            *drag={source_token(scope,*item),float(style.drag_threshold),preview,{-size*.5f,-size*.5f},true};
        }
        auto *bg=get<ui::BackgroundColor>(o.world,v.entity,o.ids.background);auto *text=get<ui::TextColor>(o.world,v.label,o.ids.text_color);
        auto *badge=get<ui::TextColor>(o.world,v.badge,o.ids.text_color);auto *border=get<ui::BorderColor>(o.world,v.entity,o.ids.border);
        if(!bg||!text||!badge||!border)return false;
        const auto *interaction=get<ui::Interaction>(o.world,v.entity,o.ids.interaction);
        const bool selected=item&&(item->key==o.item||item->key==o.slot);
        const bool focused=ui::ui_tree_focused(o.tree)==v.entity;
        bg->color=selected?color(p.ui_muted,.65f):interaction&&interaction->hovered?color(p.ui_muted,.32f):color(p.ui_panel,.9f);
        border->color=selected||focused?color(p.ui_accent):color(p.ui_muted,.45f);
        text->color=selected||focused?color(p.ui_accent):item&&item->resource==inventory_no_item?color(p.ui_muted):color(p.ui_text);
        badge->color=item&&item->maximum&&item->durability==0?color(p.ui_warning):color(p.ui_accent);
    }
    return bind_drag_targets(c,o);
}
bool layout(Client &c,InventoryPopup &o,int width,int height){
    const auto &s=c.config->inventory_popup;auto *n=get<ui::Node>(o.world,o.root,o.ids.node);
    if(!n||width<=0||height<=0)return false;
    const float width_cap=o.model.slot_count?float(s.max_width):float(s.storage_max_width);
    const float height_cap=o.model.slot_count?float(s.max_height):float(s.storage_max_height);
    const float w=fminf(width_cap,float(width)*s.width_percent/100);
    const float h=fminf(height_cap,float(height)*s.height_percent/100);
    n->width=ui::px(w);n->height=ui::px(h);n->left=ui::px((width-w)*.5f);n->top=ui::px((height-h)*.5f);
    return ui::ui_tree_layout(o.tree,o.world,o.ids,{0,0,float(width),float(height)})==ui::TREE_OK&&bind(c,o);
}
bool refresh(Client &c,InventoryPopup &o){
    if(!inventory_model_refresh(o.model,*c.match,o.model.owner,o.model.target))return close(c,o);
    if(!inventory_model_find(o.model,o.item))o.item={};
    if(!inventory_model_find(o.model,o.slot))o.slot={};
    auto *v=get<ui::VirtualList>(o.world,o.list,o.ids.virtual_list);
    auto *e=get<ui::VirtualList>(o.world,o.equipment_list,o.ids.virtual_list);
    auto *pane=get<ui::Node>(o.world,o.equipment_pane,o.ids.node);
    auto *body=get<ui::Node>(o.world,o.body,o.ids.node);
    auto *pane_visible=get<ui::Visibility>(o.world,o.equipment_pane,o.ids.visibility);
    if(!v||!e||!pane||!body||!pane_visible)return false;
    v->item_count=o.model.carried_count;v->revision=o.model.revision;
    e->item_count=o.model.slot_count;e->revision=o.model.revision;
    const auto &s=c.config->inventory_popup;
    pane->flex_grow=o.model.slot_count?2:0;pane->display=o.model.slot_count?ui::Display::Flex:ui::Display::None;pane_visible->visible=o.model.slot_count!=0;
    auto *empty=get<ui::Node>(o.world,o.bag_empty,o.ids.node);if(!empty)return false;
    empty->display=o.model.carried_count?ui::Display::None:ui::Display::Flex;
    body->column_gap=ui::px(o.model.slot_count?float(s.gap)*2:0);
    const auto *prefab=world_prefab(c.match->world,o.model.target);
    snprintf(o.title_text,sizeof(o.title_text),"%s: %s",s.title,prefab?prefab_name(*prefab):s.title);
    const auto &t=o.model.totals;
    snprintf(o.summary_text,sizeof(o.summary_text),"%llu / %llu items",(unsigned long long)t.units,(unsigned long long)t.capacity.units);
    snprintf(o.weight_text,sizeof(o.weight_text),"%.1f / %.1f kg",t.mass_kg,t.capacity.mass_kg);
    auto capacity_bar=[&](ecs::EcsEntity entity,double used,double limit){
        auto *node=get<ui::Node>(o.world,entity,o.ids.node);auto *fill=get<ui::BackgroundColor>(o.world,entity,o.ids.background);
        if(!node||!fill)return false;
        const double ratio=limit>0?fmin(1.0,fmax(0.0,used/limit)):0.0;
        node->width=ui::percent(float(ratio*100));fill->color=color(ratio>=1?c.config->colors.ui_warning:c.config->colors.ui_valid);return true;
    };
    if(!capacity_bar(o.unit_fill,double(t.units),double(t.capacity.units))||!capacity_bar(o.weight_fill,t.mass_kg,t.capacity.mass_kg))return false;
    snprintf(o.equipment_text,sizeof(o.equipment_text),"%s  %u/%u",s.equipment,t.equipped_slots,o.model.slot_count);
    const InventoryRow *detail=nullptr;
    for(uint32_t i=0;i<o.pool_count*2&&!detail;++i){
        const auto *interaction=get<ui::Interaction>(o.world,o.pool[i].entity,o.ids.interaction);
        if(interaction&&interaction->hovered)detail=bound_row(o,o.pool[i].entity);
    }
    if(!detail)detail=inventory_model_find(o.model,o.slot);
    if(!detail)detail=inventory_model_find(o.model,o.item);
    if(detail&&detail->maximum)snprintf(o.detail_text,sizeof(o.detail_text),"%s  |  %u/%u",
        resource_name(c,detail->resource),detail->durability,detail->maximum);
    else if(detail&&detail->resource<c.content->resource_count)snprintf(o.detail_text,sizeof(o.detail_text),"%s  |  %.1f kg",
        resource_name(c,detail->resource),double(detail->quantity)*prefab_unit_mass(*c.content->resources[detail->resource]));
    else snprintf(o.detail_text,sizeof(o.detail_text),"%s",o.model.slot_count?s.hint:"");
    o.presented_action=inventory_model_action(o.model,*c.match,o.item,o.slot);
    auto *visible=get<ui::Visibility>(o.world,o.action,o.ids.visibility);
    if(!visible)return false;
    visible->visible=o.presented_action!=InventoryAction::none;
    auto *action_node=get<ui::Node>(o.world,o.action,o.ids.node);if(!action_node)return false;
    action_node->display=visible->visible?ui::Display::Flex:ui::Display::None;
    snprintf(o.action_text,sizeof(o.action_text),"%s",o.presented_action==InventoryAction::equip?s.equip:o.presented_action==InventoryAction::unequip?s.unequip:"");
    return label(o,o.title,o.title_text)&&label(o,o.summary,o.summary_text)&&label(o,o.summary_weight,o.weight_text)&&label(o,o.equipment_title,o.equipment_text)&&label(o,o.hint,o.detail_text)&&label(o,o.action,o.action_text);
}
bool open(Client &c,InventoryPopup &o,ecs::EcsEntity target){
    const auto owner=c.match->players[c.local_player].entity;
    if(!inventory_model_access(*c.match,owner,target)){status(c,"Select an owned inventory container.");return true;}
    o.model.owner=owner;o.model.target=target;o.item=o.slot={};
    auto *scroll=get<ui::ScrollPosition>(o.world,o.list,o.ids.scroll);auto *gear_scroll=get<ui::ScrollPosition>(o.world,o.equipment_list,o.ids.scroll);if(!scroll||!gear_scroll)return false;*scroll={};*gear_scroll={};
    reset_pointer(c,o);
    if(!refresh(c,o))return false;
    if(!o.model.target.generation)return true;
    int w{},h{};if(!SDL_GetWindowSize(c.window.handle,&w,&h))return false;
    if(!layout(c,o,w,h))return false;
    // The closed popup owns no live button. Clear an abandoned capture
    // with an explicit neutral snapshot before opening a fresh modal.
    if(ui::ui_tree_interact(o.tree,o.input)!=ui::TREE_OK)return false;
    return ui::ui_tree_popup_open(o.tree,o.root)==ui::TREE_OK&&layout(c,o,w,h);
}
bool clicked(InventoryPopup &o,ecs::EcsEntity e){
    const auto *state=get<ui::Interaction>(o.world,e,o.ids.interaction);return state&&state->clicked;
}
uint32_t keys(SDL_Scancode key,SDL_Keymod mod){
    const uint32_t shift=(mod&SDL_KMOD_SHIFT)?uint32_t(ui::UI_SHIFT):0;
    switch(key){
        case SDL_SCANCODE_UP:return shift|ui::UI_UP;case SDL_SCANCODE_DOWN:return shift|ui::UI_DOWN;
        case SDL_SCANCODE_HOME:return shift|ui::UI_HOME;case SDL_SCANCODE_END:return shift|ui::UI_END;
        case SDL_SCANCODE_TAB:return shift|ui::UI_TAB;case SDL_SCANCODE_ESCAPE:return shift|ui::UI_ESCAPE;
        case SDL_SCANCODE_RETURN:case SDL_SCANCODE_KP_ENTER:return shift|ui::UI_ENTER;case SDL_SCANCODE_SPACE:return shift|ui::UI_SPACE;
        default:return shift;
    }
}
bool route(Client &c,InventoryPopup &o,const SDL_Event &e){
    uint64_t revision{};
    if(!inventory_model_live_revision(o.model,*c.match,&revision))return close(c,o);
    if(revision!=o.model.inventory_revision){
        if(!refresh(c,o)||!layout(c,o,c.w,c.h))return false;
        if(!shown(o))return true;
    }
    if(!bind_drag_targets(c,o))return false;
    auto in=o.input;in.left_pressed=in.left_released=false;in.wheel_y=0;in.keys_pressed=0;
    if(e.type==SDL_EVENT_MOUSE_MOTION)in.mouse={e.motion.x,e.motion.y};
    else if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN||e.type==SDL_EVENT_MOUSE_BUTTON_UP){
        in.mouse={e.button.x,e.button.y};
        if(e.button.button==SDL_BUTTON_LEFT){in.left_down=e.type==SDL_EVENT_MOUSE_BUTTON_DOWN;in.left_pressed=in.left_down;in.left_released=!in.left_down;}
    }else if(e.type==SDL_EVENT_MOUSE_WHEEL){in.mouse={e.wheel.mouse_x,e.wheel.mouse_y};in.wheel_y=e.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-e.wheel.y:e.wheel.y;}
    else if(e.type==SDL_EVENT_KEY_DOWN)in.keys_pressed=keys(e.key.scancode,e.key.mod);
    else return true;
    ui::UiTreeRoute result{};if(ui::ui_tree_interact(o.tree,in,&result)!=ui::TREE_OK)return false;
    o.input.mouse=in.mouse;o.input.left_down=in.left_down;
    if(result.closed_popup==o.root||clicked(o,o.close)){o.swallow_release=in.left_down;return close(c,o);}
    if(result.drop.source.entity.generation){
        // A stale or rebound endpoint is a rejected intent, never a click.
        if(!execute_drag(c,o,result.drop))status(c,"Inventory action rejected.");
        return refresh(c,o)&&layout(c,o,c.w,c.h);
    }
    const auto *button=get<ui::Interaction>(o.world,o.action,o.ids.interaction);
    const auto *selected=inventory_model_find(o.model,o.slot);
    if(in.left_pressed){o.pressed_action=InventoryAction::none;o.pressed_revision=0;
        if(button&&button->pressed&&selected){o.pressed_action=o.presented_action;o.pressed_item=o.item;o.pressed_slot=o.slot;
            o.pressed_revision=o.model.inventory_revision;}}
    bool changed=false;
    if(clicked(o,o.action)){
        changed=true;
        const bool same=!in.left_released||(selected&&o.pressed_action==o.presented_action&&o.pressed_item==o.item&&o.pressed_slot==o.slot&&
            o.pressed_revision&&o.pressed_revision!=UINT64_MAX&&o.pressed_revision==o.model.inventory_revision);
        const auto r=same?inventory_model_execute(o.model,*c.match,o.item,o.slot,o.presented_action):INVENTORY_STALE;
        inventory_feedback(c,r);
    }else for(uint32_t i=0;i<o.pool_count*2;++i){
        const auto row=o.pool[i].entity;if(!clicked(o,row))continue;
        if(const auto *binding=bound_row(o,row)){
            changed=true;
            const auto key=binding->key;
            if(key.kind==InventoryRowKind::slot)o.slot=key;
            else {o.item=key;o.slot={};}
        }break;
    }
    // A scroll/key seek changes canonical row binding; inputs never use an
    // old physical row after layout changes.
    if(changed&&!refresh(c,o))return false;
    return !(changed||result.layout_required)||layout(c,o,c.w,c.h);
}
}
bool inventory_popup_create(Client &c){
    const auto &s=c.config->inventory_popup;if(!s.present)return true;
    auto *o=static_cast<InventoryPopup *>(calloc(1,sizeof(InventoryPopup)));if(!o)return false;c.inventory_popup=o;
    o->model.revision=1;o->toggle=SDL_GetScancodeFromName(s.input);
    o->pool_count=s.max_height/s.row_height+2;
    const uint32_t nodes=8*o->pool_count+26;
    o->world=ecs::ecs_create({nodes,ui::ui_component_count(),24});o->tree=ui::ui_tree_create({nodes,1,float(s.row_height+s.gap)});
    o->pool=static_cast<RowVisual *>(calloc(o->pool_count*2,sizeof(RowVisual)));
    if(!o->world||!o->tree||!o->pool||ui::ui_register_components(o->world,&o->ids)!=ecs::ECS_OK)return false;
    const auto &p=c.config->colors;const auto panel=color(p.ui_panel,.98f),ink=color(p.ui_text),accent=color(p.ui_accent);
    ui::Node root{};root.position_type=ui::PositionType::Absolute;root.flex_direction=ui::FlexDirection::Column;
    root.padding=ui::all(ui::px(float(s.padding)));root.row_gap=ui::px(float(s.gap));root.overflow_x=root.overflow_y=ui::Overflow::Clip;
    const auto *atlas=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    if(!atlas||!overlay_node(o->world,o->ids,root,{},0,&o->root)||
       !overlay_add(o->world,o->root,o->ids.popup,ui::Popup{false,true,true,true})||
       !overlay_add(o->world,o->root,o->ids.background,ui::BackgroundColor{panel})||
       !overlay_add(o->world,o->root,o->ids.frame,hud_frame_style(atlas->id,c.config->hud_art,float(s.frame_border))))return false;
    ui::Node line{};line.height=ui::px(float(s.row_height));line.flex_shrink=0;line.overflow_x=ui::Overflow::Clip;
    auto add_label=[&](ecs::EcsEntity *out,int32_t order,const char *text,ui::UiColor color){return overlay_node(o->world,o->ids,line,o->root,order,out)&&overlay_label(o->world,o->ids,*out,&c.font.font,float(s.font_size),text,color);};
    if(!add_label(&o->title,0,"",accent))return false;
    ui::Node stats{};stats.height=ui::px(float(s.row_height));stats.flex_shrink=0;stats.flex_direction=ui::FlexDirection::Row;stats.column_gap=ui::px(float(s.gap)*2);
    ecs::EcsEntity stats_node{};if(!overlay_node(o->world,o->ids,stats,o->root,1,&stats_node))return false;
    auto capacity_group=[&](ecs::EcsEntity *label,ecs::EcsEntity *fill,int32_t order){
        ui::Node column{};column.flex_grow=1;column.width=ui::px(0);column.min_width=ui::px(0);column.flex_direction=ui::FlexDirection::Column;
        ecs::EcsEntity group{},track{};
        ui::Node name{};name.flex_grow=1;name.height=ui::px(0);name.overflow_x=ui::Overflow::Clip;
        ui::Node bar{};bar.height=ui::px(float(s.gap));bar.flex_shrink=0;bar.overflow_x=ui::Overflow::Clip;
        ui::Node value{};value.width=ui::percent(0);value.flex_shrink=0;
        return overlay_node(o->world,o->ids,column,stats_node,order,&group)&&
            overlay_node(o->world,o->ids,name,group,0,label)&&overlay_label(o->world,o->ids,*label,&c.font.font,float(s.font_size),"",ink)&&
            overlay_node(o->world,o->ids,bar,group,1,&track)&&overlay_add(o->world,track,o->ids.background,ui::BackgroundColor{color(p.ui_muted,.4f)})&&
            overlay_node(o->world,o->ids,value,track,0,fill)&&overlay_add(o->world,*fill,o->ids.background,ui::BackgroundColor{color(p.ui_valid)});
    };
    if(!capacity_group(&o->summary,&o->unit_fill,0)||!capacity_group(&o->summary_weight,&o->weight_fill,1))return false;
    ui::Node body{};body.flex_grow=1;body.height=ui::px(0);body.min_height=ui::px(float(s.row_height*2));body.flex_direction=ui::FlexDirection::Row;body.column_gap=ui::px(float(s.gap)*2);
    ui::Node pane{};pane.flex_grow=3;pane.flex_direction=ui::FlexDirection::Column;pane.width=ui::px(0);pane.min_width=ui::px(0);pane.row_gap=ui::px(float(s.gap));
    if(!overlay_node(o->world,o->ids,body,o->root,2,&o->body)||!overlay_node(o->world,o->ids,pane,o->body,0,&o->bag_pane)||
       !overlay_add(o->world,o->bag_pane,o->ids.drop_target,ui::DropTarget{})||
       !overlay_add(o->world,o->bag_pane,o->ids.background,ui::BackgroundColor{color(p.ui_valid,0)}))return false;
    pane.flex_grow=2;
    if(!overlay_node(o->world,o->ids,pane,o->body,1,&o->equipment_pane)||!overlay_add(o->world,o->equipment_pane,o->ids.visibility,ui::Visibility{true}))return false;
    auto heading=[&](ecs::EcsEntity parent,ecs::EcsEntity *out,const char *label){return overlay_node(o->world,o->ids,line,parent,0,out)&&overlay_label(o->world,o->ids,*out,&c.font.font,float(s.font_size),label,accent);};
    if(!heading(o->bag_pane,&o->bag_title,s.carried)||!heading(o->equipment_pane,&o->equipment_title,"")||
       !overlay_node(o->world,o->ids,line,o->bag_pane,1,&o->bag_empty)||!overlay_label(o->world,o->ids,o->bag_empty,&c.font.font,float(s.font_size),s.empty,color(p.ui_muted)))return false;
    ui::Node list{};list.flex_grow=1;list.height=ui::px(0);list.min_height=ui::px(float(s.row_height));list.flex_direction=ui::FlexDirection::Column;
    list.overflow_y=ui::Overflow::Scroll;list.overflow_x=ui::Overflow::Clip;
    auto make_list=[&](ecs::EcsEntity parent,ecs::EcsEntity *out){return overlay_node(o->world,o->ids,list,parent,2,out)&&
       overlay_add(o->world,*out,o->ids.scroll,ui::ScrollPosition{})&&overlay_add(o->world,*out,o->ids.virtual_list,ui::VirtualList{0,float(s.row_height),float(s.gap),1});};
    if(!make_list(o->bag_pane,&o->list)||!make_list(o->equipment_pane,&o->equipment_list))return false;
    auto button=[&](ecs::EcsEntity e){return overlay_add(o->world,e,o->ids.interaction,ui::Interaction{})&&overlay_add(o->world,e,o->ids.focus,ui::FocusTarget{})&&overlay_add(o->world,e,o->ids.background,ui::BackgroundColor{panel})&&overlay_add(o->world,e,o->ids.border,ui::BorderColor{accent});};
    line.border=ui::all(ui::px(1));line.padding=ui::all(ui::px(4));
    ui::Node row=line;row.flex_direction=ui::FlexDirection::Row;row.column_gap=ui::px(float(s.gap));
    ui::Node icon{};icon.width=icon.height=ui::px(float(s.row_height-10));icon.flex_shrink=0;
    ui::Node text{};text.flex_grow=1;text.min_width=ui::px(0);text.overflow_x=ui::Overflow::Clip;
    ui::Node badge{};badge.width=ui::px(float(s.font_size)*3.2f);badge.flex_shrink=0;badge.overflow_x=ui::Overflow::Clip;
    for(uint32_t lane=0;lane<2;++lane)for(uint32_t i=0;i<o->pool_count;++i){
        auto &r=o->pool[lane*o->pool_count+i];if(!overlay_node(o->world,o->ids,row,lane?o->equipment_list:o->list,int32_t(i),&r.entity)||
           !button(r.entity)||!overlay_add(o->world,r.entity,o->ids.virtual_row,ui::VirtualRow{})||
           !overlay_add(o->world,r.entity,o->ids.drag_source,ui::DragSource{})||!overlay_add(o->world,r.entity,o->ids.drop_target,ui::DropTarget{})||
           !overlay_node(o->world,o->ids,icon,r.entity,0,&r.icon)||
           !overlay_add(o->world,r.icon,o->ids.image,ui::ImageNode{atlas->id,hud_tile_uv(c.config->hud_art,c.config->hud_art.frame[HUD_SLOT]),{float(s.row_height-10),float(s.row_height-10)},{1,1,1,1}})||
           !overlay_node(o->world,o->ids,text,r.entity,1,&r.label)||
           !overlay_label(o->world,o->ids,r.label,&c.font.font,float(s.font_size),r.text,ink)||
           !overlay_node(o->world,o->ids,badge,r.entity,2,&r.badge)||
           !overlay_label(o->world,o->ids,r.badge,&c.font.font,float(s.font_size),r.count,accent))return false;
        auto *alignment=get<ui::TextLayout>(o->world,r.badge,o->ids.text_layout);if(!alignment)return false;alignment->align=ui::TextAlign::Right;
    }
    if(!add_label(&o->hint,3,s.hint,ink))return false;
    ui::Node footer{};footer.flex_direction=ui::FlexDirection::Row;footer.height=ui::px(float(s.row_height));footer.flex_shrink=0;footer.column_gap=ui::px(float(s.gap));
    ecs::EcsEntity footer_node{};if(!overlay_node(o->world,o->ids,footer,o->root,4,&footer_node))return false;
    line.flex_grow=1;line.width=ui::px(0);line.min_width=ui::px(0);
    auto footer_button=[&](ecs::EcsEntity *out,int32_t order,const char *s){if(!overlay_node(o->world,o->ids,line,footer_node,order,out)||!overlay_label(o->world,o->ids,*out,&c.font.font,float(c.config->inventory_popup.font_size),s,accent)||!button(*out))return false;
        auto *alignment=get<ui::TextLayout>(o->world,*out,o->ids.text_layout);if(!alignment)return false;alignment->align=ui::TextAlign::Center;return true;};
    if(!footer_button(&o->action,0,"")||!overlay_add(o->world,o->action,o->ids.visibility,ui::Visibility{false})||!footer_button(&o->close,1,s.close))return false;
    int w{},h{};return SDL_GetWindowSize(c.window.handle,&w,&h)&&layout(c,*o,w,h);
}
bool inventory_popup_validate_key(Client &c){
    if(!c.inventory_popup)return true;
    const auto key=c.inventory_popup->toggle;
    if(key==SDL_SCANCODE_UNKNOWN||key==SDL_SCANCODE_ESCAPE||key==c.snap_toggle_key||
       (c.config->console.enabled&&key==SDL_GetScancodeFromName(c.config->console.input)))return false;
    for(auto bound:c.keys)if(bound==key)return false;
    for(auto bound:c.action_keys)if(bound==key)return false;
    for(auto bound:c.group_keys)if(bound==key)return false;
    return true;
}
void inventory_popup_destroy(Client &c){auto *o=c.inventory_popup;if(!o)return;inventory_model_destroy(o->model);ui::ui_tree_destroy(o->tree);ecs::ecs_destroy(o->world);free(o->pool);free(o);c.inventory_popup=nullptr;}
bool inventory_popup_open(const Client &c){return c.inventory_popup&&shown(*c.inventory_popup);}
bool inventory_popup_event(Client &c,const SDL_Event &e){
    auto *o=c.inventory_popup;if(!o)return false;
    bool ok=true;
    // Focus loss can prevent delivery of the old mouse-up. A new press
    // starts a new gesture and must never inherit the previous swallow bit.
    if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.button==SDL_BUTTON_LEFT)o->swallow_release=false;
    if(o->swallow_release&&e.type==SDL_EVENT_MOUSE_BUTTON_UP&&e.button.button==SDL_BUTTON_LEFT){o->swallow_release=false;return true;}
    const bool active=shown(*o);
    if(!active&&console_overlay_open(c))return false;
    if(e.type==SDL_EVENT_KEY_DOWN&&e.key.scancode==o->toggle){
        if(!e.key.repeat)ok=active?close(c,*o):open(c,*o,displayed_stock(c));
    }else if(!active){
        if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.button==SDL_BUTTON_LEFT&&c.hud_input.valid&&
           hud_contains(c.hud_input.layout.inventory_heading,e.button.x,e.button.y)&&displayed_stock(c).generation){
            o->swallow_release=true;ok=open(c,*o,displayed_stock(c));
        }else return false;
    }else if(e.type==SDL_EVENT_WINDOW_FOCUS_LOST){ok=close(c,*o);if(!ok)c.failed=true;return false;}
    else if(e.type==SDL_EVENT_WINDOW_RESIZED||e.type==SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED){ok=close(c,*o);if(!ok)c.failed=true;return false;}
    else if(!inventory_model_access(*c.match,o->model.owner,o->model.target)||world_identity(c.match->world,o->model.target)!=o->model.target_identity){
        o->swallow_release=o->input.left_down;ok=close(c,*o);
    }else ok=route(c,*o,e);
    if(!ok){status(c,"Inventory panel error.");c.failed=true;}
    return true;
}
bool inventory_popup_draw(Client &c){
    auto *o=c.inventory_popup;if(!o||!shown(*o))return true;
    return refresh(c,*o)&&layout(c,*o,c.w,c.h)&&(!shown(*o)||ui::ui_tree_draw(o->tree,c.hud)==ui::TREE_OK);
}
bool inventory_popup_smoke(Client &c,const char *capture_path){
#define CHECK(x) do{if(!(x)){fprintf(stderr,"Inventory popup smoke line %d: %s (%s)\n",__LINE__,#x,c.status);return false;}}while(0)
    CHECK(c.inventory_popup&&draw(&c,nullptr));auto &o=*c.inventory_popup;
    auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);const auto owner=m.players[c.local_player].entity;
    ecs::EcsEntity actor{},foreign{};
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &){
        InventoryTotals t{};if(a.owner==owner&&inventory_totals(stock,e,&t)&&t.instances&&!actor.generation)actor=e;
        else if(a.owner!=owner&&!foreign.generation)foreign=e;
    });
    CHECK(actor.generation&&foreign.generation&&!inventory_model_access(m,owner,foreign));
    auto key=[&](SDL_Scancode code){SDL_Event event{};event.type=SDL_EVENT_KEY_DOWN;event.key.scancode=code;return client_input_event(c,event);};
    auto click=[&](float x,float y){SDL_Event event{};event.type=SDL_EVENT_MOUSE_BUTTON_DOWN;event.button.button=SDL_BUTTON_LEFT;event.button.x=x;event.button.y=y;
        if(!client_input_event(c,event))return false;
        event.type=SDL_EVENT_MOUSE_BUTTON_UP;return client_input_event(c,event);};
    auto hit=[&](ecs::EcsEntity e){const auto *node=get<ui::ComputedNode>(o.world,e,o.ids.computed);return node&&node->visible&&click(node->rect.x+node->rect.width*.5f,node->rect.y+node->rect.height*.5f);};
    auto select_row=[&](InventoryRowKey key){
        const auto *desired=inventory_model_find(o.model,key);if(!desired)return false;
        const uint32_t index=uint32_t(desired-o.model.rows);
        const bool equipment=index>=o.model.carried_count;
        const auto list=equipment?o.equipment_list:o.list;
        const uint32_t wanted=equipment?index-o.model.carried_count:index;
        for(uint32_t tries=0;tries<=o.model.count;++tries){
            uint32_t first=UINT32_MAX;
            for(uint32_t i=0;i<o.pool_count*2;++i){const auto row=o.pool[i].entity;const auto *b=get<ui::VirtualRow>(o.world,row,o.ids.virtual_row);
                if(b&&b->owner==list&&b->revision==o.model.revision&&b->item!=UINT32_MAX){
                    first=b->item<first?b->item:first;
                    if(b->item==wanted)return hit(row);
                }}
            const auto *node=get<ui::ComputedNode>(o.world,list,o.ids.computed);if(!node)return false;
            SDL_Event e{};e.type=SDL_EVENT_MOUSE_WHEEL;e.wheel.y=wanted<first?1.f:-1.f;e.wheel.mouse_x=node->rect.x+node->rect.width*.5f;e.wheel.mouse_y=node->rect.y+node->rect.height*.5f;
            if(!client_input_event(c,e))return false;
        }return false;
    };
    select_one(c,actor,false);CHECK(draw(&c,nullptr)&&key(o.toggle)&&inventory_popup_open(c)&&draw(&c,nullptr)&&o.model.target==actor);
    const InventoryRow *item{};for(uint32_t i=o.model.carried_count;i<o.model.count;++i)if(o.model.rows[i].identity){item=o.model.rows+i;break;}
    CHECK(item&&item->identity&&item->maximum&&o.model.totals.instances==1&&
          !inventory_model_find(o.model,{InventoryRowKind::commodity,item->resource})&&
          !inventory_model_find(o.model,{InventoryRowKind::instance,item->identity}));
    const InventoryRow first=*item;const InventoryRowKey slot=first.key,carried{InventoryRowKind::instance,first.identity};
    const auto instance=world_resolve_identity(m.world,first.identity);ItemInstanceView v{};
    CHECK(inventory_instance_view(stock,instance,&v)&&v.slot==first.slot&&v.durability==first.durability&&v.maximum==first.maximum);
    if(capture_path)CHECK(capture(c,capture_path));
    // At the minimum supported game size both panes retain true row access.
    CHECK(SDL_SetWindowSize(c.window.handle,hud_min_window_width,hud_min_window_height)&&SDL_SyncWindow(c.window.handle)&&draw(&c,nullptr));
    CHECK(select_row({InventoryRowKind::slot,o.model.slot_count-1})&&key(SDL_SCANCODE_HOME)&&get<ui::ScrollPosition>(o.world,o.equipment_list,o.ids.scroll)->y==0);
    CHECK(select_row(slot)&&o.presented_action==InventoryAction::unequip&&hit(o.action)&&
          inventory_instance_view(stock,instance,&v)&&v.slot==UINT32_MAX&&v.durability==first.durability&&inventory_model_find(o.model,carried));
    // Seek back to the exact instance using canonical keyboard Home.
    CHECK(select_row(slot)&&key(SDL_SCANCODE_HOME)&&select_row(carried)&&o.item==carried&&select_row(slot)&&o.presented_action==InventoryAction::equip);
    // Holding Equip while another authoritative operation fills that slot
    // must not reinterpret release as Unequip, even on the same button.
    const auto *action_node=get<ui::ComputedNode>(o.world,o.action,o.ids.computed);CHECK(action_node&&action_node->visible);
    SDL_Event held{};held.type=SDL_EVENT_MOUSE_BUTTON_DOWN;held.button.button=SDL_BUTTON_LEFT;
    held.button.x=action_node->rect.x+action_node->rect.width*.5f;held.button.y=action_node->rect.y+action_node->rect.height*.5f;
    CHECK(client_input_event(c,held)&&match_equip_item_instance(&m,owner,actor,first.identity,first.slot)==INVENTORY_OK&&draw(&c,nullptr)&&o.presented_action==InventoryAction::unequip);
    held.type=SDL_EVENT_MOUSE_BUTTON_UP;CHECK(client_input_event(c,held)&&inventory_instance_view(stock,instance,&v)&&v.slot==first.slot);
    CHECK(hit(o.action)&&inventory_instance_view(stock,instance,&v)&&v.slot==UINT32_MAX&&
          select_row(carried)&&select_row(slot)&&o.presented_action==InventoryAction::equip&&hit(o.action)&&
          inventory_instance_view(stock,instance,&v)&&v.slot==first.slot&&v.durability==first.durability&&world_identity(m.world,instance)==first.identity&&!inventory_model_find(o.model,carried));
    // Genuine pointer drag/drop uses the same retained UI route and the
    // authoritative inventory commands, not a synthetic ledger mutation.
    auto row_entity=[&](InventoryRowKey key){
        for(uint32_t i=0;i<o.pool_count*2;++i){const auto e=o.pool[i].entity;const auto *row=bound_row(o,e);
            if(row&&row->key==key)return e;}
        return ecs::EcsEntity{};
    };
    auto center=[&](ecs::EcsEntity entity,ui::UiPoint *out){
        const auto *node=get<ui::ComputedNode>(o.world,entity,o.ids.computed);
        if(!node||!node->visible||!node->laid_out)return false;
        *out={node->rect.x+node->rect.width*.5f,node->rect.y+node->rect.height*.5f};return true;
    };
    auto pointer=[&](uint32_t type,ui::UiPoint point){
        SDL_Event e{};e.type=type;
        if(type==SDL_EVENT_MOUSE_MOTION){e.motion.x=point.x;e.motion.y=point.y;}
        else{e.button.button=SDL_BUTTON_LEFT;e.button.x=point.x;e.button.y=point.y;}
        return client_input_event(c,e);
    };
    auto begin_drag=[&](ecs::EcsEntity from,ecs::EcsEntity to,ui::UiPoint *end){
        ui::UiPoint start{};
        return center(from,&start)&&center(to,end)&&pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,start)&&
            pointer(SDL_EVENT_MOUSE_MOTION,*end)&&ui::ui_tree_drag_view(o.tree).dragging;
    };
    ui::UiPoint end{};InventoryTotals before_drag{};CHECK(inventory_totals(stock,actor,&before_drag)&&select_row(slot));
    CHECK(begin_drag(row_entity(slot),o.bag_title,&end)&&ui::ui_tree_drag_view(o.tree).target.entity==o.bag_pane&&
          inventory_instance_view(stock,instance,&v)&&v.slot==first.slot);
    CHECK(draw(&c,nullptr)&&ui::ui_tree_drag_view(o.tree).dragging);
    if(capture_path){char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-drag.bmp",capture_path);CHECK(n>0&&size_t(n)<sizeof(path)&&capture(c,path));}
    CHECK(pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&inventory_instance_view(stock,instance,&v)&&v.slot==UINT32_MAX&&v.durability==first.durability&&inventory_model_find(o.model,carried));
    CHECK(select_row(carried)&&select_row(slot)&&begin_drag(row_entity(carried),row_entity(slot),&end)&&ui::ui_tree_drag_view(o.tree).target.entity==row_entity(slot));
    const auto stale_scope=inventory_model_drag_scope(o.model);
    CHECK(match_equip_item_instance(&m,owner,actor,first.identity,first.slot)==INVENTORY_OK&&
          match_unequip_slot(&m,owner,actor,first.slot)==INVENTORY_OK&&
          inventory_model_drag_action(o.model,m,stale_scope,carried,slot)==InventoryAction::none);
    CHECK(draw(&c,nullptr)&&pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&inventory_instance_view(stock,instance,&v)&&v.slot==UINT32_MAX);
    CHECK(select_row(carried)&&select_row(slot)&&o.presented_action==InventoryAction::equip&&center(o.action,&end)&&
          pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,end)&&match_equip_item_instance(&m,owner,actor,first.identity,first.slot)==INVENTORY_OK&&
          match_unequip_slot(&m,owner,actor,first.slot)==INVENTORY_OK&&draw(&c,nullptr)&&pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&
          inventory_instance_view(stock,instance,&v)&&v.slot==UINT32_MAX);
    CHECK(select_row(carried)&&select_row(slot)&&begin_drag(row_entity(carried),row_entity(slot),&end)&&
          pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&inventory_instance_view(stock,instance,&v)&&v.slot==first.slot&&
          v.durability==first.durability&&world_identity(m.world,instance)==first.identity);
    CHECK(select_row(slot)&&begin_drag(row_entity(slot),o.bag_title,&end)&&key(SDL_SCANCODE_ESCAPE)&&inventory_popup_open(c)&&
          !ui::ui_tree_drag_view(o.tree).source.entity.generation&&pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&
          inventory_instance_view(stock,instance,&v)&&v.slot==first.slot);
    // Commodity gear uses the same gesture, reserving precisely one real
    // stack unit. Occupied destination must never imply Unequip.
    const InventoryRow *commodity=nullptr;
    for(uint32_t i=o.model.carried_count;i<o.model.count;++i)if(o.model.rows[i].quantity&&!o.model.rows[i].identity){commodity=o.model.rows+i;break;}
    CHECK(commodity);const auto commodity_slot=commodity->key;const auto commodity_resource=commodity->resource;
    const InventoryRowKey commodity_carried{InventoryRowKind::commodity,commodity_resource};
    uint64_t held_before{},reserved_before{},held_after{},reserved_after{};
    CHECK(inventory_quantity(stock,actor,commodity_resource,&held_before)&&inventory_equipped_quantity(stock,actor,commodity_resource,&reserved_before)&&reserved_before>0);
    CHECK(select_row(commodity_slot)&&begin_drag(row_entity(commodity_slot),o.bag_title,&end)&&pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&
          inventory_equipped_quantity(stock,actor,commodity_resource,&reserved_after)&&reserved_after+1==reserved_before);
    CHECK(select_row(commodity_carried)&&select_row(slot)&&begin_drag(row_entity(commodity_carried),row_entity(slot),&end)&&
          !ui::ui_tree_drag_view(o.tree).target.entity.generation&&pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&
          inventory_instance_view(stock,instance,&v)&&v.slot==first.slot);
    CHECK(select_row(commodity_carried)&&select_row(commodity_slot)&&begin_drag(row_entity(commodity_carried),row_entity(commodity_slot),&end)&&
          pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)&&inventory_quantity(stock,actor,commodity_resource,&held_after)&&held_after==held_before&&
          inventory_equipped_quantity(stock,actor,commodity_resource,&reserved_after)&&reserved_after==reserved_before);
    InventoryTotals after_drag{};CHECK(inventory_totals(stock,actor,&after_drag)&&before_drag.units==after_drag.units&&
          before_drag.instances==after_drag.instances&&before_drag.mass_kg==after_drag.mass_kg&&inventory_integrity(stock));
    puts("Inventory drag actual SDL: exact worn/carried ID and durability, commodity one reservation, occupied refusal, alpha preview, ABA stale rejection, Escape cancel and totals PASS");
    CHECK(inventory_integrity(stock)&&key(SDL_SCANCODE_ESCAPE)&&!inventory_popup_open(c));
    // Lost focus while dragging: SDL may omit the old UP. The next fresh
    // world press/release must not inherit the canceled capture.
    CHECK(key(o.toggle)&&inventory_popup_open(c)&&select_row(slot)&&begin_drag(row_entity(slot),o.bag_title,&end));
    SDL_Event lost{};lost.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    CHECK(client_input_event(c,lost)&&!inventory_popup_open(c)&&o.swallow_release);
    CHECK(draw(&c,nullptr)&&c.hud_input.valid);
    const auto map=c.hud_input.layout.map;
    const ui::UiPoint fresh{map.x+map.width*.5f,map.y+map.height*.5f};
    CHECK(pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,fresh)&&!o.swallow_release&&c.minimap_drag&&
          pointer(SDL_EVENT_MOUSE_BUTTON_UP,fresh)&&!c.dragging&&!c.minimap_drag);
    select_one(c,actor,false);CHECK(draw(&c,nullptr)&&c.selection.count==1&&c.selection.entries[0]==actor);
    CHECK(key(o.toggle));CHECK(inventory_popup_open(c));CHECK(click(2,2));CHECK(!inventory_popup_open(c));
    CHECK(c.selection.count==1&&c.selection.entries[0]==actor);
    // Stale authorization: change the target's actual owner only for this
    // negative fixture. No tick or mutation occurs while it is foreign.
    CHECK(key(o.toggle)&&inventory_popup_open(c));
    const Owner wrong{world_owner(m.world,foreign)},right{owner};
    CHECK(ecs::ecs_set(m.world.ecs,actor,m.world.owner,&wrong)==ecs::ECS_OK);
    const bool refused=inventory_model_action(o.model,m,carried,slot)==InventoryAction::none&&key(SDL_SCANCODE_TAB)&&!inventory_popup_open(c);
    CHECK(ecs::ecs_set(m.world.ecs,actor,m.world.owner,&right)==ecs::ECS_OK&&refused&&inventory_integrity(stock));
    // Actual owned building, normal placement, no invented stock or slots.
    const auto *start=m.players[c.local_player].start;
    CHECK(start&&place(c,c.local_player,start->x,start->z));
    const auto hq=local_headquarters(c);CHECK(hq.generation);
    choose_building(c,hq);CHECK(draw(&c,nullptr)&&c.hud_input.valid);
    const auto heading=c.hud_input.layout.inventory_heading;
    CHECK(click(heading.x+heading.width*.5f,heading.y+heading.height*.5f)&&inventory_popup_open(c)&&draw(&c,nullptr)&&o.model.target==hq);
    InventoryTotals building{};CHECK(inventory_totals(stock,hq,&building)&&o.model.totals.units==building.units&&
        o.model.totals.mass_kg==building.mass_kg&&o.model.totals.capacity.units==building.capacity.units&&o.model.slot_count==0);
    if(capture_path){char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-building.bmp",capture_path);CHECK(n>0&&size_t(n)<sizeof(path)&&capture(c,path));}
    CHECK(key(SDL_SCANCODE_ESCAPE)&&!inventory_popup_open(c));
    puts("Inventory popup actual SDL: owned actor/building, real unique stable ID/durability equip/unequip, virtual scroll/Home, held action identity, modal outside/Escape, stale owner refusal PASS");
#undef CHECK
    return true;
}

}
