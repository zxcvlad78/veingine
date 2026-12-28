#include "ui_input.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/app/save_slots.hpp"
#include "client/app/world_runtime.hpp"
#include "client/ui/console_overlay_internal.hpp"
#include "client/ui/overlay_tree.hpp"
#include "client/diagnostics/debug_panel.hpp"
#include "client/app/util.hpp"
#include "client/app/runtime.hpp"
#include "client/render/render.hpp"
#include "veingine/ui/tree.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::client {

namespace {
bool probe(void *opaque,char *out,size_t cap){
    auto &c=*static_cast<Client *>(opaque);
    const int n=snprintf(out,cap,"%s",c.status);
    return n>=0&&size_t(n)<cap;
}
template<typename T>bool add(ConsoleOverlay &o,ecs::EcsEntity e,ecs::EcsComponent id,const T &value){
    return overlay_add(o.world,e,id,value);
}
bool node(ConsoleOverlay &o,ui::Node n,ecs::EcsEntity parent,int32_t order,ecs::EcsEntity *out){
    return overlay_node(o.world,o.ids,n,parent,order,out);
}
bool label(ConsoleOverlay &o,Client &c,ecs::EcsEntity e,const char *text,ui::UiColor color){
    return overlay_label(o.world,o.ids,e,&c.font.font,float(o.settings.font_size),text,color);
}
bool request_debug(void *context,const void *,char *,size_t){
    auto &o=*static_cast<ConsoleOverlay *>(context);o.debug_requested=true;return true;
}
const ui::Popup *popup(const ConsoleOverlay &o){
    return o.world&&o.popup.generation?static_cast<const ui::Popup *>(ecs::ecs_get_const(o.world,o.popup,o.ids.popup)):nullptr;
}
using console_detail::get;
// The model owns the log ring, VirtualList owns its logical binding, and
// ScrollPosition is the only viewport offset. No mirror of the old index.
bool refresh_layout(ConsoleOverlay &o,int width,int height,bool force=false,bool follow=false){
    if(width<=0||height<=0)return false;
    auto *list=get<ui::VirtualList>(o,o.list,o.ids.virtual_list);
    auto *scroll=get<ui::ScrollPosition>(o,o.list,o.ids.scroll);
    const auto *old=get<ui::ComputedNode>(o,o.list,o.ids.computed);
    if(!list||!scroll||!old)return false;
    const auto window=console_model_window(o.model);
    const bool changed=list->revision!=window.next||list->item_count!=window.count;
    const bool resized=width!=o.width||height!=o.height;
    if(!force&&!follow&&!changed&&!resized)return true;
    const double pitch=double(list->row_height)+list->row_gap;
    const bool bottom=!list->item_count||(old->laid_out&&scroll->y>=old->max_scroll.y);
    // Keep an inspected row anchored when older ring entries are retired.
    // The core clamps the requested offset against actual computed geometry.
    if(follow||((changed||resized)&&bottom))scroll->y=float(double(window.count)*pitch);
    else if(changed){
        const auto first=window.next-window.count,previous=list->revision-list->item_count;
        if(first<previous)return false;
        scroll->y=float(fmax(0.,double(scroll->y)-double(first-previous)*pitch));
    }
    list->item_count=window.count;list->revision=window.next;
    if(ui::ui_tree_layout(o.tree,o.world,o.ids,{0,0,float(width),float(height)})!=ui::TREE_OK)return false;
    o.width=width;o.height=height;
    // The row height is authored; the text spans borrow immutable ring
    // storage until a model revision/rebind, with no row-string copies.
    for(uint32_t i=0;i<o.settings.scrollback_rows;++i){
        const auto *binding=get<ui::VirtualRow>(o,o.rows[i],o.ids.virtual_row);
        if(!binding)return false;
        if(!binding->changed)continue;
        auto *text=get<ui::Text>(o,o.rows[i],o.ids.text);
        if(!text)return false;
        const char *row=binding->owner==o.list&&binding->revision==window.next&&binding->item<window.count?
            console_model_row(o.model,window.count-1-binding->item):nullptr;
        *text={row?row:"",row?strlen(row):0};
    }
    return true;
}
ui::TextField *line_field(ConsoleOverlay &o){
    return static_cast<ui::TextField *>(ecs::ecs_get(o.world,o.field,o.ids.text_field));
}
bool reset_edit(ConsoleOverlay &o,bool end){
    auto *field=line_field(o);
    if(!field||ui::ui_tree_focus(o.tree,o.field)!=ui::TREE_OK)return false;
    if(end)field->edit={};
    return true;
}
void finish_close(Client &c,ConsoleOverlay &o){
    SDL_StopTextInput(c.window.handle);
    o.suppress_toggle_text=false;
    o.input={};o.input.mouse={-1,-1};
    c.dragging=c.minimap_drag=false;c.hud_input.valid=false;
    SDL_GetMouseState(&c.mx,&c.my);
    if(SDL_GetWindowFlags(c.window.handle)&SDL_WINDOW_MOUSE_FOCUS)SDL_HideCursor();else SDL_ShowCursor();
}
bool close(Client &c,ConsoleOverlay &o){
    if(ui::ui_tree_popup_close(o.tree,o.popup)!=ui::TREE_OK)return false;
    finish_close(c,o);return true;
}
bool open(Client &c,ConsoleOverlay &o){
    int w{},h{};if(!SDL_GetWindowSize(c.window.handle,&w,&h)||!refresh_layout(o,w,h))return false;
    if(ui::ui_tree_popup_open(o.tree,o.popup)!=ui::TREE_OK||
       !refresh_layout(o,w,h,true)||
       ui::ui_tree_focus(o.tree,o.field)!=ui::TREE_OK||!reset_edit(o,true))return false;
    ui::UiTextInputArea area{};
    if(!SDL_StartTextInput(c.window.handle)||!ui::ui_tree_text_input_area(o.tree,&area)||
       !ui_apply_text_area(c.window.handle,area)){close(c,o);return false;}
    c.dragging=c.minimap_drag=false;c.hud_input.valid=false;
    c.mx=c.my=-1;SDL_ShowCursor();
    o.input={};o.input.mouse={-1,-1};o.suppress_toggle_text=o.toggle==SDL_SCANCODE_GRAVE;return true;
}
bool switch_debug(Client &c,ConsoleOverlay &o){
    if(!close(c,o)||!debug_panel_switch(o.debug,o.tree,{0,0,float(o.width),float(o.height)}))return false;
    o.debug_pointer=false;
    if(debug_panel_visible(o.debug)){
        SDL_GetMouseState(&o.input.mouse.x,&o.input.mouse.y);
        ui::UiTreeRoute route{};
        if(ui::ui_tree_interact(o.tree,o.input,&route)!=ui::TREE_OK)return false;
        o.debug_pointer=route.pointer_consumed;
        if(o.debug_pointer){c.mx=c.my=-1;SDL_ShowCursor();}
    }
    return true;
}
bool apply_line_edit(Client &c,ConsoleOverlay &o,bool *follow){
    const auto *field=line_field(o);if(!field)return false;
    if(field->changed)console_model_changed(o.model);
    if(field->submitted){
        *follow=true;
        if(!console_model_submit(o.model))return false;
        ui::ui_text_history_reset(o.edit_history); // never undo a submitted command
        if(o.debug_requested){
            o.debug_requested=false;
            return switch_debug(c,o);
        }
        return reset_edit(o,true);
    }
    return true;
}

bool route_event(Client &c,ConsoleOverlay &o,const SDL_Event &e,bool *consumed){
    const bool active=console_overlay_open(c);*consumed=active;
    int w{},h{};if(!SDL_GetWindowSize(c.window.handle,&w,&h)||w<=0||h<=0)return true;
    if(!refresh_layout(o,w,h))return false;
    const bool composing=ui::ui_tree_preedit_active(o.tree);
    const auto focus_before=ui::ui_tree_focused(o.tree);
    auto in=o.input;in.left_pressed=in.left_released=false;in.wheel_y=0;in.keys_pressed=0;in.text=nullptr;in.text_bytes=0;in.preedit={};in.cancel_preedit=false;
    if(e.type==SDL_EVENT_MOUSE_MOTION)in.mouse={e.motion.x,e.motion.y};
    else if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN||e.type==SDL_EVENT_MOUSE_BUTTON_UP){
        in.mouse={e.button.x,e.button.y};
        if(e.button.button==SDL_BUTTON_LEFT){
            in.left_down=e.type==SDL_EVENT_MOUSE_BUTTON_DOWN;in.left_pressed=in.left_down;in.left_released=!in.left_down;
        }
    }else if(e.type==SDL_EVENT_MOUSE_WHEEL){
        in.mouse={e.wheel.mouse_x,e.wheel.mouse_y};
        in.wheel_y=e.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-e.wheel.y:e.wheel.y;
    }else if(e.type==SDL_EVENT_KEY_DOWN){
        o.suppress_toggle_text=false;
        const uint32_t local_history=o.edit_history?uint32_t(ui::UI_UNDO|ui::UI_REDO):0;
        const uint32_t rail_keys=active&&focus_before==o.rail?uint32_t(ui::UI_UP|ui::UI_DOWN|ui::UI_TAB):0;
        ui_keyboard(in,e.key,ui::UI_LEFT|ui::UI_RIGHT|ui::UI_HOME|ui::UI_END|
                    ui::UI_BACKSPACE|ui::UI_DELETE|ui::UI_ENTER|ui::UI_ESCAPE|local_history|rail_keys);
    }else if(e.type==SDL_EVENT_TEXT_INPUT){
        if(!e.text.text)return true;
        if(o.suppress_toggle_text&&strcmp(e.text.text,"`")==0){o.suppress_toggle_text=false;return true;}
        o.suppress_toggle_text=false;
        ui_text_event(in,e);
    }else if(e.type==SDL_EVENT_TEXT_EDITING){
        o.suppress_toggle_text=false;ui_text_event(in,e);
    }else if(e.type==SDL_EVENT_WINDOW_FOCUS_LOST){
        if(active)return close(c,o);
        in.left_down=false;in.left_released=true;in.mouse={-1,-1};
    }else return true;
    ui::UiTreeRoute route{};
    if(ui::ui_tree_interact(o.tree,in,&route)!=ui::TREE_OK)return false;
    if(route.closed_popup==o.popup){finish_close(c,o);return true;}
    // Scroll/seek invalidates the tree. Rebind before querying focus or
    // delivering a second reducer; the stale tree cannot be focused.
    if(route.layout_required&&!refresh_layout(o,w,h,true))return false;
    o.input.mouse=in.mouse;o.input.left_down=in.left_down;
    if(!active){
        const bool pointer=e.type==SDL_EVENT_MOUSE_MOTION||e.type==SDL_EVENT_MOUSE_BUTTON_DOWN||e.type==SDL_EVENT_MOUSE_BUTTON_UP;
        *consumed=pointer?route.pointer_consumed:e.type==SDL_EVENT_MOUSE_WHEEL?route.wheel_consumed:route.keyboard_consumed;
        bool closed{};if(!debug_panel_interact(o.debug,o.tree,&closed))return false;
        if(closed||!debug_panel_visible(o.debug)){
            o.debug_pointer=false;c.dragging=c.minimap_drag=false;c.hud_input.valid=false;SDL_GetMouseState(&c.mx,&c.my);SDL_HideCursor();*consumed=true;
        }else if(pointer){
            o.debug_pointer=*consumed;
            if(*consumed){c.dragging=c.minimap_drag=false;c.mx=c.my=-1;SDL_ShowCursor();}
            else SDL_HideCursor();
        }
        return true;
    }
    // The retained TextField is the sole editor of ConsoleModel's buffer.
    // Completion/history commands are only available outside composition.
    const auto focus=ui::ui_tree_focused(o.tree);
    if(focus!=o.field&&focus!=o.rail&&!reset_edit(o,false))return false;
    if(!composing&&focus_before==o.field&&ui::ui_tree_focused(o.tree)==o.field&&e.type==SDL_EVENT_KEY_DOWN){
        bool changed=false;
        if(e.key.scancode==SDL_SCANCODE_TAB)changed=console_model_complete(o.model);
        else if(e.key.scancode==SDL_SCANCODE_UP||e.key.scancode==SDL_SCANCODE_DOWN)
            changed=console_model_history(o.model,e.key.scancode==SDL_SCANCODE_UP);
        if(changed){ui::ui_text_history_reset(o.edit_history);if(!reset_edit(o,true))return false;}
    }
    bool follow=false;
    if(ui::ui_tree_focused(o.tree)==o.field&&!apply_line_edit(c,o,&follow))return false;
    if(!refresh_layout(o,w,h,false,follow))return false;
    if(console_overlay_open(c)){
        ui::UiTextInputArea area{};
        if(!ui_sync_text_input(c.window.handle,ui::ui_tree_focused(o.tree)==o.field,composing,ui::ui_tree_preedit_active(o.tree),in,
            ui::ui_tree_text_input_area(o.tree,&area)?&area:nullptr))return false;
    }
    return true;
}
}
bool console_overlay_create(Client &c){
    const auto *config=client_config(c.assets);
    if(!config)return false;
    if(!config->console.enabled)return true;
    auto *o=static_cast<ConsoleOverlay *>(calloc(1,sizeof(ConsoleOverlay)));if(!o)return false;c.console=o;
    o->settings=config->console;
    auto &s=o->settings;
    const auto panel=color(config->colors.ui_panel,s.panel_alpha),ink=color(config->colors.ui_text),accent=color(config->colors.ui_accent),muted=color(config->colors.ui_muted);
    o->toggle=SDL_GetScancodeFromName(s.input);
    if(o->toggle==SDL_SCANCODE_UNKNOWN||o->toggle==SDL_SCANCODE_ESCAPE){status(c,"Invalid console toggle");return false;}
    o->model=console_model_create(s,probe,&c);if(!o->model)return false;
    if(s.edit_history_records){o->edit_history=ui::ui_text_history_create(s.edit_history_records,s.edit_history_bytes);if(!o->edit_history)return false;}
    if(!console_assets_register(c.assets,o->model)){status(c,"Console custom command rejected");return false;}
    if(c.save_directory&&c.authority_fingerprint&&
       (!console_model_register_local(o->model,"save","Create a local save; slot=name",client_save_named,&c,&save_slot_schema)||
        !console_model_register_local(o->model,"save_overwrite","Explicitly replace a local save; slot=name",client_overwrite_named,&c,&save_slot_schema)))return false;
    const uint32_t nodes=s.scrollback_rows+7+(s.debug.enabled?debug_panel_nodes:0);
    o->world=ecs::ecs_create({nodes,ui::ui_component_count(),8});
    o->tree=ui::ui_tree_create({nodes,1,float(s.row_height+s.gap),console_model_line_capacity(o->model)});
    o->rows=static_cast<ecs::EcsEntity *>(calloc(s.scrollback_rows,sizeof(ecs::EcsEntity)));
    if(!o->world||!o->tree||!o->rows||ui::ui_register_components(o->world,&o->ids)!=ecs::ECS_OK){status(c,"Console ECS allocation failed");return false;}
    ui::Node root{};root.width=ui::percent(100);root.height=ui::percent(float(s.height_percent));root.position_type=ui::PositionType::Absolute;
    root.left=root.top=ui::px(0);root.flex_direction=ui::FlexDirection::Column;root.row_gap=ui::px(float(s.gap));root.padding=ui::all(ui::px(float(s.padding)));
    root.overflow_x=root.overflow_y=ui::Overflow::Clip;
    if(!node(*o,root,{},0,&o->popup)||!add(*o,o->popup,o->ids.popup,ui::Popup{false,true,false,true})||
       !add(*o,o->popup,o->ids.background,ui::BackgroundColor{panel}))return false;
    ui::Node row{};row.height=ui::px(float(s.row_height));row.flex_shrink=0;row.overflow_x=ui::Overflow::Clip;
    ecs::EcsEntity title{},hint{};
    if(!node(*o,row,o->popup,0,&title)||!label(*o,c,title,s.title,accent)||
       !node(*o,row,o->popup,1,&hint)||!label(*o,c,hint,s.hint,muted))return false;
    ui::Node frame{};frame.flex_grow=1;frame.height=ui::px(0);frame.min_height=ui::px(0);
    frame.column_gap=ui::px(float(s.gap));
    ui::Node list{};list.flex_grow=1;list.min_width=ui::px(0);list.min_height=ui::px(0);
    list.flex_direction=ui::FlexDirection::Column;list.overflow_y=ui::Overflow::Scroll;list.overflow_x=ui::Overflow::Clip;
    ui::Node rail{};rail.width=ui::px(2*float(s.gap));rail.flex_shrink=0;
    const ui::ScrollbarStyle skin{panel,accent,ink,muted,panel,muted,muted,accent,float(s.field_border)};
    ecs::EcsEntity frame_id{};
    if(!node(*o,frame,o->popup,2,&frame_id)||!node(*o,list,frame_id,0,&o->list)||
       !add(*o,o->list,o->ids.virtual_list,ui::VirtualList{0,float(s.row_height),float(s.gap),console_model_window(o->model).next})||
       !node(*o,rail,frame_id,1,&o->rail)||!add(*o,o->rail,o->ids.scrollbar,ui::Scrollbar{o->list,ui::UI_VERTICAL,2*float(s.gap),float(s.row_height+s.gap)})||
       !add(*o,o->rail,o->ids.scrollbar_style,skin))return false;
    for(uint32_t i=0;i<s.scrollback_rows;++i)
        if(!node(*o,row,o->list,int32_t(i),&o->rows[i])||!label(*o,c,o->rows[i],"",ink)||
           !add(*o,o->rows[i],o->ids.virtual_row,ui::VirtualRow{}))return false;
    row.height=ui::px(float(s.input_height));
    row.border=ui::all(ui::px(float(s.field_border)));
    row.padding=ui::all(ui::px(float(s.field_padding>s.field_border?s.field_padding-s.field_border:0)));
    const ui::TextFont line_font{&c.font.font,0};
    if(!node(*o,row,o->popup,3,&o->field)||
       !add(*o,o->field,o->ids.text_field,ui::TextField{console_model_line(o->model),console_model_line_capacity(o->model),{},false,false,o->edit_history})||
       ecs::ecs_set(o->world,o->field,o->ids.text_font,&line_font)!=ecs::ECS_OK||
       !add(*o,o->field,o->ids.background,ui::BackgroundColor{panel})||
       !add(*o,o->field,o->ids.border,ui::BorderColor{accent})||
       !add(*o,o->field,o->ids.text_color,ui::TextColor{ink})||
       !add(*o,o->field,o->ids.text_field_style,ui::TextFieldStyle{accent,ink,muted,fmaxf(1,float(s.field_border))}))return false;
    if(s.debug.enabled){
        o->debug=debug_panel_create(s.debug,o->world,o->ids,&c.font.font,panel,ink,accent);
        if(!o->debug||!console_model_register_local(o->model,"debug",s.debug.help,request_debug,o))return false;
    }
    int w{},h{};
    return SDL_GetWindowSize(c.window.handle,&w,&h)&&refresh_layout(*o,w,h);
}
bool console_overlay_validate_key(Client &c){
    if(!c.console)return true;
    const auto key=c.console->toggle;
    if(key==c.snap_toggle_key)return false;
    for(auto bound:c.keys)if(bound==key)return false;
    for(auto bound:c.action_keys)if(bound==key)return false;
    for(auto bound:c.group_keys)if(bound==key)return false;
    return true;
}
void console_overlay_destroy(Client &c){
    auto *o=c.console;if(!o)return;
    if(popup(*o)&&popup(*o)->open)SDL_StopTextInput(c.window.handle);
    debug_panel_destroy(o->debug);ui::ui_tree_destroy(o->tree);ecs::ecs_destroy(o->world);console_model_destroy(o->model);
    ui::ui_text_history_destroy(o->edit_history);
    free(o->rows);free(o);c.console=nullptr;
}
bool console_overlay_open(const Client &c){return c.console&&popup(*c.console)&&popup(*c.console)->open;}
bool console_overlay_blocks_pointer(const Client &c){return c.console&&c.console->debug_pointer;}
void console_overlay_frame_record(Client &c,uint64_t start,uint64_t finish){if(c.console)debug_panel_record(c.console->debug,c,start,finish);}
bool console_overlay_event(Client &c,const SDL_Event &e){
    auto *o=c.console;if(!o)return false;
    const bool active=console_overlay_open(c);
    if(e.type==SDL_EVENT_KEY_DOWN&&e.key.scancode==o->toggle&&!ui::ui_tree_preedit_active(o->tree)){
        if(!e.key.repeat&&!(active?close(c,*o):open(c,*o))){status(c,"Console toggle failed");c.failed=true;}
        return true;
    }
    if(!active&&!debug_panel_visible(o->debug))return false;
    // Preserve existing window lifetime/resize handling; all user input is modal.
    if(e.type==SDL_EVENT_WINDOW_FOCUS_LOST){
        bool consumed{};if(!route_event(c,*o,e,&consumed)){c.failed=true;return true;}
        o->debug_pointer=false;
        return false;
    }
    if(e.type==SDL_EVENT_WINDOW_RESIZED||e.type==SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)return false;
    if(e.type==SDL_EVENT_WINDOW_MOUSE_ENTER||e.type==SDL_EVENT_WINDOW_MOUSE_LEAVE){if(active){SDL_ShowCursor();return true;}o->debug_pointer=false;return false;}
    bool consumed{};if(!route_event(c,*o,e,&consumed)){status(c,"Console input failed");c.failed=true;return true;}
    return consumed;
}
bool console_overlay_prepare_draw(Client &c,ui::UiInput *out){
    if(!out)return false;
    *out={};
    if(!c.console)return true;
    auto &o=*c.console;
    const bool active=console_overlay_open(c);
    if(!active&&!debug_panel_visible(o.debug))return true;
    if(!refresh_layout(o,c.w,c.h)||!debug_panel_refresh(o.debug,c,SDL_GetTicksNS()))return false;
    if(!active)return true;
    out->mouse=o.input.mouse;out->left_down=o.input.left_down;
    return true;
}
bool console_overlay_draw(Client &c){
    if(!c.console)return true;
    auto &o=*c.console;
    const bool active=console_overlay_open(c);
    if(!active&&!debug_panel_visible(o.debug))return true;
    return ui::ui_tree_draw(o.tree,c.hud)==ui::TREE_OK;
}
}
