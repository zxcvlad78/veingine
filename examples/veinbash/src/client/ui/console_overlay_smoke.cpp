#include "ui_input.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/ui/console_overlay_internal.hpp"
#include "client/app/save_slots.hpp"
#include "client/app/world_runtime.hpp"
#include "client/app/util.hpp"
#include "client/app/runtime.hpp"
#include "client/render/render.hpp"
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
namespace veingine::examples::veinbash::client {
using console_detail::get;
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
    puts("Console: preceding actual typed command checks PASS");
    // Actual bounded log view: ring wrap, real SDL rail capture and
    // anchor retention. Diagnostic records are supplied through the same
    // log model as command output; no synthetic UI state or commands.
    for(uint32_t i=0;i<2*o.settings.scrollback_rows;++i){
        char row[48]{};snprintf(row,sizeof(row),"Scroll fixture %u",i);console_model_log(o.model,row);
    }
    const auto computed=[&](ecs::EcsEntity e){return get<ui::ComputedNode>(o,e,o.ids.computed);};
    const auto offset=[&](){return get<ui::ScrollPosition>(o,o.list,o.ids.scroll)->y;};
    const float pitch=float(o.settings.row_height+o.settings.gap);
    const auto scroll_failure=[&](int lineno){
        const auto *node=computed(o.list);const auto focus=ui::ui_tree_focused(o.tree);
        fprintf(stderr,"Console scroll smoke line %d: size=%dx%d offset=%.1f max=%.1f focus field=%d rail=%d textinput=%d rows=%u line='%s' (%s)\n",
            lineno,c.w,c.h,offset(),node?node->max_scroll.y:-1.f,focus==o.field,focus==o.rail,SDL_TextInputActive(c.window.handle),
            console_model_rows(o.model),console_model_line(o.model),c.status);
        return false;
    };
    const auto verify_rows=[&](){
        const auto window=console_model_window(o.model);
        const auto *list=get<ui::VirtualList>(o,o.list,o.ids.virtual_list);
        if(!list||list->revision!=window.next||list->item_count!=window.count)return scroll_failure(__LINE__);
        uint32_t visible=0,previous=UINT32_MAX;
        for(uint32_t i=0;i<o.settings.scrollback_rows;++i){
            const auto *b=get<ui::VirtualRow>(o,o.rows[i],o.ids.virtual_row);
            const auto *t=get<ui::Text>(o,o.rows[i],o.ids.text);
            if(!b||!t)return scroll_failure(__LINE__);
            if(b->item==UINT32_MAX)continue;
            if(b->owner!=o.list||b->revision!=window.next||b->item>=window.count||
               (visible&&b->item!=previous+1))return scroll_failure(__LINE__);
            const auto *row=console_model_row(o.model,window.count-1-b->item);
            if(!row||t->bytes!=row||t->length!=strlen(row))return scroll_failure(__LINE__);
            previous=b->item;++visible;
        }
        return visible!=0;
    };
    const auto pointer=[&](uint32_t type,ui::UiPoint p){
        SDL_Event e{};e.type=type;if(type==SDL_EVENT_MOUSE_MOTION){e.motion.x=p.x;e.motion.y=p.y;}
        else{e.button.button=SDL_BUTTON_LEFT;e.button.x=p.x;e.button.y=p.y;}
        return client_input_event(c,e)&&!c.failed;
    };
    const auto click_point=[&](ui::UiPoint p){return pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,p)&&pointer(SDL_EVENT_MOUSE_BUTTON_UP,p);};
    if(!draw(&c,nullptr)||!verify_rows()||!computed(o.list)||!computed(o.rail)||
       computed(o.list)->max_scroll.y<=2*pitch||offset()!=computed(o.list)->max_scroll.y)return scroll_failure(__LINE__);
    const auto *bar=get<ui::Scrollbar>(o,o.rail,o.ids.scrollbar);const auto br=computed(o.rail)->content;
    const auto viewport=computed(o.list)->content;const float maximum=computed(o.list)->max_scroll.y;
    if(!bar||br.x<viewport.x+viewport.width||fabsf(br.height-viewport.height)>.01f)return scroll_failure(__LINE__);
    const float thumb=float(fmin(br.height,fmax(bar->min_thumb,double(br.height)*viewport.height/(viewport.height+maximum))));
    const ui::UiPoint from{br.x+br.width*.5f,br.y+br.height-thumb*.5f},to{from.x,br.y-1};
    const auto unchanged=console_model_window(o.model);
    if(!pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,from)||offset()!=maximum||!pointer(SDL_EVENT_MOUSE_MOTION,to)||offset()!=0||
       !pointer(SDL_EVENT_MOUSE_BUTTON_UP,to)||offset()!=0||ui::ui_tree_focused(o.tree)!=o.rail||SDL_TextInputActive(c.window.handle)||
       !verify_rows()||!key(SDL_SCANCODE_RETURN)||!text("ignored while rail focused")||*console_model_line(o.model)||
       console_model_window(o.model).next!=unchanged.next||!key(SDL_SCANCODE_DOWN)||offset()!=pitch||
       !key(SDL_SCANCODE_DOWN)||offset()!=2*pitch)return scroll_failure(__LINE__);
    const auto anchor=unchanged.next-unchanged.count+2;
    console_model_log(o.model,"Scroll fixture appended while inspecting");
    if(!draw(&c,nullptr)||!verify_rows()||offset()!=pitch)return scroll_failure(__LINE__);
    const auto after=console_model_window(o.model);
    if(after.next-after.count+uint64_t(offset()/pitch)!=anchor||
       !key(SDL_SCANCODE_END)||offset()!=computed(o.list)->max_scroll.y)return scroll_failure(__LINE__);
    console_model_log(o.model,"Scroll fixture appended while following");
    if(!draw(&c,nullptr)||!verify_rows()||offset()!=computed(o.list)->max_scroll.y||
       !key(SDL_SCANCODE_HOME)||offset()!=0)return scroll_failure(__LINE__);
    const ui::UiPoint top{from.x,br.y+thumb*.5f},bottom{from.x,br.y+br.height+1};
    // A data revision while a thumb is held cancels the gesture, not a
    // different logical row or a command. An expired anchor clamps to zero.
    if(!pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,top)||offset()!=0)return scroll_failure(__LINE__);
    console_model_log(o.model,"Scroll fixture appended during capture");
    if(!draw(&c,nullptr)||offset()!=0||!pointer(SDL_EVENT_MOUSE_MOTION,bottom)||
       !pointer(SDL_EVENT_MOUSE_BUTTON_UP,bottom)||offset()!=0||!verify_rows())return scroll_failure(__LINE__);
    if(!click_point({from.x,br.y+br.height-.5f})||offset()!=computed(o.list)->max_scroll.y||
       !key(SDL_SCANCODE_HOME)||offset()!=0)return scroll_failure(__LINE__);
    SDL_Event scroll_wheel{};scroll_wheel.type=SDL_EVENT_MOUSE_WHEEL;scroll_wheel.wheel.y=-1;
    scroll_wheel.wheel.mouse_x=viewport.x+viewport.width*.5f;scroll_wheel.wheel.mouse_y=viewport.y+viewport.height*.5f;
    if(!client_input_event(c,scroll_wheel)||offset()!=pitch||!key(SDL_SCANCODE_END)||offset()!=computed(o.list)->max_scroll.y)return scroll_failure(__LINE__);
    const int initial_w=c.w,initial_h=c.h;
    if(!SDL_SetWindowSize(c.window.handle,client_min_window_width,client_min_window_height)||!SDL_SyncWindow(c.window.handle)||
       !draw(&c,nullptr)||!verify_rows()||offset()!=computed(o.list)->max_scroll.y)return scroll_failure(__LINE__);
    if(capture_path&&!debug_capture){
        char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-scroll-small.bmp",capture_path);
        if(n<=0||size_t(n)>=sizeof(path)||!capture(c,path))return scroll_failure(__LINE__);
    }
    if(!SDL_SetWindowSize(c.window.handle,initial_w,initial_h)||!SDL_SyncWindow(c.window.handle)||
       !draw(&c,nullptr)||!verify_rows()||offset()!=computed(o.list)->max_scroll.y||
       !key(SDL_SCANCODE_HOME)||offset()!=0)return scroll_failure(__LINE__);
    const auto field=computed(o.field)->content;
    if(!click_point({field.x+field.width*.5f,field.y+field.height*.5f})||!SDL_TextInputActive(c.window.handle)||
       ui::ui_tree_focused(o.tree)!=o.field||!line("echo text=scroll-submit")||!output("scroll-submit")||
       offset()!=computed(o.list)->max_scroll.y||!verify_rows())return scroll_failure(__LINE__);
    if(capture_path&&!debug_capture){
        char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-scroll.bmp",capture_path);
        if(n<=0||size_t(n)>=sizeof(path)||!capture(c,path))return scroll_failure(__LINE__);
    }
    puts("Console: real ECS scrollback/rail, wrap anchor, follow, focus, resize and command separation PASS");
    const float h=c.height;const auto before=c.selection.count;const auto headquarters=local_headquarters(c);
    SDL_Event wheel{};wheel.type=SDL_EVENT_MOUSE_WHEEL;wheel.wheel.y=1;
    SDL_Event click{};click.type=SDL_EVENT_MOUSE_BUTTON_DOWN;click.button.button=SDL_BUTTON_LEFT;click.button.x=400;click.button.y=500;
    if(!client_input_event(c,wheel)||!client_input_event(c,click)||c.height!=h||c.selection.count!=before||local_headquarters(c)!=headquarters)return false;
    click.type=SDL_EVENT_MOUSE_BUTTON_UP;if(!client_input_event(c,click))return false;
    if(!draw(&c,nullptr)||(!debug_capture&&capture_path&&!capture(c,capture_path)))return false;
    // Clear removes all visible bindings and disables the range without
    // losing command focus or creating phantom log rows.
    if(!line("clear")||console_model_rows(o.model)||offset()!=0||computed(o.list)->max_scroll.y!=0||
       ui::ui_tree_focused(o.tree)!=o.field||!SDL_TextInputActive(c.window.handle))return scroll_failure(__LINE__);
    for(uint32_t i=0;i<o.settings.scrollback_rows;++i){
        const auto *binding=get<ui::VirtualRow>(o,o.rows[i],o.ids.virtual_row);
        const auto *row_text=get<ui::Text>(o,o.rows[i],o.ids.text);
        if(!binding||binding->item!=UINT32_MAX||!row_text||row_text->length)return scroll_failure(__LINE__);
    }
    puts("Console: clear invalidates all log rows and removes scroll range PASS");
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
