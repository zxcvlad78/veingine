#include "ui_input.hpp"
#include "client/ui/inventory_popup.hpp"
#include "client/ui/inventory_model.hpp"
#include "client/ui/inventory_grid_view.hpp"
#include "client/ui/inventory_quantity_popup.hpp"
#include "client/ui/inventory_physical_drag.hpp"
#include "client/ui/inventory_vicinity_view.hpp"
#include "client/ui/overlay_tree.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/input/input.hpp"
#include "client/app/util.hpp"
#include "client/app/state.hpp"
#include "client/render/view.hpp"
#include "client/render/render.hpp"
#include "client/render/portrait.hpp"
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
struct RowVisual {ecs::EcsEntity entity{},icon{},label{},badge{};char text[192]{},count[32]{},tooltip[384]{};};
}
struct InventoryPopup {
    InventoryModel model{};InventoryGridView *grid{};InventoryQuantityPopup quantity{};
    ecs::EcsWorld *world{};ui::UiTree *tree{};ui::UiComponents ids{};
    ecs::EcsEntity root{},title{},summary{},summary_weight{},unit_track{},unit_fill{},weight_fill{},hint{},body{},bag_pane{},equipment_pane{},character_pane{},stats_node{},footer{},no_storage{},bag_title{},equipment_title{},bag_empty{},portrait{},list{},equipment_list{},action{},close{};
    RowVisual *pool{};uint32_t pool_count{},vicinity_pool_count{};bool compact_cards{};
    ecs::EcsEntity filter_bar{},filter_buttons[vicinity_filter_count]{};
    InventoryVicinityView vicinity{};VicinityFilter filter{};
    SDL_Scancode toggle{};ui::UiInput input{};
    InventoryRowKey item{},slot{};
    InventoryAction presented_action{},pressed_action{};
    InventoryRowKey pressed_item{},pressed_slot{};uint64_t pressed_revision{};
    char title_text[384]{},summary_text[128]{},weight_text[128]{},equipment_text[96]{},detail_text[256]{},action_text[64]{};
    bool swallow_release{};
};
namespace {
bool compact(const Client &c,const InventoryPopup &o){return o.model.physical&&c.config->inventory_popup.physical.layout.present;}
void row_geometry(const InventoryPopupStyle &s,bool card,ui::Node *row,ui::Node *icon,ui::Node *text,ui::Node *badge){
    *row={};row->height=ui::px(float(s.row_height));row->flex_shrink=0;row->overflow_x=ui::Overflow::Clip;
    row->border=ui::all(ui::px(1));row->padding=ui::all(ui::px(4));
    row->flex_direction=ui::FlexDirection::Row;row->column_gap=ui::px(float(s.gap));
    *icon={};icon->width=icon->height=ui::px(float(s.row_height-10));icon->flex_shrink=0;
    *text={};text->flex_grow=1;text->min_width=ui::px(0);text->overflow_x=ui::Overflow::Clip;
    *badge={};badge->width=ui::px(float(s.font_size)*3.2f);badge->flex_shrink=0;badge->overflow_x=ui::Overflow::Clip;
    if(!card)return;
    const auto &q=s.physical.layout;row->height=ui::px(float(q.slot_height));
    row->flex_direction=ui::FlexDirection::Column;row->row_gap=ui::px(float(s.gap)*.5f);
    row->align_items=ui::Align::Center;row->justify_content=ui::Justify::Center;row->padding=ui::all(ui::px(float(s.gap)*.5f));
    icon->width=icon->height=ui::px(float(q.slot_icon));
    text->flex_grow=0;text->width=ui::percent(100);text->height=ui::px(float(s.font_size+2));text->flex_shrink=0;
    badge->position_type=ui::PositionType::Absolute;badge->right=ui::px(float(s.gap)*.5f);badge->top=ui::px(0);
    badge->width=ui::px(float(s.font_size)*2.5f);badge->height=ui::px(float(s.font_size));
}
bool equipment_cards(Client &c,InventoryPopup &o,bool enabled){
    if(enabled==o.compact_cards)return true;
    const auto &s=c.config->inventory_popup;
    ui::Node row{},icon{},text{},badge{};row_geometry(s,enabled,&row,&icon,&text,&badge);
    for(uint32_t i=o.vicinity_pool_count;i<o.pool_count;++i){
        auto &v=o.pool[i];auto *r=get<ui::Node>(o.world,v.entity,o.ids.node),*im=get<ui::Node>(o.world,v.icon,o.ids.node),
            *label_node=get<ui::Node>(o.world,v.label,o.ids.node),*badge_node=get<ui::Node>(o.world,v.badge,o.ids.node);
        auto *alignment=get<ui::TextLayout>(o.world,v.label,o.ids.text_layout);
        auto *font=get<ui::TextFont>(o.world,v.badge,o.ids.text_font);
        if(!r||!im||!label_node||!badge_node||!alignment||!font)return false;
        *r=row;*im=icon;*label_node=text;*badge_node=badge;
        alignment->align=enabled?ui::TextAlign::Center:ui::TextAlign::Left;
        font->size=enabled?fmaxf(12.f,float(s.font_size)*.8f):float(s.font_size);
    }
    o.compact_cards=enabled;return true;
}
bool shown(const InventoryPopup &o){const auto *p=get<ui::Popup>(o.world,o.root,o.ids.popup);return p&&p->open;}
bool label(InventoryPopup &o,ecs::EcsEntity e,const char *s){auto *t=get<ui::Text>(o.world,e,o.ids.text);if(!t)return false;*t={s,strlen(s)};return true;}
bool reset_pointer(Client &c,InventoryPopup &o){
    c.dragging=c.minimap_drag=false;c.hud_input.valid=false;c.mx=c.my=-1;
    o.input={};o.input.mouse={-1,-1};SDL_ShowCursor();return true;
}
bool close(Client &c,InventoryPopup &o){
    o.swallow_release|=o.input.left_down;
    if(!inventory_quantity_close(o.quantity,c,o.tree,!shown(o)))return false;
    if(shown(o)&&ui::ui_tree_popup_close(o.tree,o.root)!=ui::TREE_OK)return false;
    o.item=o.slot={};o.presented_action=o.pressed_action=InventoryAction::none;o.model.target={};o.model.target_identity=o.model.owner_identity=o.model.inventory_revision=0;
    client_inspection_clear(&c.portrait);
    reset_pointer(c,o);SDL_GetMouseState(&c.mx,&c.my);SDL_HideCursor();return true;
}
const char *resource_name(const Client &c,uint32_t resource){
    return resource<c.content->resource_count?prefab_name(*c.content->resources[resource]):c.config->inventory_popup.empty;
}
const InventoryRow *bound_row(const InventoryPopup &o,ecs::EcsEntity entity){
    const auto *r=entity.generation?get<ui::VirtualRow>(o.world,entity,o.ids.virtual_row):nullptr;
    if(!r)return nullptr;
    if(r->owner==o.list&&r->revision==o.vicinity.revision)return inventory_vicinity_row(o.vicinity,o.model,r->item);
    if(r->owner==o.equipment_list&&r->revision==o.model.revision&&r->item<o.model.count-o.model.carried_count)return o.model.rows+o.model.carried_count+r->item;
    return nullptr;
}
enum class DragKind:uint64_t {carried=1,worn,slot,bag};
bool token_equal(const ui::DragToken &a,const ui::DragToken &b){
    return a==b;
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
    if(o.model.physical){
        auto *pane=get<ui::DropTarget>(o.world,o.bag_pane,o.ids.drop_target);auto *bg=get<ui::BackgroundColor>(o.world,o.bag_pane,o.ids.background);
        if(!pane||!bg)return false;
        *pane={};inventory_vicinity_target(c,o.model,*pane);bg->color=compact(c,o)?color(c.config->colors.ui_muted,.12f):color(c.config->colors.ui_valid,0);
        for(uint32_t i=0;i<o.pool_count;++i){
            auto &visual=o.pool[i];auto *target=get<ui::DropTarget>(o.world,visual.entity,o.ids.drop_target);
            auto *source=get<ui::DragSource>(o.world,visual.entity,o.ids.drag_source);const auto *image=get<ui::ImageNode>(o.world,visual.icon,o.ids.image);
            if(!target||!source||!image)return false;
            *target={};*source={};
            if(const auto *row=bound_row(o,visual.entity);row){
                if(!inventory_grid_view_bind_slot(o.grid,c,o.model,*row,*source,*target,*image))return false;
                inventory_vicinity_bind(c,o.model,*row,*source,*target,*image);
            }
        }
        const auto drag=ui::ui_tree_drag_view(o.tree);InventoryStatus preview{};
        const auto *from=bound_row(o,drag.source.entity),*to=bound_row(o,drag.target.entity);
        const bool grid_preview=inventory_grid_view_highlight(o.grid,c,o.model,drag,from,to,&preview,o.quantity.held);
        const bool nearby_preview=drag.dragging&&drag.target.entity.generation&&inventory_vicinity_gesture(c,o.model,{drag.source,drag.target},from,to,&preview,false);
        if(grid_preview||nearby_preview){
            if(drag.target.token.type==uint64_t(PhysicalDragToken::vicinity))
                bg->color=color(preview==INVENTORY_OK?c.config->colors.ui_valid:c.config->colors.ui_warning,.15f);
            const auto &style=c.config->inventory_popup.physical.grid;
            if(!label(o,o.hint,preview==INVENTORY_OK?style.fits:style.blocked))return false;
            if(to)if(auto *border=get<ui::BorderColor>(o.world,drag.target.entity,o.ids.border))
                border->color=color(preview==INVENTORY_OK?c.config->colors.ui_valid:c.config->colors.ui_warning);
        }
        return true;
    }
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
    for(uint32_t i=0;i<o.pool_count;++i){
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
bool row_text(Client &c,InventoryPopup &o,const InventoryRow &r,RowVisual &v,bool card){
    const auto name=resource_name(c,r.resource);
    if(r.key.kind==InventoryRowKind::slot&&r.slot<o.model.slot_count){
        if(card)snprintf(v.text,sizeof(v.text),"%s",o.model.slots[r.slot].id);
        else snprintf(v.text,sizeof(v.text),"%s: %s",o.model.slots[r.slot].id,name);
    }else if(r.key.kind==InventoryRowKind::storage_header){
        const auto storage=world_resolve_identity(c.match->world,r.container_identity);
        const auto *def=world_prefab(c.match->world,storage);if(!def)return false;
        snprintf(v.text,sizeof(v.text),"%s",prefab_name(*def));
        snprintf(v.count,sizeof(v.count),"%llu",(unsigned long long)r.quantity);return true;
    }else if(r.key.kind==InventoryRowKind::corpse_header){
        const auto body=world_resolve_identity(c.match->world,r.container_identity);
        const auto *def=world_prefab(c.match->world,body);if(!def)return false;
        const auto *heading=c.config->inventory_popup.physical.corpse;
        snprintf(v.text,sizeof(v.text),"%s",prefab_name(*def));
        if(*heading)snprintf(v.count,sizeof(v.count),"%s",heading);
        else snprintf(v.count,sizeof(v.count),"%llu",(unsigned long long)r.quantity);
        return true;
    }else if(r.key.kind==InventoryRowKind::container_header){
        // Header repeats the actual worn container's name, not an item row
        // that could be dragged or counted again. Contents are subsequent rows.
        if(r.slot>=o.model.slot_count)return false;
        if(storage_grid_valid(r.grid))snprintf(v.text,sizeof(v.text),"%s: %s (%u × %u)",o.model.slots[r.slot].id,name,r.grid.width,r.grid.height);
        else snprintf(v.text,sizeof(v.text),"%s: %s | %llu/%llu",o.model.slots[r.slot].id,name,(unsigned long long)r.quantity,(unsigned long long)r.capacity.units);
        snprintf(v.count,sizeof(v.count),"%.1fkg",r.mass_kg);return true;
    }else if(r.key.kind==InventoryRowKind::commodity||r.key.kind==InventoryRowKind::instance||
             r.key.kind==InventoryRowKind::ground_item||r.key.kind==InventoryRowKind::ground_stack||
             r.key.kind==InventoryRowKind::container_item||r.key.kind==InventoryRowKind::container_stock||r.key.kind==InventoryRowKind::storage_item||r.key.kind==InventoryRowKind::corpse_slot)
        snprintf(v.text,sizeof(v.text),"%s",name);
    else return false;
    if(r.maximum)snprintf(v.count,sizeof(v.count),"%u%%",unsigned(uint64_t(r.durability)*100/r.maximum));
    else if(r.key.kind==InventoryRowKind::commodity||r.key.kind==InventoryRowKind::ground_stack||r.key.kind==InventoryRowKind::container_stock||
            (o.model.physical&&(r.key.kind==InventoryRowKind::slot||r.key.kind==InventoryRowKind::corpse_slot)&&r.quantity))snprintf(v.count,sizeof(v.count),"%llu",(unsigned long long)r.quantity);
    return true;
}
bool bind(Client &c,InventoryPopup &o){
    const auto &p=c.config->colors;const auto &style=c.config->inventory_popup;
    const auto scope=inventory_model_drag_scope(o.model);
    const bool can_drag=scope.revision&&o.model.slot_count&&match_can_change_equipment(*c.match,o.model.owner,o.model.target);
    for(uint32_t i=0;i<o.pool_count;++i){
        auto &v=o.pool[i];v.text[0]=v.count[0]=0;
        const InventoryRow *item=bound_row(o,v.entity);
        const bool card=o.compact_cards&&i>=o.vicinity_pool_count;
        if(item&&!row_text(c,o,*item,v,card))return false;
        if(style.physical.layout.present){
            auto *hint=get<ui::Tooltip>(o.world,v.entity,o.ids.tooltip);if(!hint)return false;
            if(item&&item->key.kind==InventoryRowKind::slot&&item->slot<o.model.slot_count)
                snprintf(v.tooltip,sizeof(v.tooltip),"%s: %s%s%s",o.model.slots[item->slot].id,resource_name(c,item->resource),v.count[0]?"  |  ":"",v.count);
            else if(item)snprintf(v.tooltip,sizeof(v.tooltip),"%s%s%s",v.text,v.count[0]?"  |  ":"",v.count);
            else snprintf(v.tooltip,sizeof(v.tooltip),"%s",style.empty);
            hint->text={v.tooltip,strlen(v.tooltip)};
            auto *badge_bg=get<ui::BackgroundColor>(o.world,v.badge,o.ids.background);if(!badge_bg)return false;
            badge_bg->color=color(p.ui_panel,card&&item&&v.count[0]?.94f:0);
        }
        if(!label(o,v.label,v.text)||!label(o,v.badge,v.count))return false;
        auto *image=get<ui::ImageNode>(o.world,v.icon,o.ids.image);if(!image)return false;
        const auto &art=c.config->hud_art;
        uint32_t tile=item&&item->resource<c.content->resource_count?hud_icon(art.resource_icons,art.resource_count,c.content->resources[item->resource]->id,art.fallback):art.frame[HUD_SLOT];
        const bool storage_heading=item&&item->key.kind==InventoryRowKind::storage_header;
        if(storage_heading){
            const auto storage=world_resolve_identity(c.match->world,item->container_identity);
            const auto *def=world_prefab(c.match->world,storage);
            if(def)tile=hud_icon(art.building_icons,art.building_count,def->id,art.fallback);
        }
        image->uv=hud_tile_uv(art,tile);
        if(card)image->intrinsic={float(style.physical.layout.slot_icon),float(style.physical.layout.slot_icon)};
        else image->intrinsic={float(style.row_height-10),float(style.row_height-10)};
        image->tint=item&&(item->resource<c.content->resource_count||storage_heading)?ui::UiColor{1,1,1,1}:ui::UiColor{.6f,.6f,.6f,.75f};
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
        const bool selected=item&&(item->key==o.item||item->key==o.slot||(item->container_identity&&item->container_identity==inventory_grid_view_selected(o.grid)));
        const bool focused=ui::ui_tree_focused(o.tree)==v.entity;
        const bool heading=item&&(item->key.kind==InventoryRowKind::container_header||storage_heading);
        bg->color=heading?color(p.ui_muted,.65f):selected?color(p.ui_muted,.65f):interaction&&interaction->hovered?color(p.ui_muted,.32f):color(p.ui_panel,.9f);
        border->color=heading||selected||focused?color(p.ui_accent):color(p.ui_muted,.45f);
        text->color=selected||focused?color(p.ui_accent):item&&item->resource==inventory_no_item&&!storage_heading?color(p.ui_muted):color(p.ui_text);
        badge->color=item&&item->maximum&&item->durability==0?color(p.ui_warning):color(p.ui_accent);
    }
    if(style.physical.layout.present)for(uint32_t i=0;i<vicinity_filter_count;++i){
        auto *bg=get<ui::BackgroundColor>(o.world,o.filter_buttons[i],o.ids.background);
        auto *border=get<ui::BorderColor>(o.world,o.filter_buttons[i],o.ids.border);
        auto *text=get<ui::TextColor>(o.world,o.filter_buttons[i],o.ids.text_color);
        if(!bg||!border||!text)return false;
        const bool active=i==uint32_t(o.filter);
        bg->color=color(active?p.ui_muted:p.ui_panel,active?.7f:.95f);
        border->color=color(active?p.ui_accent:p.ui_muted,active?1.f:.55f);
        text->color=color(active?p.ui_accent:p.ui_text);
    }
    return bind_drag_targets(c,o);
}
bool layout(Client &c,InventoryPopup &o,int width,int height){
    const auto &s=c.config->inventory_popup;auto *n=get<ui::Node>(o.world,o.root,o.ids.node);
    if(!n||width<=0||height<=0)return false;
    const bool three=compact(c,o);
    const float width_cap=o.model.slot_count||three?float(s.max_width):float(s.storage_max_width);
    const float height_cap=o.model.slot_count||three?float(s.max_height):float(s.storage_max_height);
    const float w=fminf(width_cap,float(width)*s.width_percent/100);
    const uint32_t height_percent=o.model.physical&&c.content->storage_grid_profile&&s.physical.grid.present?s.physical.grid.height_percent:s.height_percent;
    const float h=fminf(height_cap,float(height)*height_percent/100);
    n->width=ui::px(w);n->height=ui::px(h);n->left=ui::px((width-w)*.5f);n->top=ui::px((height-h)*.5f);
    const float inner=w-float(s.padding)*2-float(s.gap)*4;
    const auto &q=s.physical.layout;
    // The compact layout moves the real weight summary into the character
    // column and the contextual hint into the footer. Only title/footer
    // remain fixed root rows, leaving space for the actual inventory.
    const float grid_height=fmaxf(0,h-float(s.padding)*2-float(s.row_height)*(three?2:4)-float(s.gap)*(three?2:4));
    if(three){
        const float total=float(q.vicinity_weight+q.character_weight+q.equipment_weight);
        const float right=inner*float(q.equipment_weight)/total,center=inner*float(q.character_weight)/total;
        auto *list=get<ui::VirtualList>(o.world,o.equipment_list,o.ids.virtual_list);
        auto *list_node=get<ui::Node>(o.world,o.equipment_list,o.ids.node);
        auto *portrait_node=get<ui::Node>(o.world,o.portrait,o.ids.node);
        auto *portrait_image=get<ui::ImageNode>(o.world,o.portrait,o.ids.image);
        if(!list||!list_node||!portrait_node||!portrait_image||!(right>0&&center>0))return false;
        // Cards are real slot rows. A mod with non-grid container contents
        // keeps the full textual semantic rows rather than hiding them.
        const bool cards=list->item_count==o.model.slot_count;
        const uint32_t cols=cards?uint32_t(fmaxf(1,fminf(float(q.slot_columns),floorf((right+s.gap)/float(q.slot_min_width+s.gap))))):1;
        if(!equipment_cards(c,o,cards))return false;
        list->columns=cols;list->column_gap=float(s.gap);list->row_height=float(cards?q.slot_height:s.row_height);
        const uint64_t rows=(uint64_t(list->item_count)+cols-1)/cols;
        const float row_pitch=list->row_height+list->row_gap;
        const bool has_grid=inventory_grid_view_selected(o.grid)!=0;
        const float available=fmaxf(0,grid_height-float(s.row_height+s.gap));
        const float reserve=has_grid?float(s.row_height+s.gap+s.physical.grid.min_cell_px):float(s.row_height+s.gap);
        const float cap=fmaxf(list->row_height,fminf(float(q.slot_visible_rows)*row_pitch-list->row_gap,available-reserve));
        const float desired=rows?float(rows)*row_pitch-list->row_gap:0;
        // A whole number of rows when space permits, leaving the grid its
        // own bounded, independently scrollable region.
        const float whole=fmaxf(list->row_height,floorf((cap+list->row_gap)/row_pitch)*row_pitch-list->row_gap);
        const float list_height=fminf(desired,fminf(available,whole));
        list_node->height=ui::px(list_height);list_node->min_height=ui::px(0);list_node->flex_grow=0;list_node->flex_shrink=0;
        if(!inventory_grid_view_layout(o.grid,c,right,fmaxf(0,available-list_height-float(s.gap))))return false;
        const auto &inspect=s.physical.inspect;const float aspect=float(inspect.target_width)/inspect.target_height;
        const float room=fmaxf(0,grid_height-2*float(s.row_height+s.gap));
        const float image_h=floorf(fmaxf(0,fminf(float(inspect.display_height),fminf(room,center/aspect))));
        const float image_w=image_h*aspect;
        const bool ready=image_h>0&&client_inspection_texture(&c.portrait,o.model.target,o.model.inventory_revision)!=0;
        portrait_node->display=ready?ui::Display::Flex:ui::Display::None;
        portrait_node->width=ui::px(image_w);portrait_node->height=ui::px(image_h);
        portrait_image->intrinsic={image_w,image_h};
    }else{
        auto *list=get<ui::VirtualList>(o.world,o.equipment_list,o.ids.virtual_list);
        auto *list_node=get<ui::Node>(o.world,o.equipment_list,o.ids.node);
        if(!list||!list_node||!equipment_cards(c,o,false))return false;
        list->columns=1;list->column_gap=0;list->row_height=float(s.row_height);
        list_node->height=ui::px(0);list_node->min_height=ui::px(float(s.row_height));list_node->flex_grow=1;list_node->flex_shrink=1;
        if(!inventory_grid_view_layout(o.grid,c,inner*3/8,grid_height))return false;
        if(o.model.physical&&s.physical.inspect.present){
            const auto &inspect=s.physical.inspect;
            auto *portrait_node=get<ui::Node>(o.world,o.portrait,o.ids.node);
            auto *portrait_image=get<ui::ImageNode>(o.world,o.portrait,o.ids.image);
            auto *nearby=get<ui::Node>(o.world,o.list,o.ids.node);
            if(!portrait_node||!portrait_image||!nearby)return false;
            const float aspect=float(inspect.target_width)/inspect.target_height;
            const uint32_t rows=o.model.carried_count?o.model.carried_count:1;
            uint32_t reserved=rows<inspect.min_vicinity_rows?rows:inspect.min_vicinity_rows;
            const float stride=float(s.row_height+s.gap);
            while(reserved>1&&grid_height-float(1+reserved)*stride<float(s.physical.portrait_size))--reserved;
            const float room=grid_height-float(1+reserved)*stride;
            const float pane_width=inner*2/8;
            const float image_h=floorf(fmaxf(0,fminf(float(inspect.display_height),fminf(room,pane_width/aspect))));
            const float image_w=image_h*aspect;
            const bool available=image_h>0&&client_inspection_texture(&c.portrait,o.model.target,o.model.inventory_revision)!=0;
            portrait_node->display=available?ui::Display::Flex:ui::Display::None;
            portrait_node->width=ui::px(image_w);portrait_node->height=ui::px(image_h);
            portrait_image->intrinsic={image_w,image_h};
            nearby->display=o.model.carried_count?ui::Display::Flex:ui::Display::None;
        }
    }
    return inventory_quantity_layout(o.quantity,c,o.world,o.ids,w,h)&&ui::ui_tree_layout(o.tree,o.world,o.ids,{0,0,float(width),float(height)})==ui::TREE_OK&&bind(c,o);
}
bool refresh(Client &c,InventoryPopup &o){
    if(!inventory_model_refresh(o.model,*c.match,o.model.owner,o.model.target))return close(c,o);
    if(!inventory_model_find(o.model,o.item))o.item={};
    if(!inventory_model_find(o.model,o.slot))o.slot={};
    if(!inventory_grid_view_refresh(o.grid,c,o.model,o.slot.kind!=InventoryRowKind::none?o.slot:o.item))return false;
    auto *v=get<ui::VirtualList>(o.world,o.list,o.ids.virtual_list);
    auto *e=get<ui::VirtualList>(o.world,o.equipment_list,o.ids.virtual_list);
    auto *pane=get<ui::Node>(o.world,o.equipment_pane,o.ids.node);
    auto *body=get<ui::Node>(o.world,o.body,o.ids.node);
    auto *pane_visible=get<ui::Visibility>(o.world,o.equipment_pane,o.ids.visibility);
    auto *vicinity_pane=get<ui::Node>(o.world,o.bag_pane,o.ids.node);
    if(!v||!e||!pane||!body||!pane_visible||!vicinity_pane)return false;
    if(!compact(c,o))o.filter=VicinityFilter::all;
    if(!inventory_vicinity_rebind(o.vicinity,o.model,o.filter))return false;
    v->item_count=o.vicinity.count;v->revision=o.vicinity.revision;
    e->item_count=o.model.count-o.model.carried_count;e->revision=o.model.revision;
    const auto &s=c.config->inventory_popup;
    const bool three=compact(c,o);const auto &q=s.physical.layout;
    vicinity_pane->flex_grow=three?float(q.vicinity_weight):o.model.physical?2:3;
    pane->flex_grow=three?float(q.equipment_weight):o.model.slot_count?(o.model.physical?3:2):0;pane->display=three||o.model.slot_count?ui::Display::Flex:ui::Display::None;pane_visible->visible=three||o.model.slot_count;
    auto *empty=get<ui::Node>(o.world,o.bag_empty,o.ids.node);if(!empty)return false;
    empty->display=o.vicinity.count?ui::Display::None:ui::Display::Flex;
    auto *nearby_list=get<ui::Node>(o.world,o.list,o.ids.node);if(!nearby_list)return false;
    nearby_list->display=o.vicinity.count||!o.model.physical?ui::Display::Flex:ui::Display::None;
    if(q.present){
        auto *center=get<ui::Node>(o.world,o.character_pane,o.ids.node);auto *summary_parent=get<ui::Parent>(o.world,o.stats_node,o.ids.parent);
        auto *storage=get<ui::Node>(o.world,o.no_storage,o.ids.node);auto *footer=get<ui::Node>(o.world,o.footer,o.ids.node);
        auto *close_node=get<ui::Node>(o.world,o.close,o.ids.node);
        auto *hint_parent=get<ui::Parent>(o.world,o.hint,o.ids.parent);auto *hint_node=get<ui::Node>(o.world,o.hint,o.ids.node);
        auto *hint_layout=get<ui::TextLayout>(o.world,o.hint,o.ids.text_layout);
        auto *filter_bar=get<ui::Node>(o.world,o.filter_bar,o.ids.node);
        if(!center||!summary_parent||!storage||!footer||!close_node||!hint_parent||!hint_node||!hint_layout||!filter_bar)return false;
        filter_bar->display=three?ui::Display::Flex:ui::Display::None;
        center->display=three?ui::Display::Flex:ui::Display::None;
        center->flex_grow=float(q.character_weight);
        *summary_parent={three?o.character_pane:o.root,1};
        *hint_parent={three?o.footer:o.root,three?-1:3};
        hint_node->flex_grow=three?1:0;hint_node->width=three?ui::px(0):ui::Val{};hint_node->min_width=ui::px(0);hint_layout->ellipsize=three;
        storage->display=three&&!inventory_grid_view_selected(o.grid)?ui::Display::Flex:ui::Display::None;
        footer->justify_content=three?ui::Justify::End:ui::Justify::Start;
        close_node->width=ui::px(three?float(s.row_height)*3:0);close_node->flex_grow=three?0:1;
    }
    body->column_gap=ui::px(three||o.model.slot_count?float(s.gap)*2:0);
    const auto *prefab=world_prefab(c.match->world,o.model.target);
    if(o.model.physical&&!(c.content->storage_grid_profile&&s.physical.grid.present))snprintf(o.title_text,sizeof(o.title_text),"%s | %s: %s",s.physical.read_only,s.title,prefab?prefab_name(*prefab):s.title);
    else snprintf(o.title_text,sizeof(o.title_text),"%s: %s",s.title,prefab?prefab_name(*prefab):s.title);
    const auto &t=o.model.totals;
    if(o.model.physical){
        if(!s.physical.present)return close(c,o);
        snprintf(o.summary_text,sizeof(o.summary_text),"%s",s.physical.body_load);
        snprintf(o.weight_text,sizeof(o.weight_text),"%.1f / %.1f kg",t.mass_kg,o.model.body_lift_kg);
    }else{
        snprintf(o.summary_text,sizeof(o.summary_text),"%llu / %llu items",(unsigned long long)t.units,(unsigned long long)t.capacity.units);
        snprintf(o.weight_text,sizeof(o.weight_text),"%.1f / %.1f kg",t.mass_kg,t.capacity.mass_kg);
    }
    auto *units=get<ui::Node>(o.world,o.unit_track,o.ids.node);if(!units)return false;
    units->display=o.model.physical?ui::Display::None:ui::Display::Flex;
    auto *portrait_node=get<ui::Node>(o.world,o.portrait,o.ids.node);auto *portrait_image=get<ui::ImageNode>(o.world,o.portrait,o.ids.image);
    if(!portrait_node||!portrait_image)return false;
    const auto texture=o.model.physical?(s.physical.inspect.present?
        client_inspection_texture(&c.portrait,o.model.target,o.model.inventory_revision):
        client_portrait_texture(&c.portrait,o.model.target)):0;
    portrait_node->display=texture?ui::Display::Flex:ui::Display::None;
    if(texture)portrait_image->texture=texture;
    if(!label(o,o.bag_title,o.model.physical?s.physical.vicinity:s.carried))return false;
    auto capacity_bar=[&](ecs::EcsEntity entity,double used,double limit){
        auto *node=get<ui::Node>(o.world,entity,o.ids.node);auto *fill=get<ui::BackgroundColor>(o.world,entity,o.ids.background);
        if(!node||!fill)return false;
        const double ratio=limit>0?fmin(1.0,fmax(0.0,used/limit)):0.0;
        node->width=ui::percent(float(ratio*100));fill->color=color(ratio>=1?c.config->colors.ui_warning:c.config->colors.ui_valid);return true;
    };
    if((!o.model.physical&&!capacity_bar(o.unit_fill,double(t.units),double(t.capacity.units)))||
       !capacity_bar(o.weight_fill,t.mass_kg,o.model.physical?o.model.body_lift_kg:t.capacity.mass_kg))return false;
    snprintf(o.equipment_text,sizeof(o.equipment_text),"%s  %u/%u",s.equipment,t.equipped_slots,o.model.slot_count);
    const InventoryRow *detail=nullptr;
    for(uint32_t i=0;i<o.pool_count&&!detail;++i){
        const auto *interaction=get<ui::Interaction>(o.world,o.pool[i].entity,o.ids.interaction);
        if(interaction&&interaction->hovered)detail=bound_row(o,o.pool[i].entity);
    }
    if(!detail)detail=inventory_model_find(o.model,o.slot);
    if(!detail)detail=inventory_model_find(o.model,o.item);
    if(o.model.physical){
        if(detail&&storage_grid_valid(detail->grid))
            snprintf(o.detail_text,sizeof(o.detail_text),"%s | %u × %u | %.1f/%.1f kg",resource_name(c,detail->resource),detail->grid.width,detail->grid.height,detail->mass_kg,detail->capacity.mass_kg);
        else if(detail&&detail->key.kind==InventoryRowKind::container_header)
            snprintf(o.detail_text,sizeof(o.detail_text),"%s | %s %llu/%llu | %.1f/%.1f kg",resource_name(c,detail->resource),s.physical.capacity,
                (unsigned long long)detail->quantity,(unsigned long long)detail->capacity.units,detail->mass_kg,detail->capacity.mass_kg);
        else if(detail&&detail->capacity.units)
            snprintf(o.detail_text,sizeof(o.detail_text),"%s | %llu/%llu | %.1f/%.1f kg",resource_name(c,detail->resource),
                (unsigned long long)detail->quantity,(unsigned long long)detail->capacity.units,detail->mass_kg,detail->capacity.mass_kg);
        else if(detail&&detail->resource<c.content->resource_count)
            snprintf(o.detail_text,sizeof(o.detail_text),"%s | %.1f kg",resource_name(c,detail->resource),detail->mass_kg);
        else if(c.content->storage_grid_profile&&s.physical.grid.present)snprintf(o.detail_text,sizeof(o.detail_text),"%s",s.physical.grid.hint);
        else o.detail_text[0]=0;
    }else if(detail&&detail->maximum)snprintf(o.detail_text,sizeof(o.detail_text),"%s  |  %u/%u",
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
    action_node->width=ui::px(three?float(s.row_height)*3:0);action_node->flex_grow=three?0:1;
    snprintf(o.action_text,sizeof(o.action_text),"%s",o.presented_action==InventoryAction::equip?s.equip:o.presented_action==InventoryAction::unequip?s.unequip:"");
    return label(o,o.title,o.title_text)&&label(o,o.summary,o.summary_text)&&label(o,o.summary_weight,o.weight_text)&&label(o,o.equipment_title,o.equipment_text)&&label(o,o.hint,o.detail_text)&&label(o,o.action,o.action_text);
}
bool open(Client &c,InventoryPopup &o,ecs::EcsEntity target){
    const auto owner=c.match->players[c.local_player].entity;
    if(!inventory_model_access(*c.match,owner,target)){status(c,"Select an owned inventory container.");return true;}
    client_inspection_clear(&c.portrait);
    o.model.owner=owner;o.model.target=target;o.item=o.slot={};o.filter=VicinityFilter::all;o.vicinity.source_revision=0;
    if(!inventory_grid_view_reset(o.grid))return false;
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
bool route(Client &c,InventoryPopup &o,const SDL_Event &e){
    uint64_t revision{};
    if(!inventory_model_live_revision(o.model,*c.match,&revision))return close(c,o);
    if(o.model.physical||revision!=o.model.inventory_revision){
        if(!refresh(c,o)||!layout(c,o,c.w,c.h))return false;
        if(!shown(o))return true;
    }
    if(!bind_drag_targets(c,o))return false;
    const auto &grid_style=c.config->inventory_popup.physical.grid;
    if(!ui::ui_tree_preedit_active(o.tree)&&grid_style.quantity.present&&(e.type==SDL_EVENT_KEY_DOWN||e.type==SDL_EVENT_KEY_UP)&&e.key.scancode==SDL_GetScancodeFromName(grid_style.quantity.input)){
        if(!o.quantity.active)o.quantity.held=e.type==SDL_EVENT_KEY_DOWN;
        return true;
    }
    if(!o.quantity.active&&grid_style.present&&e.type==SDL_EVENT_KEY_DOWN&&e.key.scancode==SDL_GetScancodeFromName(grid_style.rotate_input)){
        const auto drag=ui::ui_tree_drag_view(o.tree);
        if(!e.key.repeat)inventory_grid_view_rotate(o.grid,c,o.model,drag,bound_row(o,drag.source.entity));
        return bind_drag_targets(c,o);
    }
    auto in=o.input;in.left_pressed=in.left_released=false;in.wheel_y=0;in.keys_pressed=0;in.text=nullptr;in.text_bytes=0;in.preedit={};in.cancel_preedit=false;in.time_ns=SDL_GetTicksNS();
    if(e.type==SDL_EVENT_MOUSE_MOTION)in.mouse={e.motion.x,e.motion.y};
    else if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN||e.type==SDL_EVENT_MOUSE_BUTTON_UP){
        in.mouse={e.button.x,e.button.y};
        if(e.button.button==SDL_BUTTON_LEFT){in.left_down=e.type==SDL_EVENT_MOUSE_BUTTON_DOWN;in.left_pressed=in.left_down;in.left_released=!in.left_down;}
    }else if(e.type==SDL_EVENT_MOUSE_WHEEL){in.mouse={e.wheel.mouse_x,e.wheel.mouse_y};in.wheel_y=e.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-e.wheel.y:e.wheel.y;}
    else if(e.type==SDL_EVENT_KEY_DOWN){
        const uint32_t allowed=o.quantity.active?UINT32_MAX:~uint32_t(ui::UI_BACKSPACE|ui::UI_DELETE);
        ui_keyboard(in,e.key,allowed,o.quantity.active);
    }else if(!o.quantity.active||!ui_text_event(in,e))return true;
    const bool composing=ui::ui_tree_preedit_active(o.tree);
    ui::UiTreeRoute result{};if(ui::ui_tree_interact(o.tree,in,&result)!=ui::TREE_OK)return false;
    ui::UiTextInputArea area{};
    if(o.quantity.active&&!ui_sync_text_input(c.window.handle,ui::ui_tree_focused(o.tree)==o.quantity.field,
        composing,ui::ui_tree_preedit_active(o.tree),in,
        ui::ui_tree_text_input_area(o.tree,&area)?&area:nullptr))return false;
    o.input.mouse=in.mouse;o.input.left_down=in.left_down;
    if(result.closed_popup==o.root||clicked(o,o.close)){o.swallow_release=in.left_down;return close(c,o);}
    if(o.quantity.active){
        InventoryStatus code{};bool submitted{};
        if(!inventory_quantity_result(o.quantity,c,o.model,o.world,o.ids,o.tree,result,&code,&submitted))return false;
        if(submitted)inventory_feedback(c,code);
        return refresh(c,o)&&layout(c,o,c.w,c.h);
    }
    if(result.drop.source.entity.generation){
        if(o.model.physical){
            InventoryStatus status_code{};
            if(o.quantity.held){
                InventoryGridQuantity request{};
                if(inventory_grid_quantity_capture(o.grid,c,o.model,result.drop,&request,&status_code)){
                    if(request.maximum){
                        if(!inventory_quantity_open(o.quantity,c,o.world,o.ids,o.tree,request)||!layout(c,o,c.w,c.h))return false;
                        ui::UiTextInputArea area{};
                        return ui::ui_tree_focus(o.tree,o.quantity.field)==ui::TREE_OK&&
                            ui::ui_tree_text_input_area(o.tree,&area)&&ui_apply_text_area(c.window.handle,area);
                    }
                    inventory_feedback(c,status_code);return refresh(c,o)&&layout(c,o,c.w,c.h);
                }
            }
            const auto *from=bound_row(o,result.drop.source.entity),*to=bound_row(o,result.drop.target.entity);
            if(!inventory_vicinity_gesture(c,o.model,result.drop,from,to,&status_code,true)&&
               !inventory_grid_view_execute(o.grid,c,o.model,result.drop,from,to,&status_code))return false;
            inventory_feedback(c,status_code);
        }else if(!execute_drag(c,o,result.drop))status(c,"Inventory action rejected.");
        return refresh(c,o)&&layout(c,o,c.w,c.h);
    }
    const auto *button=get<ui::Interaction>(o.world,o.action,o.ids.interaction);
    const auto *selected=inventory_model_find(o.model,o.slot);
    if(in.left_pressed){o.pressed_action=InventoryAction::none;o.pressed_revision=0;
        if(button&&button->pressed&&selected){o.pressed_action=o.presented_action;o.pressed_item=o.item;o.pressed_slot=o.slot;
            o.pressed_revision=o.model.inventory_revision;}}
    if(compact(c,o))for(uint32_t i=0;i<vicinity_filter_count;++i)if(clicked(o,o.filter_buttons[i])){
        if(o.filter==VicinityFilter(i))return true;
        o.filter=VicinityFilter(i);
        auto *scroll=get<ui::ScrollPosition>(o.world,o.list,o.ids.scroll);if(!scroll)return false;*scroll={};
        return refresh(c,o)&&layout(c,o,c.w,c.h);
    }
    bool changed=false;
    if(clicked(o,o.action)){
        changed=true;
        const bool same=!in.left_released||(selected&&o.pressed_action==o.presented_action&&o.pressed_item==o.item&&o.pressed_slot==o.slot&&
            o.pressed_revision&&o.pressed_revision!=UINT64_MAX&&o.pressed_revision==o.model.inventory_revision);
        const auto r=same?inventory_model_execute(o.model,*c.match,o.item,o.slot,o.presented_action):INVENTORY_STALE;
        inventory_feedback(c,r);
    }else for(uint32_t i=0;i<o.pool_count;++i){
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
    o->model.revision=1;o->vicinity.revision=1;o->toggle=SDL_GetScancodeFromName(s.input);
    o->vicinity_pool_count=s.max_height/s.row_height+2;
    uint32_t equipment_pool=o->vicinity_pool_count;
    if(s.physical.layout.present){
        const auto &q=s.physical.layout;
        uint32_t max_slots=0;
        for(uint32_t i=0;i<c.match->economy.prefab_count;++i)
            if(c.match->economy.prefabs[i].slot_count>max_slots)max_slots=c.match->economy.prefabs[i].slot_count;
        const uint32_t visible=q.slot_columns*(q.slot_visible_rows+2);
        const uint32_t cards=max_slots<visible?max_slots:visible;
        if(cards>equipment_pool)equipment_pool=cards;
    }
    o->pool_count=o->vicinity_pool_count+equipment_pool;
    InventoryGridBudget grid{};if(!inventory_grid_view_budget(c,&grid))return false;
    const uint64_t required=4*uint64_t(o->pool_count)+30+(s.physical.layout.present?1+vicinity_filter_count:0)+grid.nodes+(s.physical.grid.quantity.present?inventory_quantity_nodes:0);
    if(required>UINT32_MAX)return false;
    const auto nodes=uint32_t(required);
    o->world=ecs::ecs_create({nodes,ui::ui_component_count(),s.physical.grid.quantity.present?40u:grid.panes?32u:24u});o->tree=ui::ui_tree_create({nodes,grid.cells?grid.cells:1u,float(s.row_height+s.gap),s.physical.grid.quantity.present?sizeof(o->quantity.digits):0});
    o->pool=static_cast<RowVisual *>(calloc(o->pool_count,sizeof(RowVisual)));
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
    if(!overlay_node(o->world,o->ids,stats,o->root,1,&o->stats_node))return false;
    auto capacity_group=[&](ecs::EcsEntity *label,ecs::EcsEntity *fill,int32_t order,ecs::EcsEntity *track_out=nullptr){
        ui::Node column{};column.flex_grow=1;column.width=ui::px(0);column.min_width=ui::px(0);column.flex_direction=ui::FlexDirection::Column;
        ecs::EcsEntity group{},track{};
        ui::Node name{};name.flex_grow=1;name.height=ui::px(0);name.overflow_x=ui::Overflow::Clip;
        ui::Node bar{};bar.height=ui::px(float(s.gap));bar.flex_shrink=0;bar.overflow_x=ui::Overflow::Clip;
        ui::Node value{};value.width=ui::percent(0);value.flex_shrink=0;
        const bool ok=overlay_node(o->world,o->ids,column,o->stats_node,order,&group)&&
            overlay_node(o->world,o->ids,name,group,0,label)&&overlay_label(o->world,o->ids,*label,&c.font.font,float(s.font_size),"",ink)&&
            overlay_node(o->world,o->ids,bar,group,1,&track)&&overlay_add(o->world,track,o->ids.background,ui::BackgroundColor{color(p.ui_muted,.4f)})&&
            overlay_node(o->world,o->ids,value,track,0,fill)&&overlay_add(o->world,*fill,o->ids.background,ui::BackgroundColor{color(p.ui_valid)});
        if(ok&&track_out)*track_out=track;
        return ok;
    };
    if(!capacity_group(&o->summary,&o->unit_fill,0,&o->unit_track)||!capacity_group(&o->summary_weight,&o->weight_fill,1))return false;
    ui::Node body{};body.flex_grow=1;body.height=ui::px(0);body.min_height=ui::px(float(s.row_height*2));body.flex_direction=ui::FlexDirection::Row;body.column_gap=ui::px(float(s.gap)*2);
    ui::Node pane{};pane.flex_grow=3;pane.flex_direction=ui::FlexDirection::Column;pane.width=ui::px(0);pane.min_width=ui::px(0);pane.row_gap=ui::px(float(s.gap));
    if(!overlay_node(o->world,o->ids,body,o->root,2,&o->body)||!overlay_node(o->world,o->ids,pane,o->body,0,&o->bag_pane)||
       !overlay_add(o->world,o->bag_pane,o->ids.drop_target,ui::DropTarget{})||
       !overlay_add(o->world,o->bag_pane,o->ids.background,ui::BackgroundColor{color(p.ui_valid,0)}))return false;
    pane.flex_grow=2;
    if(s.physical.layout.present){
        auto center=pane;center.display=ui::Display::None;
        if(!overlay_node(o->world,o->ids,center,o->body,1,&o->character_pane))return false;
    }
    if(!overlay_node(o->world,o->ids,pane,o->body,2,&o->equipment_pane)||!overlay_add(o->world,o->equipment_pane,o->ids.visibility,ui::Visibility{true}))return false;
    auto heading=[&](ecs::EcsEntity parent,ecs::EcsEntity *out,const char *label){return overlay_node(o->world,o->ids,line,parent,0,out)&&overlay_label(o->world,o->ids,*out,&c.font.font,float(s.font_size),label,accent);};
    ecs::EcsEntity center_title{};
    if(s.physical.layout.present&&(!heading(o->character_pane,&center_title,s.physical.layout.character)||
       !overlay_node(o->world,o->ids,line,o->equipment_pane,4,&o->no_storage)||
       !overlay_label(o->world,o->ids,o->no_storage,&c.font.font,float(s.font_size),s.physical.layout.no_storage,color(p.ui_muted))))return false;
    if(!heading(o->bag_pane,&o->bag_title,s.carried)||!heading(o->equipment_pane,&o->equipment_title,"")||
       !overlay_node(o->world,o->ids,line,o->bag_pane,2,&o->bag_empty)||!overlay_label(o->world,o->ids,o->bag_empty,&c.font.font,float(s.font_size),s.empty,color(p.ui_muted)))return false;
    ui::Node portrait{};portrait.display=ui::Display::None;portrait.flex_shrink=0;portrait.align_self=ui::Align::Center;
    const float portrait_size=float(s.physical.present?s.physical.portrait_size:s.row_height);
    portrait.width=portrait.height=ui::px(portrait_size);
    // A full-body inspection sits above the vicinity header, not inside
    // the vicinity list. Legacy portrait placement stays unchanged.
    if(!overlay_node(o->world,o->ids,portrait,s.physical.layout.present?o->character_pane:o->bag_pane,s.physical.layout.present?2:s.physical.inspect.present?-1:1,&o->portrait)||
       !overlay_add(o->world,o->portrait,o->ids.image,ui::ImageNode{atlas->id,{0,1,1,-1},{portrait_size,portrait_size},{1,1,1,1}}))return false;
    ui::Node list{};list.flex_grow=1;list.height=ui::px(0);list.min_height=ui::px(float(s.row_height));list.flex_direction=ui::FlexDirection::Column;
    list.overflow_y=ui::Overflow::Scroll;list.overflow_x=ui::Overflow::Clip;
    auto make_list=[&](ecs::EcsEntity parent,ecs::EcsEntity *out){return overlay_node(o->world,o->ids,list,parent,3,out)&&
       overlay_add(o->world,*out,o->ids.scroll,ui::ScrollPosition{})&&overlay_add(o->world,*out,o->ids.virtual_list,ui::VirtualList{0,float(s.row_height),float(s.gap),1});};
    if(!make_list(o->bag_pane,&o->list)||!make_list(o->equipment_pane,&o->equipment_list))return false;
    if(grid.panes){o->grid=inventory_grid_view_create(c,o->world,o->ids,s.physical.layout.present?o->equipment_pane:o->body,grid);if(!o->grid)return false;}
    auto button=[&](ecs::EcsEntity e){return overlay_add(o->world,e,o->ids.interaction,ui::Interaction{})&&overlay_add(o->world,e,o->ids.focus,ui::FocusTarget{})&&overlay_add(o->world,e,o->ids.background,ui::BackgroundColor{panel})&&overlay_add(o->world,e,o->ids.border,ui::BorderColor{accent});};
    if(s.physical.layout.present){
        ui::Node tabs{};tabs.flex_direction=ui::FlexDirection::Row;tabs.height=ui::px(float(s.row_height));tabs.flex_shrink=0;
        tabs.column_gap=ui::px(float(s.gap)*.5f);tabs.display=ui::Display::None;
        if(!overlay_node(o->world,o->ids,tabs,o->bag_pane,1,&o->filter_bar))return false;
        const auto &q=s.physical.layout;const char *labels[]{q.all,q.ground,q.bodies,q.storage};
        ui::Node tab{};tab.flex_grow=1;tab.width=ui::px(0);tab.min_width=ui::px(0);tab.border=ui::all(ui::px(1));
        for(uint32_t i=0;i<vicinity_filter_count;++i){
            const auto font=fmaxf(12.f,float(s.font_size)*.875f);
            auto &entity=o->filter_buttons[i];
            if(!overlay_node(o->world,o->ids,tab,o->filter_bar,int32_t(i),&entity)||!button(entity)||
               !overlay_label(o->world,o->ids,entity,&c.font.font,font,labels[i],ink))return false;
            auto *alignment=get<ui::TextLayout>(o->world,entity,o->ids.text_layout);
            if(!alignment)return false;
            alignment->align=ui::TextAlign::Center;alignment->ellipsize=true;
        }
    }
    line.border=ui::all(ui::px(1));line.padding=ui::all(ui::px(4));
    ui::Node row{},icon{},text{},badge{};row_geometry(s,false,&row,&icon,&text,&badge);
    for(uint32_t i=0;i<o->pool_count;++i){
        const bool lane=i>=o->vicinity_pool_count;const uint32_t index=lane?i-o->vicinity_pool_count:i;
        auto &r=o->pool[i];if(!overlay_node(o->world,o->ids,row,lane?o->equipment_list:o->list,int32_t(index),&r.entity)||
           !button(r.entity)||!overlay_add(o->world,r.entity,o->ids.virtual_row,ui::VirtualRow{})||
           !overlay_add(o->world,r.entity,o->ids.drag_source,ui::DragSource{})||!overlay_add(o->world,r.entity,o->ids.drop_target,ui::DropTarget{})||
           !overlay_node(o->world,o->ids,icon,r.entity,0,&r.icon)||
           !overlay_add(o->world,r.icon,o->ids.image,ui::ImageNode{atlas->id,hud_tile_uv(c.config->hud_art,c.config->hud_art.frame[HUD_SLOT]),{float(s.row_height-10),float(s.row_height-10)},{1,1,1,1}})||
           !overlay_node(o->world,o->ids,text,r.entity,1,&r.label)||
           !overlay_label(o->world,o->ids,r.label,&c.font.font,float(s.font_size),r.text,ink)||
           !overlay_node(o->world,o->ids,badge,r.entity,2,&r.badge)||
           !overlay_label(o->world,o->ids,r.badge,&c.font.font,float(s.font_size),r.count,accent))return false;
        auto *alignment=get<ui::TextLayout>(o->world,r.badge,o->ids.text_layout);
        auto *name_layout=get<ui::TextLayout>(o->world,r.label,o->ids.text_layout);
        if(!alignment||!name_layout)return false;
        alignment->align=ui::TextAlign::Right;name_layout->ellipsize=true;
        if(s.physical.layout.present){
            snprintf(r.tooltip,sizeof(r.tooltip),"%s",s.empty);
            if(!overlay_add(o->world,r.entity,o->ids.tooltip,ui::Tooltip{{r.tooltip,strlen(r.tooltip)},{&c.font.font,float(s.font_size)},0,true})||
               !overlay_add(o->world,r.badge,o->ids.background,ui::BackgroundColor{color(p.ui_panel,0)}))return false;
        }
    }
    if(!add_label(&o->hint,3,s.hint,ink))return false;
    ui::Node footer{};footer.flex_direction=ui::FlexDirection::Row;footer.height=ui::px(float(s.row_height));footer.flex_shrink=0;footer.column_gap=ui::px(float(s.gap));
    if(!overlay_node(o->world,o->ids,footer,o->root,4,&o->footer))return false;
    line.flex_grow=1;line.width=ui::px(0);line.min_width=ui::px(0);
    auto footer_button=[&](ecs::EcsEntity *out,int32_t order,const char *s){if(!overlay_node(o->world,o->ids,line,o->footer,order,out)||!overlay_label(o->world,o->ids,*out,&c.font.font,float(c.config->inventory_popup.font_size),s,accent)||!button(*out))return false;
        auto *alignment=get<ui::TextLayout>(o->world,*out,o->ids.text_layout);if(!alignment)return false;alignment->align=ui::TextAlign::Center;return true;};
    if(!footer_button(&o->action,0,"")||!overlay_add(o->world,o->action,o->ids.visibility,ui::Visibility{false})||!footer_button(&o->close,1,s.close))return false;
    if(!inventory_quantity_create(o->quantity,c,o->world,o->ids,o->root))return false;
    int w{},h{};return SDL_GetWindowSize(c.window.handle,&w,&h)&&layout(c,*o,w,h);
}
bool inventory_popup_validate_key(Client &c){
    if(!c.inventory_popup)return true;
    const auto key=c.inventory_popup->toggle;
    if(key==SDL_SCANCODE_UNKNOWN||key==SDL_SCANCODE_ESCAPE||key==c.snap_toggle_key||
       (c.config->console.enabled&&key==SDL_GetScancodeFromName(c.config->console.input)))return false;
    const auto &grid=c.config->inventory_popup.physical.grid;
    if(grid.present){const auto rotate=SDL_GetScancodeFromName(grid.rotate_input);if(rotate==SDL_SCANCODE_UNKNOWN||rotate==SDL_SCANCODE_ESCAPE||rotate==key)return false;
        if(grid.quantity.present){const auto quantity=SDL_GetScancodeFromName(grid.quantity.input);
            if(quantity==SDL_SCANCODE_UNKNOWN||quantity==SDL_SCANCODE_ESCAPE||quantity==rotate||quantity==key||quantity==SDL_SCANCODE_RETURN||quantity==SDL_SCANCODE_KP_ENTER)return false;}
    }
    for(auto bound:c.keys)if(bound==key)return false;
    for(auto bound:c.action_keys)if(bound==key)return false;
    for(auto bound:c.group_keys)if(bound==key)return false;
    return true;
}
void inventory_popup_destroy(Client &c){auto *o=c.inventory_popup;if(!o)return;if(o->quantity.active)SDL_StopTextInput(c.window.handle);inventory_model_destroy(o->model);inventory_grid_view_destroy(o->grid);ui::ui_tree_destroy(o->tree);ecs::ecs_destroy(o->world);inventory_vicinity_destroy(o->vicinity);free(o->pool);free(o);c.inventory_popup=nullptr;}
bool inventory_popup_open(const Client &c){return c.inventory_popup&&shown(*c.inventory_popup);}
ecs::EcsEntity inventory_popup_subject(Client &c){
    if(c.config->inventory_popup.physical.present&&c.selection.count){
        const auto target=c.selection.entries[0];const auto owner=c.match->players[c.local_player].entity;
        if(world_physical_inventory(c.match->world,target)&&inventory_model_access(*c.match,owner,target))return target;
    }
    return displayed_stock(c);
}
ecs::EcsEntity inventory_popup_inspection(const Client &c,uint64_t *revision){
    if(revision)*revision=0;
    const auto *o=c.inventory_popup;
    if(!revision||!o||!shown(*o)||!c.match||!c.config||!c.config->inventory_popup.physical.inspect.present||
       !o->model.physical||!inventory_model_live_revision(o->model,*c.match,revision))return {};
    return o->model.target;
}
bool inventory_popup_event(Client &c,const SDL_Event &e){
    auto *o=c.inventory_popup;if(!o)return false;
    bool ok=true;
    // Focus loss can prevent delivery of the old mouse-up. A new press
    // starts a new gesture and must never inherit the previous swallow bit.
    if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.button==SDL_BUTTON_LEFT)o->swallow_release=false;
    if(o->swallow_release&&e.type==SDL_EVENT_MOUSE_BUTTON_UP&&e.button.button==SDL_BUTTON_LEFT){o->swallow_release=false;return true;}
    const bool active=shown(*o);
    if(!active&&console_overlay_open(c))return false;
    if(e.type==SDL_EVENT_KEY_DOWN&&e.key.scancode==o->toggle&&!ui::ui_tree_preedit_active(o->tree)){
        if(!e.key.repeat)ok=active?close(c,*o):open(c,*o,inventory_popup_subject(c));
    }else if(!active){
        if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.button==SDL_BUTTON_LEFT&&c.hud_input.valid&&
           hud_contains(c.hud_input.layout.inventory_heading,e.button.x,e.button.y)&&inventory_popup_subject(c).generation){
            o->swallow_release=true;ok=open(c,*o,inventory_popup_subject(c));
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
bool inventory_popup_grid_point(const Client &c,InventoryGridProbe kind,uint64_t id,ui::UiPoint *out,uint64_t bag){
    auto *o=c.inventory_popup;if(!o||!shown(*o)||!out)return false;
    if(kind==InventoryGridProbe::compartments)return inventory_grid_view_scroll_point(o->grid,out);
    if(kind==InventoryGridProbe::vicinity_filter){
        if(id>=vicinity_filter_count||!compact(c,*o))return false;
        const auto *node=get<ui::ComputedNode>(o->world,o->filter_buttons[id],o->ids.computed);
        if(!node||!node->visible||!node->laid_out)return false;
        *out={node->rect.x+node->rect.width*.5f,node->rect.y+node->rect.height*.5f};return true;
    }
    if(kind==InventoryGridProbe::vicinity){
        const auto *node=get<ui::ComputedNode>(o->world,o->bag_title,o->ids.computed);
        if(!node||!node->visible||!node->laid_out)return false;
        *out={node->rect.x+node->rect.width*.5f,node->rect.y+node->rect.height*.5f};return true;
    }
    if(kind!=InventoryGridProbe::slot&&kind!=InventoryGridProbe::ground&&kind!=InventoryGridProbe::storage_item&&kind!=InventoryGridProbe::storage_header&&kind!=InventoryGridProbe::corpse_slot)return inventory_grid_view_point(o->grid,kind==InventoryGridProbe::stack||kind==InventoryGridProbe::instance,kind==InventoryGridProbe::instance,id,out,bag);
    for(uint32_t i=0;i<o->pool_count;++i){
        const auto entity=o->pool[i].entity;const auto *row=bound_row(*o,entity);
        if(!row)continue;
        if(kind==InventoryGridProbe::slot){if(row->key.kind!=InventoryRowKind::slot||row->slot!=id)continue;}
        else if(kind==InventoryGridProbe::storage_item){if(row->key.kind!=InventoryRowKind::storage_item||row->identity!=id)continue;}
        else if(kind==InventoryGridProbe::corpse_slot){if(row->key.kind!=InventoryRowKind::corpse_slot||row->container_identity!=bag||row->slot!=id)continue;}
        else if(kind==InventoryGridProbe::storage_header){if(row->key.kind!=InventoryRowKind::storage_header||row->identity!=id)continue;}
        else if((row->key.kind!=InventoryRowKind::ground_item&&row->key.kind!=InventoryRowKind::ground_stack)||row->identity!=id)continue;
        const auto *node=get<ui::ComputedNode>(o->world,entity,o->ids.computed);
        if(!node||!node->visible||!node->laid_out)return false;
        const float x0=fmaxf(node->rect.x,node->clip.x),y0=fmaxf(node->rect.y,node->clip.y);
        const float x1=fminf(node->rect.x+node->rect.width,node->clip.x+node->clip.width),y1=fminf(node->rect.y+node->rect.height,node->clip.y+node->clip.height);
        if(!(x1>x0&&y1>y0))return false;
        *out={(x0+x1)*.5f,(y0+y1)*.5f};return true;
    }
    return false;
}
// Actual local fixture: the same retained UI, SDL event adapter and
// authoritative inventory APIs as gameplay. Only selected test data differs.
static bool grid_scroll_smoke(Client &c,const char *capture_path){
#define GRID_CHECK(x) do{if(!(x)){fprintf(stderr,"Inventory scrollbar smoke line %d: %s (%s)\n",__LINE__,#x,c.status);return false;}}while(0)
    GRID_CHECK(c.inventory_popup&&c.content->storage_grid_profile&&draw(&c,nullptr));
    auto &o=*c.inventory_popup;auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);
    const auto owner=m.players[c.local_player].entity,hq=local_headquarters(c);
    ecs::EcsEntity actor{},empty{};
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &){
        if(a.owner==owner&&prefab_physical_inventory(*c.content->actors[a.definition])){
            if(!actor.generation)actor=e;else if(!empty.generation)empty=e;
        }
    });
    GRID_CHECK(actor.generation&&empty.generation&&hq.generation);
    auto key=[&](SDL_Scancode code){SDL_Event event{};event.type=SDL_EVENT_KEY_DOWN;event.key.scancode=code;return client_input_event(c,event);};
    auto pointer=[&](uint32_t type,ui::UiPoint point){SDL_Event e{};e.type=type;
        if(type==SDL_EVENT_MOUSE_MOTION){e.motion.x=point.x;e.motion.y=point.y;}
        else{e.button.button=SDL_BUTTON_LEFT;e.button.x=point.x;e.button.y=point.y;}
        return client_input_event(c,e)&&!c.failed;};
    select_one(c,actor,false);GRID_CHECK(draw(&c,nullptr)&&key(o.toggle)&&inventory_popup_open(c)&&draw(&c,nullptr)&&o.model.target==actor&&o.model.physical);
    const auto rail=inventory_grid_view_scrollbar(o.grid);GRID_CHECK(rail.generation);
    const auto *bar=get<ui::Scrollbar>(o.world,rail,o.ids.scrollbar);GRID_CHECK(bar);
    const auto target=bar->target;
    auto computed=[&](ecs::EcsEntity e){return get<ui::ComputedNode>(o.world,e,o.ids.computed);};
    GRID_CHECK(computed(rail)&&!computed(rail)->visible);
    // Equip authored instances from the real headquarters; place the
    // non-container item into a real compartment before scrolling.
    ItemInstanceView items[4]{};uint32_t count{};GRID_CHECK(inventory_read_instances(stock,owner,hq,items,4,&count)&&count==4);
    ItemInstanceView bags[3]{},loose{};uint32_t bag_count=0;
    for(const auto &item:items){
        bool equipped=false;
        for(uint32_t slot=0;slot<o.model.slot_count&&!equipped;++slot)
            for(uint32_t i=0;i<o.model.slots[slot].allowed_count&&!equipped;++i)
                if(o.model.slots[slot].allowed[i]==item.resource)
                    equipped=match_equip_item_instance(&m,owner,actor,world_identity(m.world,item.entity),slot)==INVENTORY_OK;
        GRID_CHECK(equipped);
        ItemInstanceView current{};GRID_CHECK(inventory_instance_view(stock,item.entity,&current)&&current.container==actor);
        if(prefab_storage_grid(*c.content->resources[item.resource])){GRID_CHECK(bag_count<3);bags[bag_count++]=current;}
        else{GRID_CHECK(!loose.entity.generation);loose=current;}
    }
    GRID_CHECK(bag_count==3&&loose.entity.generation);
    const auto packed=world_identity(m.world,bags[0].entity),loose_id=world_identity(m.world,loose.entity);
    uint64_t body_revision{},before_bag{};
    GRID_CHECK(inventory_read_revision(stock,owner,actor,&body_revision)&&inventory_read_revision(stock,owner,bags[0].entity,&before_bag)&&
        match_grid_stow_instance(&m,owner,actor,packed,loose.slot,{body_revision,before_bag},loose_id,{0,0,false})==INVENTORY_OK);
    GRID_CHECK(draw(&c,nullptr)&&inventory_integrity(stock)&&inventory_read_revision(stock,owner,actor,&body_revision));
    ItemInstanceView mounted[4]{};uint64_t bag_revision[3]{};
    for(uint32_t i=0;i<count;++i)GRID_CHECK(inventory_instance_view(stock,items[i].entity,mounted+i));
    for(uint32_t i=0;i<bag_count;++i)GRID_CHECK(inventory_read_revision(stock,owner,bags[i].entity,bag_revision+i));
    InventoryGridEntryView stored{};uint32_t stored_count{};
    GRID_CHECK(inventory_grid_read(stock,owner,bags[0].entity,&stored,1,&stored_count)&&stored_count==1&&stored.instance&&stored.identity==loose_id);
    const auto selected_item=o.item,selected_slot=o.slot;
    const auto unchanged=[&](){uint64_t revision{};if(!inventory_read_revision(stock,owner,actor,&revision)||revision!=body_revision)return false;
        for(uint32_t i=0;i<count;++i){ItemInstanceView current{};
            if(!inventory_instance_view(stock,items[i].entity,&current)||current.container!=mounted[i].container||
               current.slot!=mounted[i].slot||current.durability!=mounted[i].durability||current.maximum!=mounted[i].maximum)return false;}
        for(uint32_t i=0;i<bag_count;++i)if(!inventory_read_revision(stock,owner,bags[i].entity,&revision)||revision!=bag_revision[i])return false;
        InventoryGridEntryView current{};uint32_t n{};
        return inventory_grid_read(stock,owner,bags[0].entity,&current,1,&n)&&n==1&&current.instance&&current.identity==stored.identity&&
            current.placement.x==stored.placement.x&&current.placement.y==stored.placement.y&&current.placement.rotated==stored.placement.rotated&&
            current.durability==stored.durability&&current.amount.quantity==stored.amount.quantity&&
            o.item==selected_item&&o.slot==selected_slot&&inventory_integrity(stock)&&!ui::ui_tree_drag_view(o.tree).source.entity.generation;
    };
    uint32_t tail=0;for(uint32_t i=1;i<bag_count;++i)if(bags[i].slot>bags[tail].slot)tail=i;
    const auto tail_id=world_identity(m.world,bags[tail].entity);StorageGrid tail_grid{};
    GRID_CHECK(inventory_grid_layout(stock,owner,bags[tail].entity,&tail_grid));
    const auto tail_visible=[&](){ui::UiPoint p{};return inventory_grid_view_point(o.grid,false,false,uint64_t(tail_grid.width)*tail_grid.height-1,&p,tail_id);};
    auto exercise=[&](){
        const auto *r=computed(rail),*t=computed(target);if(!r||!t||!r->visible||!t->visible||
            r->rect.x+0.001f<t->rect.x+t->rect.width||fabsf(r->content.height-t->content.height)>.01f||t->max_scroll.y<=0||t->scroll.y!=0)return false;
        const float h=r->content.height,maximum=t->max_scroll.y;
        const float thumb=float(fmin(h,fmax(bar->min_thumb,double(h)*t->content.height/(double(t->content.height)+maximum))));
        if(!(h>thumb))return false;
        const ui::UiPoint start{r->content.x+r->content.width*.5f,r->content.y+thumb*.5f},end{start.x,r->content.y+h+1};
        if(!pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,start)||computed(target)->scroll.y!=0||
           !pointer(SDL_EVENT_MOUSE_MOTION,end)||computed(target)->scroll.y!=maximum||
           !pointer(SDL_EVENT_MOUSE_BUTTON_UP,end)||computed(target)->scroll.y!=maximum||
           ui::ui_tree_focused(o.tree)!=rail||!tail_visible()||!unchanged())return false;
        // Actual keyboard and wheel routes, using the same single offset.
        if(!key(SDL_SCANCODE_HOME)||computed(target)->scroll.y!=0||!key(SDL_SCANCODE_END)||computed(target)->scroll.y!=maximum||
           !key(SDL_SCANCODE_HOME)||computed(target)->scroll.y!=0)return false;
        SDL_Event wheel{};wheel.type=SDL_EVENT_MOUSE_WHEEL;wheel.wheel.mouse_x=start.x;wheel.wheel.mouse_y=start.y;wheel.wheel.y=-1;
        if(!client_input_event(c,wheel)||computed(target)->scroll.y<=0||!key(SDL_SCANCODE_HOME)||computed(target)->scroll.y!=0||
           !unchanged())return false;
        printf("Inventory ECS scrollbar: %dx%d range=%.1f, actual SDL drag/Home/End/wheel, no ledger mutation PASS\n",c.w,c.h,maximum);
        return true;
    };
    GRID_CHECK(exercise()&&draw(&c,nullptr));
    if(capture_path)GRID_CHECK(capture(c,capture_path));
    GRID_CHECK(key(o.toggle)&&!inventory_popup_open(c)&&SDL_SetWindowSize(c.window.handle,client_min_window_width,client_min_window_height)&&
        SDL_SyncWindow(c.window.handle)&&draw(&c,nullptr)&&key(o.toggle)&&inventory_popup_open(c)&&draw(&c,nullptr)&&exercise());
    if(capture_path){char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-small.bmp",capture_path);GRID_CHECK(n>0&&size_t(n)<sizeof(path)&&capture(c,path));}
    // Genuine item drag after interacting with the rail still commits only
    // the intended cell placement; exact unique identity remains intact.
    ui::UiPoint from{},to{};
    GRID_CHECK(inventory_grid_view_point(o.grid,true,true,loose_id,&from,packed)&&
        inventory_grid_view_point(o.grid,false,false,2,&to,packed)&&
        pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,from)&&pointer(SDL_EVENT_MOUSE_MOTION,to)&&
        ui::ui_tree_drag_view(o.tree).dragging&&pointer(SDL_EVENT_MOUSE_BUTTON_UP,to));
    InventoryGridEntryView moved{};uint32_t moved_count{};
    GRID_CHECK(inventory_grid_read(stock,owner,bags[0].entity,&moved,1,&moved_count)&&moved_count==1&&moved.identity==loose_id&&
        moved.placement.x==2&&moved.placement.y==0&&moved.instance&&moved.durability==stored.durability&&inventory_integrity(stock));
    puts("Inventory ECS scrollbar: real item drag after scroll preserves identity and commits only target cell PASS");
    GRID_CHECK(key(o.toggle)&&!inventory_popup_open(c));select_one(c,empty,false);
    GRID_CHECK(draw(&c,nullptr)&&key(o.toggle)&&inventory_popup_open(c)&&draw(&c,nullptr)&&o.model.target==empty&&
        !computed(rail)->visible&&inventory_integrity(stock)&&key(o.toggle)&&!inventory_popup_open(c));
#undef GRID_CHECK
    return true;
}
bool inventory_popup_smoke(Client &c,const char *capture_path){
    if(c.content->storage_grid_profile)return grid_scroll_smoke(c,capture_path);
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
            for(uint32_t i=0;i<o.pool_count;++i){const auto row=o.pool[i].entity;const auto *b=get<ui::VirtualRow>(o.world,row,o.ids.virtual_row);
                if(b&&b->owner==list&&b->revision==(equipment?o.model.revision:o.vicinity.revision)&&b->item!=UINT32_MAX){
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
    CHECK(SDL_SetWindowSize(c.window.handle,client_min_window_width,client_min_window_height)&&SDL_SyncWindow(c.window.handle)&&draw(&c,nullptr));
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
        for(uint32_t i=0;i<o.pool_count;++i){const auto e=o.pool[i].entity;const auto *row=bound_row(o,e);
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
    if(o.quantity.root.generation){
        // The optional dialog is actually authored and rendered here. This
        // legacy fixture deliberately grants no physical grid transfer;
        // it tests preview/cancel routes with a real current stock amount.
        InventoryGridQuantity request{};request.maximum=held_before;
        const auto limit=request.maximum;CHECK(limit&&inventory_quantity_open(o.quantity,c,o.world,o.ids,o.tree,request)&&
          layout(c,o,c.w,c.h)&&ui::ui_tree_focus(o.tree,o.quantity.field)==ui::TREE_OK);
        const auto rows_before=after_drag.units;
        SDL_Event edit{};edit.type=SDL_EVENT_TEXT_EDITING;edit.edit.text="2";edit.edit.start=0;edit.edit.length=1;
        CHECK(client_input_event(c,edit)&&o.quantity.active&&ui::ui_tree_preedit_active(o.tree)&&!strcmp(o.quantity.digits,"1")&&draw(&c,nullptr));
        if(capture_path){char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-quantity-ime.bmp",capture_path);
            CHECK(n>0&&size_t(n)<sizeof(path)&&capture(c,path));}
        CHECK(key(SDL_SCANCODE_RETURN)&&o.quantity.active&&ui::ui_tree_preedit_active(o.tree));
        CHECK(hit(o.quantity.confirm)&&o.quantity.active&&!ui::ui_tree_preedit_active(o.tree));
        CHECK(client_input_event(c,edit)&&ui::ui_tree_preedit_active(o.tree)&&key(SDL_SCANCODE_ESCAPE)&&o.quantity.active&&
            !ui::ui_tree_preedit_active(o.tree));
        CHECK(client_input_event(c,edit)&&ui::ui_tree_preedit_active(o.tree));
        SDL_Event commit{};commit.type=SDL_EVENT_TEXT_INPUT;commit.text.text="1";
        CHECK(client_input_event(c,commit)&&o.quantity.active&&!ui::ui_tree_preedit_active(o.tree)&&!strcmp(o.quantity.digits,"1")&&
            key(SDL_SCANCODE_ESCAPE)&&!o.quantity.active&&inventory_popup_open(c));
        CHECK(inventory_totals(stock,actor,&after_drag)&&after_drag.units==rows_before&&inventory_integrity(stock));
        puts("Inventory quantity: actual SDL preedit, Enter and first Confirm click suppressed, commit/cancel and ledger unchanged PASS (legacy dialog fixture)");
    }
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
