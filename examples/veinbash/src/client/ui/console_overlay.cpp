#include "ui_input.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/app/save_slots.hpp"
#include "client/app/world_runtime.hpp"
#include "client/ui/console_model.hpp"
#include "client/ui/overlay_tree.hpp"
#include "client/diagnostics/debug_panel.hpp"
#include "client/app/util.hpp"
#include "client/app/runtime.hpp"
#include "client/render/render.hpp"
#include "veingine/ui/tree.hpp"
#include <math.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
namespace veingine::examples::veinbash::client {
struct ConsoleOverlay {
    ConsoleSettings settings{};
    ConsoleModel *model{};
    DebugPanel *debug{};
    bool debug_requested{},debug_pointer{};
    ecs::EcsWorld *world{};
    ui::UiTree *tree{};
    ui::UiComponents ids{};
    ui::UiTextHistory *edit_history{}; // local line editing only
    ecs::EcsEntity popup{},field{},*rows{};
    SDL_Scancode toggle{};
    ui::UiInput input{};
    int width{},height{};
    uint32_t shown_rows{},scroll{};
    bool suppress_toggle_text{};
};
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
bool refresh_layout(ConsoleOverlay &o,int width,int height){
    if(width<=0||height<=0)return false;
    if(width==o.width&&height==o.height)return true;
    const auto &s=o.settings;
    const int space=height*int(s.height_percent)/100-2*int(s.padding)-int(s.input_height)-2*int(s.row_height)-2*int(s.gap);
    const uint32_t n=space>0?uint32_t(space)/(s.row_height+s.gap):0;
    o.shown_rows=n<s.scrollback_rows?n:s.scrollback_rows;
    for(uint32_t i=0;i<s.scrollback_rows;++i){
        auto *r=static_cast<ui::Node *>(ecs::ecs_get(o.world,o.rows[i],o.ids.node));
        if(!r)return false;
        r->display=i<o.shown_rows?ui::Display::Flex:ui::Display::None;
    }
    if(ui::ui_tree_layout(o.tree,o.world,o.ids,{0,0,float(width),float(height)})!=ui::TREE_OK)return false;
    o.width=width;o.height=height;return true;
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
       ui::ui_tree_layout(o.tree,o.world,o.ids,{0,0,float(w),float(h)})!=ui::TREE_OK||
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
bool apply_line_edit(Client &c,ConsoleOverlay &o){
    const auto *field=line_field(o);if(!field)return false;
    if(field->changed)console_model_changed(o.model);
    if(field->submitted){
        o.scroll=0;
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
        if(active&&in.wheel_y>0&&o.scroll<console_model_rows(o.model))++o.scroll;
        if(active&&in.wheel_y<0&&o.scroll)--o.scroll;
    }else if(e.type==SDL_EVENT_KEY_DOWN){
        o.suppress_toggle_text=false;
        const uint32_t local_history=o.edit_history?uint32_t(ui::UI_UNDO|ui::UI_REDO):0;
        ui_keyboard(in,e.key,ui::UI_LEFT|ui::UI_RIGHT|ui::UI_HOME|ui::UI_END|
                    ui::UI_BACKSPACE|ui::UI_DELETE|ui::UI_ENTER|ui::UI_ESCAPE|local_history);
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
    if(ui::ui_tree_focused(o.tree)!=o.field&&!reset_edit(o,false))return false;
    if(!composing&&e.type==SDL_EVENT_KEY_DOWN){
        bool changed=false;
        if(e.key.scancode==SDL_SCANCODE_TAB)changed=console_model_complete(o.model);
        else if(e.key.scancode==SDL_SCANCODE_UP||e.key.scancode==SDL_SCANCODE_DOWN)
            changed=console_model_history(o.model,e.key.scancode==SDL_SCANCODE_UP);
        if(changed){ui::ui_text_history_reset(o.edit_history);if(!reset_edit(o,true))return false;}
    }
    if(!apply_line_edit(c,o))return false;
    if(console_overlay_open(c)){
        ui::UiTextInputArea area{};
        if(!ui_sync_text_input(c.window.handle,true,composing,ui::ui_tree_preedit_active(o.tree),in,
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
    const uint32_t nodes=s.scrollback_rows+4+(s.debug.enabled?debug_panel_nodes:0);
    o->world=ecs::ecs_create({nodes,ui::ui_component_count(),8});
    o->tree=ui::ui_tree_create({nodes,1,0,console_model_line_capacity(o->model)});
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
    for(uint32_t i=0;i<s.scrollback_rows;++i)
        if(!node(*o,row,o->popup,int32_t(i+2),&o->rows[i])||!label(*o,c,o->rows[i],"",ink))return false;
    row.height=ui::px(float(s.input_height));
    row.border=ui::all(ui::px(float(s.field_border)));
    row.padding=ui::all(ui::px(float(s.field_padding>s.field_border?s.field_padding-s.field_border:0)));
    const ui::TextFont line_font{&c.font.font,0};
    if(!node(*o,row,o->popup,int32_t(s.scrollback_rows+2),&o->field)||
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
    const uint32_t count=console_model_rows(o.model);
    const uint32_t max_scroll=count>o.shown_rows?count-o.shown_rows:0;
    if(o.scroll>max_scroll)o.scroll=max_scroll;
    for(uint32_t i=0;i<o.shown_rows;++i){
        const uint32_t newest=o.scroll+o.shown_rows-1-i;
        const char *row=console_model_row(o.model,newest);
        auto *text=static_cast<ui::Text *>(ecs::ecs_get(o.world,o.rows[i],o.ids.text));
        if(!text)return false;
        *text={row?row:"",row?strlen(row):0};
    }
    return true;
}
bool console_overlay_draw(Client &c){
    if(!c.console)return true;
    auto &o=*c.console;
    const bool active=console_overlay_open(c);
    if(!active&&!debug_panel_visible(o.debug))return true;
    return ui::ui_tree_draw(o.tree,c.hud)==ui::TREE_OK;
}
bool console_overlay_save_smoke(Client &c){
    if(!c.console||!c.match||!c.save_directory||!c.authority_fingerprint||console_overlay_open(c)||!draw(&c,nullptr))return false;
    auto &o=*c.console;
    auto key=[&](SDL_Scancode code){SDL_Event e{};e.type=SDL_EVENT_KEY_DOWN;e.key.scancode=code;return client_input_event(c,e);};
    auto text=[&](const char *value){SDL_Event e{};e.type=SDL_EVENT_TEXT_INPUT;e.text.text=value;return client_input_event(c,e);};
    auto line=[&](const char *value){return text(value)&&key(SDL_SCANCODE_RETURN);};
    auto output=[&](const char *value){const auto *row=console_model_row(o.model,0);return row&&!strcmp(row,value);};
    const auto &start=*c.match->players[c.local_player].start;
    if(!local_headquarters(c).generation&&!place(c,c.local_player,start.x,start.z))return false;
    const auto actor=c.diagnostics.first_actor;
    const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(c.match->world.ecs,actor,c.match->world.scene.local));
    if(!pose||!match_issue(c.match,c.match->players[c.local_player].entity,&actor,1,
                          {ORDER_MOVE,{},{},{},pose->translation.x+2,pose->translation.z},false).accepted)return false;
    for(unsigned i=0;i<3;++i)if(!match_tick(c.match))return false;
    if(!key(o.toggle)||!text("`")||!line("save slot=smoke")||!output("Saved: smoke")||
       !line("save slot=smoke")||output("Saved: smoke")||!line("save slot=../other")||output("Saved: ../other"))return false;
    char adversarial[4096]{};struct stat st{};
    if(save_slot_path(c,"evil",adversarial,sizeof(adversarial))&&lstat(adversarial,&st)==0&&S_ISLNK(st.st_mode)){
        char pinned[64]{};const int fd=save_slot_pin(c,"evil",pinned,sizeof(pinned));if(fd>=0){::close(fd);return false;}
        if(!line("save_overwrite slot=evil")||output("Saved: evil"))return false;
    }
    if(!match_tick(c.match)||!line("save_overwrite slot=smoke")||!output("Saved: smoke")||
       !key(SDL_SCANCODE_ESCAPE)||console_overlay_open(c)||c.match->tick!=4)return false;
    puts("Save console: actual typed slot, create-only, traversal rejection and explicit overwrite PASS");return true;
}
bool console_overlay_smoke(Client &c,const char *capture_path,bool debug_capture){
    // Exercise same native event handler, SDL text state and actual framebuffer.
    if(!c.console||console_overlay_open(c))return false;
    auto &o=*c.console;
    if(!draw(&c,nullptr))return false;
    // The real registered callbacks borrow immutable schema arguments. Attempt
    // ordinary reload/release while live, before exercising typed commands.
    uint32_t pinned=0;
    for(uint32_t i=0;i<c.assets.console.count;++i){
        const auto h=c.assets.console.sources[i].arguments;if(!h.generation)continue;
        assets::AssetInfo before{},after{};
        if(assets::asset_info(c.assets.server,h,&before)!=assets::ASSET_OK||
           assets::asset_reload(c.assets.server,h)!=assets::ASSET_BUSY||
           assets::asset_release(c.assets.server,h)!=assets::ASSET_INVALID||
           assets::asset_info(c.assets.server,h,&after)!=assets::ASSET_OK||
           before.references!=after.references||before.revision!=after.revision)return false;
        ++pinned;
    }
    if(!pinned)return false; // authored smoke includes a typed command
    printf("Console: %u live descriptor pins, ordinary reload/release refused.\n",pinned);
    ui::UiStyle previous{};if(ui::ui_get_style(c.hud,&previous)!=ui::UI_OK)return false;
    auto key=[&](SDL_Scancode code,SDL_Keymod mod=SDL_KMOD_NONE){SDL_Event e{};e.type=SDL_EVENT_KEY_DOWN;e.key.scancode=code;e.key.mod=mod;return client_input_event(c,e);};
    auto text=[&](const char *value){SDL_Event e{};e.type=SDL_EVENT_TEXT_INPUT;e.text.text=value;return client_input_event(c,e);};
    auto line=[&](const char *value){return text(value)&&key(SDL_SCANCODE_RETURN);};
    auto output=[&](const char *value){const auto *row=console_model_row(o.model,0);return row&&!strcmp(row,value);};
    if(!key(o.toggle)||!console_overlay_open(c)||!SDL_TextInputActive(c.window.handle)||!text("`")||*console_model_line(o.model))return false;
    if(o.edit_history){
        const auto rows=console_model_rows(o.model);
        if(!text("undo fixture")||!key(SDL_SCANCODE_Z,SDL_KMOD_CTRL)||*console_model_line(o.model)||
           !key(SDL_SCANCODE_Z,SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_SHIFT))||strcmp(console_model_line(o.model),"undo fixture")||
           !key(SDL_SCANCODE_Z,SDL_KMOD_CTRL)||*console_model_line(o.model)||console_model_rows(o.model)!=rows)return false;
        puts("Console: local text undo/redo, no command dispatch PASS");
    }
    {
        const auto rows=console_model_rows(o.model);
        auto preedit=[&](const char *value){
            SDL_Event e{};e.type=SDL_EVENT_TEXT_EDITING;e.edit.text=value;e.edit.start=0;e.edit.length=1;
            return client_input_event(c,e);
        };
        if(!text("echo text=")||!preedit("sample")||!ui::ui_tree_preedit_active(o.tree)||
           strcmp(console_model_line(o.model),"echo text=")||!draw(&c,nullptr))return false;
        if(capture_path){
            char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-ime.bmp",capture_path);
            if(n<=0||size_t(n)>=sizeof(path)||!capture(c,path))return false;
        }
        const SDL_Scancode blocked[]{SDL_SCANCODE_RETURN,SDL_SCANCODE_TAB,SDL_SCANCODE_UP,SDL_SCANCODE_DOWN,o.toggle};
        for(auto code:blocked)if(!key(code)||!console_overlay_open(c)||!ui::ui_tree_preedit_active(o.tree)||
            console_model_rows(o.model)!=rows||strcmp(console_model_line(o.model),"echo text="))return false;
        ui::UiTextInputArea area{};SDL_Rect native{};int cursor{};
        if(!ui::ui_tree_text_input_area(o.tree,&area)||!SDL_GetTextInputArea(c.window.handle,&native,&cursor)||native.w<=0||cursor<0||cursor>native.w)return false;
        if(!key(SDL_SCANCODE_ESCAPE)||ui::ui_tree_preedit_active(o.tree)||!console_overlay_open(c)||
           !preedit("sample")||!text("sample")||ui::ui_tree_preedit_active(o.tree)||
           console_model_rows(o.model)!=rows||strcmp(console_model_line(o.model),"echo text=sample")||
           !key(SDL_SCANCODE_RETURN)||!output("sample"))return false;
        puts("Console: retained IME preview/Enter/Tab/history/toggle guarded, explicit commit and submit PASS");
    }
    if(!text("ec")||!key(SDL_SCANCODE_TAB)||strcmp(console_model_line(o.model),"echo ")||
       !text("te")||!key(SDL_SCANCODE_TAB)||strcmp(console_model_line(o.model),"echo text=")||
       !line("sample")||!output("sample")||!key(SDL_SCANCODE_UP)||strcmp(console_model_line(o.model),"echo text=sample")||
       !key(SDL_SCANCODE_DOWN)||*console_model_line(o.model))return false;
    if(!text("echo text=wrong")||!key(SDL_SCANCODE_LEFT,SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_SHIFT))||
       !text("sample")||strcmp(console_model_line(o.model),"echo text=sample")||
       !text(" discard")||!key(SDL_SCANCODE_BACKSPACE,SDL_KMOD_CTRL)||!key(SDL_SCANCODE_BACKSPACE)||
       strcmp(console_model_line(o.model),"echo text=sample")||!key(SDL_SCANCODE_KP_ENTER)||!output("sample"))return false;
    puts("Console: shared SDL Ctrl+word selection/deletion and keypad Enter PASS");
    if(o.edit_history&&(!key(SDL_SCANCODE_Z,SDL_KMOD_CTRL)||*console_model_line(o.model)||!output("sample")))return false;
    if(!line("lua code=\"console_print(42)\"")||!output("42"))return false;
    if(!line("about")||!output("VEINBASH | Reach of the Fallen"))return false;
    if(!text("insp")||!key(SDL_SCANCODE_TAB)||strcmp(console_model_line(o.model),"inspect ")||
       !text("identi")||!key(SDL_SCANCODE_TAB)||strcmp(console_model_line(o.model),"inspect identity=")||
       !line("18446744073709551615 label=\"Road warden\"")||!output("18446744073709551615 | Road warden")||
       !line("inspect identity=-1 label=bad")||!output("Invalid typed arguments; use Tab for field names"))return false;
    if(!line("lua code=\"console_print(type(os)..'/'..type(io)..'/'..type(ffi)..'/'..type(require))\"")||
       !output("nil/nil/nil/nil"))return false;
    const float h=c.height;const auto before=c.selection.count;const auto headquarters=local_headquarters(c);
    SDL_Event wheel{};wheel.type=SDL_EVENT_MOUSE_WHEEL;wheel.wheel.y=1;
    SDL_Event click{};click.type=SDL_EVENT_MOUSE_BUTTON_DOWN;click.button.button=SDL_BUTTON_LEFT;click.button.x=400;click.button.y=500;
    if(!client_input_event(c,wheel)||!client_input_event(c,click)||c.height!=h||c.selection.count!=before||local_headquarters(c)!=headquarters)return false;
    if(!draw(&c,nullptr)||(!debug_capture&&capture_path&&!capture(c,capture_path)))return false;
    if(!key(SDL_SCANCODE_ESCAPE)||console_overlay_open(c)||SDL_TextInputActive(c.window.handle))return false;
    if(!key(o.toggle)||!console_overlay_open(c)||!key(o.toggle)||console_overlay_open(c)||SDL_TextInputActive(c.window.handle))return false;
    ui::UiStyle restored{};if(ui::ui_get_style(c.hud,&restored)!=ui::UI_OK||memcmp(&restored,&previous,sizeof(restored)))return false;
    puts("Console: native key/text routes, typed completion/history, restricted Lua and AssetServer custom command PASS");
    if(debug_capture){
        if(!key(o.toggle)||!text("`")||!line("debug")||console_overlay_open(c)||!debug_panel_visible(o.debug)||
           !draw(&c,nullptr)||!draw(&c,nullptr)||!debug_panel_has_samples(o.debug)||
           (capture_path&&!capture(c,capture_path)))return false;
        ui::UiRect r{};if(!debug_panel_close_rect(o.debug,&r))return false;
        SDL_Event close_click{};close_click.type=SDL_EVENT_MOUSE_BUTTON_DOWN;close_click.button.button=SDL_BUTTON_LEFT;
        close_click.button.x=r.x+r.width*.5f;close_click.button.y=r.y+r.height*.5f;
        const auto hq=local_headquarters(c);
        if(!client_input_event(c,close_click))return false;
        close_click.type=SDL_EVENT_MOUSE_BUTTON_UP;
        if(!client_input_event(c,close_click)||debug_panel_visible(o.debug)||local_headquarters(c)!=hq)return false;
        if(!key(o.toggle)||!text("`")||!line("debug")||!debug_panel_visible(o.debug)||!key(SDL_SCANCODE_ESCAPE)||debug_panel_visible(o.debug))return false;
        puts("Debug: actual command, live previous-frame counters, popup close button and Escape PASS");
    }
    return true;
}
}
