#include "client/ui/inventory_quantity_popup.hpp"
#include "client/ui/overlay_tree.hpp"
#include "client/app/state.hpp"
#include "client/app/util.hpp"
#include <stdio.h>
namespace veingine::examples::veinbash::client {
namespace {
template<typename T>T *get(ecs::EcsWorld *w,ecs::EcsEntity e,ecs::EcsComponent id){return static_cast<T *>(ecs::ecs_get(w,e,id));}
bool clicked(ecs::EcsWorld *w,ecs::EcsEntity e,const ui::UiComponents &ids){
    const auto *state=get<ui::Interaction>(w,e,ids.interaction);return state&&state->clicked;
}
bool exact_amount(const char *digits,uint64_t maximum,uint64_t *out){
    if(!digits||!*digits||!out)return false;
    uint64_t n=0;
    for(const char *p=digits;*p;++p){
        if(*p<'0'||*p>'9')return false;
        const auto digit=uint64_t(*p-'0');
        if(n>(UINT64_MAX-digit)/10)return false;
        n=n*10+digit;
    }
    if(!n||n>maximum)return false;
    *out=n;return true;
}
}
bool inventory_quantity_create(InventoryQuantityPopup &q,Client &c,ecs::EcsWorld *w,const ui::UiComponents &ids,ecs::EcsEntity parent){
    const auto &s=c.config->inventory_popup;const auto &style=s.physical.grid.quantity;
    if(!style.present)return true;
    const auto &p=c.config->colors;const auto panel=color(p.ui_panel),accent=color(p.ui_accent),ink=color(p.ui_text);
    ui::Node root{};root.position_type=ui::PositionType::Absolute;root.flex_direction=ui::FlexDirection::Column;
    root.padding=ui::all(ui::px(float(s.padding)));root.row_gap=ui::px(float(s.gap));
    root.overflow_x=root.overflow_y=ui::Overflow::Clip;
    const auto *atlas=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    if(!atlas||!overlay_node(w,ids,root,parent,5,&q.root)||!overlay_add(w,q.root,ids.popup,ui::Popup{false,true,true,true})||
       !overlay_add(w,q.root,ids.background,ui::BackgroundColor{panel})||!overlay_add(w,q.root,ids.frame,hud_frame_style(atlas->id,c.config->hud_art,float(s.frame_border))))return false;
    ui::Node row{};row.height=ui::px(float(s.row_height));row.flex_shrink=0;row.overflow_x=ui::Overflow::Clip;
    if(!overlay_node(w,ids,row,q.root,0,&q.heading)||!overlay_label(w,ids,q.heading,&c.font.font,float(s.font_size),q.title,accent))return false;
    row.padding=ui::all(ui::px(float(s.gap)));row.border=ui::all(ui::px(1));
    const ui::TextFont font{&c.font.font,float(s.font_size)};
    if(!overlay_node(w,ids,row,q.root,1,&q.field)||!overlay_add(w,q.field,ids.text_field,ui::TextField{q.digits,sizeof(q.digits)})||
       ecs::ecs_set(w,q.field,ids.text_font,&font)!=ecs::ECS_OK||!overlay_add(w,q.field,ids.text_color,ui::TextColor{ink})||
       !overlay_add(w,q.field,ids.background,ui::BackgroundColor{color(p.clear)})||
       !overlay_add(w,q.field,ids.border,ui::BorderColor{accent})||
       !overlay_add(w,q.field,ids.text_field_style,ui::TextFieldStyle{accent,ink,color(p.ui_muted),1}))return false;
        ui::Node message{};message.height=ui::px(float(s.row_height));message.flex_shrink=0;message.overflow_x=ui::Overflow::Clip;
    if(!overlay_node(w,ids,message,q.root,2,&q.error)||!overlay_label(w,ids,q.error,&c.font.font,float(s.font_size),"",color(p.ui_warning)))return false;
    ui::Node footer{};footer.flex_direction=ui::FlexDirection::Row;footer.height=ui::px(float(s.row_height));footer.column_gap=ui::px(float(s.gap));footer.flex_shrink=0;
    ecs::EcsEntity parent_row{};if(!overlay_node(w,ids,footer,q.root,3,&parent_row))return false;
    row.flex_grow=1;row.width=ui::px(0);row.min_width=ui::px(0);
    const auto button=[&](ecs::EcsEntity *out,int32_t order,const char *label){
        if(!overlay_node(w,ids,row,parent_row,order,out)||!overlay_label(w,ids,*out,&c.font.font,float(s.font_size),label,accent)||
           !overlay_add(w,*out,ids.interaction,ui::Interaction{})||!overlay_add(w,*out,ids.focus,ui::FocusTarget{})||
           !overlay_add(w,*out,ids.border,ui::BorderColor{accent}))return false;
        auto *text=get<ui::TextLayout>(w,*out,ids.text_layout);if(!text)return false;text->align=ui::TextAlign::Center;return true;
    };
    return button(&q.confirm,0,style.confirm)&&button(&q.cancel,1,style.cancel);
}
bool inventory_quantity_layout(InventoryQuantityPopup &q,const Client &c,ecs::EcsWorld *w,const ui::UiComponents &ids,float width,float height){
    if(!q.root.generation)return true;
    auto *node=get<ui::Node>(w,q.root,ids.node);if(!node)return false;
    const auto &s=c.config->inventory_popup;
    const float inset=float(s.padding);
    const float panel_width=fminf(float(s.physical.grid.quantity.width),width-2*inset);
    const float panel_height=float(4*s.row_height+3*s.gap)+2*inset;
    if(panel_width<=0||panel_height>height-2*inset)return !q.active;
    node->width=ui::px(panel_width);node->height=ui::px(panel_height);
    node->left=ui::px((width-2*inset-panel_width)*.5f);node->top=ui::px((height-2*inset-panel_height)*.5f);return true;
}
bool inventory_quantity_open(InventoryQuantityPopup &q,Client &c,ecs::EcsWorld *w,const ui::UiComponents &ids,ui::UiTree *tree,const InventoryGridQuantity &request){
    if(!q.root.generation||q.active||!request.maximum)return false;
    const auto &style=c.config->inventory_popup.physical.grid.quantity;
    q.request=request;snprintf(q.digits,sizeof(q.digits),"1");
    snprintf(q.title,sizeof(q.title),"%s (1 - %llu)",style.title,(unsigned long long)request.maximum);
    auto *text=get<ui::Text>(w,q.heading,ids.text);auto *field=get<ui::TextField>(w,q.field,ids.text_field);
    auto *error=get<ui::Text>(w,q.error,ids.text);if(!text||!field||!error)return false;
    *error={"",0};*text={q.title,strlen(q.title)};field->edit={1,0,0};
    if(ui::ui_tree_popup_open(tree,q.root)!=ui::TREE_OK)return false;
    if(!SDL_StartTextInput(c.window.handle)){ui::ui_tree_popup_close(tree,q.root);return false;}
    q.active=true;return true;
}
bool inventory_quantity_close(InventoryQuantityPopup &q,Client &c,ui::UiTree *tree,bool already_closed){
    q.held=false;
    if(!q.active)return true;
    q.active=false;q.request={};SDL_StopTextInput(c.window.handle);
    return already_closed||ui::ui_tree_popup_close(tree,q.root)==ui::TREE_OK;
}
bool inventory_quantity_result(InventoryQuantityPopup &q,Client &c,const InventoryModel &m,ecs::EcsWorld *w,const ui::UiComponents &ids,
        ui::UiTree *tree,const ui::UiTreeRoute &route,InventoryStatus *out,bool *submitted){
    if(!out||!submitted||!q.active)return false;
    *submitted=false;
    if(route.closed_popup==q.root)return inventory_quantity_close(q,c,tree,true);
    if(clicked(w,q.cancel,ids))return inventory_quantity_close(q,c,tree);
    const auto *field=get<ui::TextField>(w,q.field,ids.text_field);auto *error=get<ui::Text>(w,q.error,ids.text);if(!field||!error)return false;
    if(field->changed)*error={"",0};
    if(!field->submitted&&!clicked(w,q.confirm,ids))return true;
    uint64_t amount{};if(!exact_amount(q.digits,q.request.maximum,&amount)){
        const auto *message=c.config->inventory_popup.physical.grid.quantity.invalid;*error={message,strlen(message)};
        return true;
    }
    *out=inventory_grid_quantity_execute(c,m,q.request,amount,InventoryGridMode::commit);
    *submitted=true;return inventory_quantity_close(q,c,tree);
}
}
