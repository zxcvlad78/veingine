#include "client/ui/main_menu.hpp"
#include "client/ui/menu_tree.hpp"
#include "client/ui/settings_page.hpp"
#include "client/ui/session_page.hpp"
#include "client/ui/save_page.hpp"
#include "client/ui/connect_page.hpp"
#include "client/app/util.hpp"
#include "client/render/render.hpp"
#include "veingine/ecs/query.hpp"
namespace veingine::examples::veinbash::client {
namespace {
bool home(MenuTree &m,Client &c,const SessionPage &session){
    const auto &style=c.config->menu;
    if(!menu_tree_create(m,c,8))return false;
    ecs::EcsEntity p{},t{},map{};
    if(!menu_tree_panel(m,c,float(style.height),&p))return false;
    ui::Node title{};title.height=ui::px(float(style.title_height));
    if(!menu_tree_node(m,title,p,0,&t)||!menu_tree_label(m,c,t,style.title,float(style.title_font),color(c.config->colors.ui_accent)))return false;
    title.height=ui::px(float(style.map_height));
    if(!menu_tree_node(m,title,p,1,&map)||!menu_tree_label(m,c,map,session.selection.resolved.map->name,float(style.map_font),color(c.config->colors.ui_text)))return false;
    ui::Node b{};b.height=ui::px(float(style.button_height));
    return menu_tree_button(m,c,b,p,2,style.start,float(style.button_font),{MenuAction::session})&&
           menu_tree_button(m,c,b,p,3,style.connect,float(style.button_font),{MenuAction::connect})&&
           menu_tree_button(m,c,b,p,4,style.settings,float(style.button_font),{MenuAction::settings})&&
           menu_tree_button(m,c,b,p,5,style.exit,float(style.button_font),{MenuAction::quit});
}
bool control_rect(MenuTree &m,MenuAction target,int32_t index,ui::UiRect *out,bool content=false){
    ecs::EcsQuery q{};
    if(ecs::ecs_query_begin(m.world,{&m.intent,1},{},&q)!=ecs::ECS_OK)return false;
    ecs::EcsBatch b{};ecs::EcsStatus result;ui::UiRect rect{};bool found=false;
    while((result=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];const auto *a=static_cast<const MenuIntent *>(ecs::ecs_get_const(m.world,e,m.intent));
            if(a&&a->action==target&&a->index==index){
                const auto *n=static_cast<const ui::ComputedNode *>(ecs::ecs_get_const(m.world,e,m.ids.computed));
                if(found||!n||!n->visible||n->rect.width<=0||n->rect.height<=0)return false;
                rect=content?n->content:n->rect;found=true;
            }
        }
    if(result!=ecs::ECS_END||!found)return false;
    *out=rect;return true;
}
MenuIntent click(MenuTree &m,MenuAction target,int32_t index,bool outside=false){
    ui::UiRect rect{};if(!control_rect(m,target,index,&rect))return {MenuAction::error};
    SDL_Event e{};e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.button=SDL_BUTTON_LEFT;
    e.button.x=rect.x+rect.width*.5f;e.button.y=rect.y+rect.height*.5f;
    if(menu_tree_event(m,e).action!=MenuAction::none)return {MenuAction::error};
    e.type=SDL_EVENT_MOUSE_BUTTON_UP;
    if(outside)e.button.x=e.button.y=0;
    return menu_tree_event(m,e);
}
// Exercise keyboard focus and the same ECS action path as pointer buttons.
MenuIntent keyboard_exit(MenuTree &m,Client &c,const char *focus_capture){
    auto focused_action=[&](){
        const auto e=ui::ui_tree_focused(m.tree);
        const auto *intent=static_cast<const MenuIntent *>(ecs::ecs_get_const(m.world,e,m.intent));
        return intent?intent->action:MenuAction::none;
    };
    if(focused_action()!=MenuAction::quit){fputs("Menu keyboard: pointer did not establish Quit focus\n",stderr);return {MenuAction::error};}
    SDL_Event e{};e.type=SDL_EVENT_KEY_DOWN;e.key.scancode=SDL_SCANCODE_TAB;e.key.mod=SDL_KMOD_SHIFT;
    if(menu_tree_event(m,e).action!=MenuAction::none||focused_action()!=MenuAction::settings)return {MenuAction::error};
    e.key.mod=SDL_KMOD_NONE;
    if(menu_tree_event(m,e).action!=MenuAction::none||focused_action()!=MenuAction::quit)return {MenuAction::error};
    const auto focused=ui::ui_tree_focused(m.tree);
    const auto *image=static_cast<const ui::ImageNode *>(ecs::ecs_get_const(m.world,focused,m.ids.image));
    const auto *label=static_cast<const ui::TextColor *>(ecs::ecs_get_const(m.world,focused,m.ids.text_color));
    const auto accent=color(c.config->colors.ui_accent);
    if(!image||image->tint.r!=1.f||!label||label->color.r!=accent.r||label->color.g!=accent.g||label->color.b!=accent.b)return {MenuAction::error};
    if(focus_capture){
        pace_frame(c,SDL_GetWindowFlags(c.window.handle));
        if(!menu_tree_render(m,c)||!capture(c,focus_capture))return {MenuAction::error};
    }
    e.key.scancode=SDL_SCANCODE_SPACE;e.key.repeat=true;
    if(menu_tree_event(m,e).action!=MenuAction::none)return {MenuAction::error};
    e.key.repeat=false;
    const auto intent=menu_tree_event(m,e);
    if(intent.action==MenuAction::quit)puts("Main menu keyboard: real SDL Shift+Tab, Tab, Space and repeat suppression PASS");
    return intent;
}
bool preedit_fixture(MenuTree &m,const char *value){
    const auto focused=ui::ui_tree_focused(m.tree);
    const auto *field=static_cast<const ui::TextField *>(ecs::ecs_get_const(m.world,focused,m.ids.text_field));
    char previous[sizeof(ConnectPage::address)]{};
    if(!field||field->capacity>sizeof(previous)||strlen(field->bytes)>=sizeof(previous))return false;
    memcpy(previous,field->bytes,strlen(field->bytes)+1);
    SDL_Event edit{};edit.type=SDL_EVENT_TEXT_EDITING;edit.edit.text=value;edit.edit.start=0;edit.edit.length=1;
    SDL_Event enter{};enter.type=SDL_EVENT_KEY_DOWN;enter.key.scancode=SDL_SCANCODE_RETURN;
    if(menu_tree_event(m,edit).action!=MenuAction::none||!ui::ui_tree_preedit_active(m.tree)||
       strcmp(field->bytes,previous)||menu_tree_event(m,enter).action!=MenuAction::none||
       !ui::ui_tree_preedit_active(m.tree)||strcmp(field->bytes,previous))return false;
    ui::UiTextInputArea area{};SDL_Rect native{};int cursor{};
    if(!ui::ui_tree_text_input_area(m.tree,&area)||!SDL_GetTextInputArea(m.window,&native,&cursor)||native.w<=0||cursor<0||cursor>native.w)return false;
    SDL_Event escape{};escape.type=SDL_EVENT_KEY_DOWN;escape.key.scancode=SDL_SCANCODE_ESCAPE;
    if(menu_tree_event(m,escape).action!=MenuAction::none||ui::ui_tree_preedit_active(m.tree)||strcmp(field->bytes,previous))return false;
    return menu_tree_event(m,edit).action==MenuAction::none&&ui::ui_tree_preedit_active(m.tree);
}
MenuIntent field_text(MenuTree &m,MenuAction action,const char *text){
    SDL_Event gain{};gain.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    if(menu_tree_event(m,gain).action!=MenuAction::none||click(m,action,0).action!=MenuAction::none||!SDL_TextInputActive(m.window))return {MenuAction::error};
    SDL_Event e{};e.type=SDL_EVENT_KEY_DOWN;e.key.scancode=SDL_SCANCODE_A;e.key.mod=SDL_KMOD_CTRL;
    if(menu_tree_event(m,e).action!=MenuAction::none||!preedit_fixture(m,text))return {MenuAction::error};
    e={};e.type=SDL_EVENT_TEXT_INPUT;e.text.text=text;
    return menu_tree_event(m,e);
}
MenuIntent slider_event(MenuTree &m,MenuAction knob,uint32_t type,bool high){
    ui::UiRect rect{};if(!control_rect(m,knob,0,&rect,true))return {MenuAction::error};
    SDL_Event e{};e.type=type;
    const float x=high?rect.x+rect.width-1.f:rect.x+1.f,y=rect.y+rect.height*.5f;
    if(type==SDL_EVENT_MOUSE_MOTION){e.motion.x=x;e.motion.y=y;}
    else{e.button.button=SDL_BUTTON_LEFT;e.button.x=x;e.button.y=y;}
    return menu_tree_event(m,e);
}
MenuIntent slider_key(MenuTree &m,SDL_Scancode code){
    SDL_Event e{};e.type=SDL_EVENT_KEY_DOWN;e.key.scancode=code;return menu_tree_event(m,e);
}
bool same_settings(const UserSettings &a,const UserSettings &b){
    return a.foreground==b.foreground&&a.background==b.background&&a.master_percent==b.master_percent&&a.fullscreen==b.fullscreen;
}
bool settings_hint_smoke(Client &c,MenuTree &m,const SettingsPage &p,const char *capture_path){
    const auto &help=c.config->menu.settings_help;
    const auto initial=p.draft;
    const auto *tooltip=static_cast<const ui::Tooltip *>(ecs::ecs_get_const(m.world,p.sliders[0],m.ids.tooltip));
    if(!help.present||!tooltip||tooltip->text.bytes!=help.foreground||tooltip->delay_ns!=uint64_t(help.delay_ms)*1000000||!tooltip->show_disabled)return false;
    SDL_Event e{};e.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    if(menu_tree_event(m,e).action!=MenuAction::none||
       slider_event(m,MenuAction::foreground,SDL_EVENT_MOUSE_MOTION,true).action!=MenuAction::none||
       (help.delay_ms&&ui::ui_tree_tooltip(m.tree).generation))return false;
    // Real SDL elapsed time: no fake timestamp or forcing visibility.
    SDL_Delay(help.delay_ms+1);
    if(!menu_tree_render(m,c)||ui::ui_tree_tooltip(m.tree)!=p.sliders[0]||!same_settings(initial,p.draft)||
       (capture_path&&!capture(c,capture_path)))return false;
    e.type=SDL_EVENT_WINDOW_MOUSE_LEAVE;
    if(menu_tree_event(m,e).action!=MenuAction::none||ui::ui_tree_tooltip(m.tree).generation)return false;
    e.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    if(menu_tree_event(m,e).action!=MenuAction::none||ui::ui_tree_tooltip(m.tree).generation)return false;
    // Motion while unfocused cannot restart the hint.
    if(slider_event(m,MenuAction::foreground,SDL_EVENT_MOUSE_MOTION,true).action!=MenuAction::none||
       !menu_tree_render(m,c)||ui::ui_tree_tooltip(m.tree).generation||!same_settings(initial,p.draft))return false;
    e.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    if(menu_tree_event(m,e).action!=MenuAction::none)return false;
    // Touch-generated mouse motion and release must not become a stationary
    // mouse tooltip. The regular touch/button action path is unchanged.
    ui::UiRect rect{};
    if(!control_rect(m,MenuAction::foreground,0,&rect,true))return false;
    e={};e.type=SDL_EVENT_MOUSE_MOTION;e.motion.which=SDL_TOUCH_MOUSEID;
    e.motion.x=rect.x+rect.width*.5f;e.motion.y=rect.y+rect.height*.5f;
    if(menu_tree_event(m,e).action!=MenuAction::none)return false;
    SDL_Delay(help.delay_ms+1);
    if(!menu_tree_render(m,c)||ui::ui_tree_tooltip(m.tree).generation||!same_settings(initial,p.draft))return false;
    puts("Settings help: authored retained Tooltip, stationary SDL hover, leave, focus loss and touch suppression PASS");
    return true;
}
// Deliberately drive every control through the actual retained SDL event
// route, across multiple rendered frames. No direct writes to the draft.
// A resize and a focus loss during a captured drag must cancel capture
// without changing the last value or consuming a delayed mouse-up as input.
bool settings_smoke(Client &c,MenuTree &m,SettingsPage &p,bool in_settings,const UserSettings &initial,
                    unsigned step,MenuIntent *out,bool *finished){
    *finished=false;*out={};MenuAction expected=MenuAction::none;
    auto click_action=[&](MenuAction a,int32_t index=0){expected=a;*out=click(m,a,index);return out->index==index;};
    auto drag=[&](MenuAction a,uint32_t type,bool high,bool changed){expected=changed?a:MenuAction::none;*out=slider_event(m,a,type,high);};
    const auto volume=MenuAction::volume,foreground=MenuAction::foreground,background=MenuAction::background;
    switch(step){
    case 0:if(in_settings||!click_action(MenuAction::settings))return false;break;
    case 1:drag(volume,SDL_EVENT_MOUSE_BUTTON_DOWN,false,p.draft.master_percent!=0);break;
    case 2:if(p.draft.master_percent!=0)return false;drag(volume,SDL_EVENT_MOUSE_MOTION,true,true);break;
    case 3:if(p.draft.master_percent!=100)return false;drag(volume,SDL_EVENT_MOUSE_MOTION,false,true);break;
    case 4:if(p.draft.master_percent!=0)return false;drag(volume,SDL_EVENT_MOUSE_BUTTON_UP,false,false);break;
    case 5:expected=volume;*out=slider_key(m,SDL_SCANCODE_END);break;
    case 6:if(p.draft.master_percent!=100)return false;drag(volume,SDL_EVENT_MOUSE_BUTTON_DOWN,false,true);break;
    case 7:{
        if(p.draft.master_percent!=0)return false;
        SDL_Event lost{};lost.type=SDL_EVENT_WINDOW_FOCUS_LOST;
        if(menu_tree_event(m,lost).action!=MenuAction::none)return false;
        drag(volume,SDL_EVENT_MOUSE_BUTTON_UP,true,false);break;
    }
    case 8:if(p.draft.master_percent!=0)return false;drag(volume,SDL_EVENT_MOUSE_BUTTON_DOWN,true,true);break;
    case 9:{
        if(p.draft.master_percent!=100)return false;
        const bool small=c.w==960&&c.h==640;
        if(!SDL_SetWindowSize(c.window.handle,small?1280:960,small?800:640)||!SDL_SyncWindow(c.window.handle)||!menu_tree_layout(m,c))return false;
        break;
    }
    case 10:if(p.draft.master_percent!=100)return false;drag(volume,SDL_EVENT_MOUSE_BUTTON_UP,false,false);break;
    case 11:if(p.draft.master_percent!=100||!click_action(MenuAction::fullscreen,1))return false;break;
    case 12:if(p.draft.fullscreen==initial.fullscreen)return false;expected=MenuAction::fullscreen;*out=slider_key(m,SDL_SCANCODE_SPACE);break;
    case 13:if(p.draft.fullscreen!=initial.fullscreen)return false;expected=MenuAction::fullscreen;*out=slider_key(m,SDL_SCANCODE_RETURN);break;
    case 14:if(p.draft.fullscreen==initial.fullscreen||!click_action(MenuAction::cancel))return false;break;
    case 15:if(in_settings||!same_settings(c.settings,initial)||!click_action(MenuAction::settings))return false;break;
    case 16:drag(volume,SDL_EVENT_MOUSE_BUTTON_DOWN,true,p.draft.master_percent!=100);break;
    case 17:drag(volume,SDL_EVENT_MOUSE_BUTTON_UP,true,false);break;
    case 18:expected=volume;*out=slider_key(m,SDL_SCANCODE_LEFT);break;
    case 19:if(p.draft.master_percent!=(99/c.config->menu.volume_step)*c.config->menu.volume_step)return false;
        drag(foreground,SDL_EVENT_MOUSE_BUTTON_DOWN,false,p.draft.foreground!=p.minimum_foreground);break;
    case 20:if(p.draft.foreground!=p.minimum_foreground||p.draft.background>p.draft.foreground)return false;
        drag(foreground,SDL_EVENT_MOUSE_BUTTON_UP,false,false);break;
    case 21:drag(background,SDL_EVENT_MOUSE_BUTTON_DOWN,true,p.draft.background!=p.draft.foreground);break;
    case 22:drag(background,SDL_EVENT_MOUSE_BUTTON_UP,true,false);break;
    case 23:if(p.draft.background!=p.draft.foreground||!same_settings(c.settings,initial)||!click_action(MenuAction::apply))return false;break;
    case 24:{
        UserSettings reloaded{};
        if(in_settings||!same_settings(c.settings,p.draft)||settings_read(c.settings_path,c.config->max_catchup,c.match_config->step_ns,&reloaded)!=SettingsRead::ready||
           !same_settings(reloaded,c.settings))return false;
        puts("Settings: actual ECS slider capture across relayout, keyboard, checkbox activation, resize/focus-loss cancellation, draft Cancel, Apply and persisted reload PASS");
        *finished=true;return true;
    }
    default:return false;
    }
    return out->action==expected;
}

}
MenuResult main_menu(Client &c,RunOptions &o,SessionLaunchPaths &launch){
    status(c,"Main menu");
    c.config=nullptr;c.match_config=nullptr;
    if(!client_assets_load_catalog(c.assets,o.catalog))return MenuResult::error;
    c.config=client_config(c.assets);c.match_config=client_match_config(c.assets);
    const auto *catalog=client_session_catalog(c.assets);
    if(!catalog||!c.config||!c.match_config)return MenuResult::error;
    MenuTree m{};SettingsPage settings{};SessionPage session{};ConnectPage connect{};SavePage saves{};
    bool in_settings=false,in_session=false,in_connect=false,in_save=false,remote_session=false;
    // The catalog and view config remain retained while the menu's own
    // background lease is loaded. It is not part of match preload.
    if(!client_assets_load_menu_background(c.assets)){status(c,"Menu background asset failed");return MenuResult::error;}
    if(!session_page_open(session,c,*catalog)){
        client_assets_release_menu_background(c.assets);return MenuResult::error;
    }
    if(o.load_retry){
        if(!session_selection_restore(session.selection,launch,o)){status(c,"Saved session selection unavailable");session_page_close(session);client_assets_release_menu_background(c.assets);return MenuResult::error;}
        session.allow_load=true;snprintf(session.seed_bytes,sizeof(session.seed_bytes),"%u",o.map_seed);
        o.load_retry=false;in_save=true;
    }else if(o.remote_retry){
        bool found=false;
        for(uint32_t i=0;i<catalog->map_count;++i)if(!strcmp(catalog->maps[i].key,launch.map)){
            if(session_selection_map(session.selection,i)==SESSION_RESOLVE_OK&&
               (!o.generation_version||session_set_seed(session.selection.resolved,o.map_seed))){
                snprintf(session.seed_bytes,sizeof(session.seed_bytes),"%u",o.map_seed);found=true;break;
            }
        }
        if(!found){status(c,"Remote selection no longer available");session_page_close(session);client_assets_release_menu_background(c.assets);return MenuResult::error;}
        remote_session=true;in_connect=true;connect.failed=o.remote_failure;strcpy(connect.address,o.remote_address);
        snprintf(connect.port,sizeof(connect.port),"%u",unsigned(o.remote_port));
        o.remote_retry=false;
    }else if(o.generation_version){
        bool found=false;
        for(uint32_t i=0;i<catalog->map_count;++i)if(catalog->maps[i].generation_version==o.generation_version){
            if(session_selection_map(session.selection,i)==SESSION_RESOLVE_OK&&session_set_seed(session.selection.resolved,o.map_seed)){
                snprintf(session.seed_bytes,sizeof(session.seed_bytes),"%u",o.map_seed);found=true;break;
            }
        }
        if(!found){status(c,"No catalog map supports the requested generator");session_page_close(session);client_assets_release_menu_background(c.assets);return MenuResult::error;}
    }
    unsigned seed_smoke_step=0;
    MenuResult result=MenuResult::error;
    if((in_save?save_page_show(saves,c,true):in_connect?connect_page_show(connect,m,c,false,o.tls_trust&&o.principal):home(m,c,session))&&menu_tree_layout(in_save?saves.tree:m,c)){
        result=MenuResult::pending;
        unsigned diagnostic_step=0;
        UserSettings initial=c.settings;
        while(result==MenuResult::pending){
            const auto flags=SDL_GetWindowFlags(c.window.handle);
            pace_frame(c,flags);
            auto &active=in_save?saves.tree:in_session?session.tree:m;
            if(!menu_tree_layout(active,c)){result=MenuResult::error;break;}
            MenuIntent intent{};
            if(o.menu_smoke!=MenuSmoke::none){
                if(c.match||c.audio||c.render||c.present.ecs||!menu_tree_render(active,c)){result=MenuResult::error;break;}
                const bool capture_home=o.menu_smoke!=MenuSmoke::session&&o.menu_smoke!=MenuSmoke::seed&&o.menu_smoke!=MenuSmoke::settings&&o.menu_smoke!=MenuSmoke::connect&&o.menu_smoke!=MenuSmoke::connect_refusal&&diagnostic_step==0;
                const bool capture_settings=o.menu_smoke==MenuSmoke::settings&&in_settings&&diagnostic_step==1&&!c.config->menu.settings_help.present;
                if(o.capture_path&&(capture_home||capture_settings)&&!capture(c,o.capture_path)){result=MenuResult::error;break;}
                if(o.menu_smoke==MenuSmoke::connect||o.menu_smoke==MenuSmoke::connect_refusal){
                    if(o.menu_smoke==MenuSmoke::connect_refusal&&in_connect&&connect.failed){
                        if(c.match||c.present.ecs||c.audio||strcmp(connect.status,c.config->menu.connect_failed)||
                           (o.menu_world_capture&&!capture(c,o.menu_world_capture))){result=MenuResult::error;break;}
                        puts("Connect refusal: actual remote failure returned to retained menu without local simulation PASS");
                        result=MenuResult::exit;break;
                    }
                    switch(diagnostic_step++){
                    case 0:intent=click(active,MenuAction::connect,0);break;
                    case 1:if(!in_session||!remote_session){result=MenuResult::error;break;}intent=click(active,MenuAction::start,0);break;
                    case 2:if(!in_connect){result=MenuResult::error;break;}intent=field_text(active,MenuAction::address_change,"example.org");break;
                    case 3:{char port[16]{};snprintf(port,sizeof(port),"%u",unsigned(o.remote_port));intent=field_text(active,MenuAction::port_change,port);break;}
                    case 4:if(connect.validated_port){result=MenuResult::error;break;}intent=click(active,MenuAction::connect_submit,0);break;
                    case 5:if(!in_connect){result=MenuResult::error;break;}intent=field_text(active,MenuAction::address_change,*o.remote_address?o.remote_address:"localhost");break;
                    case 6:if(connect.validated_port!=o.remote_port||(o.capture_path&&!capture(c,o.capture_path))){result=MenuResult::error;break;}intent=click(active,MenuAction::connect_submit,0);break;
                    default:result=MenuResult::error;break;
                    }
                    if(result==MenuResult::error)break;
                }else if(o.menu_smoke==MenuSmoke::save||o.menu_smoke==MenuSmoke::load||o.menu_smoke==MenuSmoke::load_invalid){
                    if(in_save&&saves.error&&o.menu_smoke==MenuSmoke::load_invalid){
                        if(c.match||c.audio||c.present.ecs||(o.capture_path&&!capture(c,o.capture_path))){result=MenuResult::error;break;}
                        puts("Save menu: corrupt file rejected, no match/audio/presentation and retained retry page PASS");result=MenuResult::exit;break;
                    }
                    if(!in_session&&!in_save)intent=click(active,MenuAction::session,0);
                    else if(in_session){
                        const bool fixture_capture=o.equipment_capture||o.stain_capture;
                        if(fixture_capture&&catalog->mod_count&&!session.mods)intent=click(active,MenuAction::mod_page,0);
                        else if(fixture_capture&&catalog->mod_count&&session_selection_choice(session.selection,0)!=SessionModChoice::explicit_enabled)
                            intent=click(active,MenuAction::mod_toggle,0);
                        else intent=click(active,o.menu_smoke==MenuSmoke::save?MenuAction::start:MenuAction::save_page,0);
                    }
                    else{
                        if(!saves.count||strcmp(saves.slots[0].name,"smoke")||(o.capture_path&&!capture(c,o.capture_path))){result=MenuResult::error;break;}
                        intent=click(active,MenuAction::save_select,0);
                    }
                    if(intent.action==MenuAction::none||intent.action==MenuAction::error){result=MenuResult::error;break;}
                }else if(o.menu_smoke==MenuSmoke::settings){
                    if(in_settings&&diagnostic_step==1&&c.config->menu.settings_help.present&&!settings_hint_smoke(c,m,settings,o.capture_path)){
                        result=MenuResult::error;break;
                    }
                    bool finished=false;
                    if(!settings_smoke(c,m,settings,in_settings,initial,diagnostic_step,&intent,&finished)){
                        fprintf(stderr,"Settings slider diagnostic failed at step %u\n",diagnostic_step);result=MenuResult::error;break;
                    }
                    ++diagnostic_step;
                    if(finished){result=MenuResult::exit;break;}
                }else if(diagnostic_step++==0){
                    status(c,"Menu resize diagnostic");
                    if(!SDL_SetWindowSize(c.window.handle,960,640)||!SDL_SyncWindow(c.window.handle)){result=MenuResult::error;break;}
                    continue;
                }else if(!in_session){
                    const auto action=(o.menu_smoke==MenuSmoke::start||o.menu_smoke==MenuSmoke::session||o.menu_smoke==MenuSmoke::seed)?MenuAction::session:MenuAction::quit;
                    if(action==MenuAction::quit){
                        SDL_Event tab{};tab.type=SDL_EVENT_KEY_DOWN;tab.key.scancode=SDL_SCANCODE_TAB;
                        if(menu_tree_event(active,tab).action!=MenuAction::none){result=MenuResult::error;break;}
                        const auto *focused=static_cast<const MenuIntent *>(ecs::ecs_get_const(active.world,ui::ui_tree_focused(active.tree),active.intent));
                        if(!focused||focused->action!=MenuAction::session){result=MenuResult::error;break;}
                    }
                    if(click(active,action,0,true).action!=MenuAction::none){result=MenuResult::error;break;}
                    intent=action==MenuAction::quit?keyboard_exit(active,c,o.menu_keyboard_capture):click(active,action,0);
                    if(intent.action!=action){result=MenuResult::error;break;}
                    puts("Main menu: no match/audio, ECS input, resize, outside release PASS");
                }else{
                    // Injected catalogs with real alternative files exercise
                    // actual retained map/mod controls before launching.
                    MenuIntent target{MenuAction::start,0};
                    if(o.menu_smoke==MenuSmoke::seed){
                        uint32_t generated=UINT32_MAX;
                        for(uint32_t i=0;i<catalog->map_count;++i)if(catalog->maps[i].generation_version&&(!o.generation_version||o.generation_version==catalog->maps[i].generation_version)){generated=i;break;}
                        if(generated==UINT32_MAX){result=MenuResult::error;break;}
                        if(session.selection.map_index!=generated){
                            target=generated<session.map_offset?MenuIntent{MenuAction::map_page,-1}:
                                   generated>=session.map_offset+c.config->session_menu.rows?MenuIntent{MenuAction::map_page,1}:MenuIntent{MenuAction::map_select,int32_t(generated)};
                        }else if(seed_smoke_step<4){
                            if(!session.seed_field.generation){result=MenuResult::error;break;}
                            if(seed_smoke_step==0||seed_smoke_step==2){
                                SDL_Event gain{};gain.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
                                if(menu_tree_event(active,gain).action!=MenuAction::none||click(active,MenuAction::seed_change,0).action!=MenuAction::none||
                                   !SDL_TextInputActive(c.window.handle)){result=MenuResult::error;break;}
                                SDL_Event select{};select.type=SDL_EVENT_KEY_DOWN;select.key.scancode=SDL_SCANCODE_A;select.key.mod=SDL_KMOD_CTRL;
                                if(menu_tree_event(active,select).action!=MenuAction::none){result=MenuResult::error;break;}
                                SDL_Event text{};text.type=SDL_EVENT_TEXT_INPUT;text.text.text=seed_smoke_step==0?"4294967296":"junk 314159265";
                                if(!preedit_fixture(active,text.text.text)){result=MenuResult::error;break;}
                                puts("Map seed: IME preedit/Enter/Escape preserved committed numeric draft PASS");
                                intent=menu_tree_event(active,text);if(intent.action!=MenuAction::seed_change){result=MenuResult::error;break;}
                                if(seed_smoke_step==2){
                                    SDL_Event home{};home.type=SDL_EVENT_KEY_DOWN;home.key.scancode=SDL_SCANCODE_HOME;
                                    SDL_Event word=home;word.key.scancode=SDL_SCANCODE_RIGHT;word.key.mod=SDL_Keymod(SDL_KMOD_CTRL|SDL_KMOD_SHIFT);
                                    SDL_Event erase=home;erase.key.scancode=SDL_SCANCODE_DELETE;
                                    if(menu_tree_event(active,home).action!=MenuAction::none||menu_tree_event(active,word).action!=MenuAction::none){
                                        result=MenuResult::error;break;
                                    }
                                    intent=menu_tree_event(active,erase);
                                    if(intent.action!=MenuAction::seed_change){result=MenuResult::error;break;}
                                }
                            }else if(seed_smoke_step==1){
                                if(session.seed_valid){result=MenuResult::error;break;}
                                intent=click(active,MenuAction::start,0);
                                if(intent.action!=MenuAction::start){result=MenuResult::error;break;}
                            }else{
                                if(!session.seed_valid||session.selection.resolved.seed!=314159265){result=MenuResult::error;break;}
                                if(o.capture_path&&!capture(c,o.capture_path)){result=MenuResult::error;break;}
                                intent=click(active,MenuAction::start,0);
                                if(intent.action!=MenuAction::start){result=MenuResult::error;break;}
                                puts("Seed menu: retained field, SDL text/select-all/word editing, overflow rejected, valid seed accepted PASS");
                            }
                            ++seed_smoke_step;target={};
                        }
                    }else if(o.menu_smoke==MenuSmoke::session&&!o.equipment_capture&&catalog->map_count>1&&session.selection.map_index!=1){
                        target=session.map_offset+c.config->session_menu.rows<=1?MenuIntent{MenuAction::map_page,1}:MenuIntent{MenuAction::map_select,1};
                    }else if(catalog->mod_count&&!session.mods)target={MenuAction::mod_page,0};
                    else if(catalog->mod_count&&session_selection_choice(session.selection,0)!=SessionModChoice::explicit_enabled)target={MenuAction::mod_toggle,0};
                    if(target.action==MenuAction::start&&o.menu_smoke==MenuSmoke::session&&o.capture_path&&!capture(c,o.capture_path)){
                        result=MenuResult::error;break;
                    }
                    if(target.action!=MenuAction::none){
                        intent=click(active,target.action,target.index);
                        if(intent.action!=target.action||intent.index!=target.index){result=MenuResult::error;break;}
                    }
                }
            }else{
                SDL_Event e{};
                while(intent.action==MenuAction::none&&SDL_PollEvent(&e)){
                    if((e.type==SDL_EVENT_WINDOW_RESIZED||e.type==SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)&&!menu_tree_layout(active,c)){intent={MenuAction::error};break;}
                    intent=menu_tree_event(active,e);
                }
            }
            if(intent.action==MenuAction::error){result=MenuResult::error;break;}
            if(intent.action==MenuAction::quit){result=MenuResult::exit;break;}
            if(in_save){
                const auto action=save_page_intent(saves,c,intent);
                if(action.action==MenuAction::error){result=MenuResult::error;break;}
                if(action.action==MenuAction::save_select){
                    if(!session_selection_launch(session.selection,launch,o)){result=MenuResult::error;break;}
                    strcpy(o.load_slot,saves.slots[action.index].name);result=MenuResult::start;break;
                }
                if(action.action==MenuAction::back){save_page_close(saves);in_save=false;in_session=true;
                    if(!session_page_show(session,c)){result=MenuResult::error;break;}continue;}
            }else if(in_connect){
                const auto action=connect_page_intent(connect,m,c,intent);
                if(action.action==MenuAction::error){result=MenuResult::error;break;}
                if(action.action==MenuAction::connect_submit){
                    if(!session_selection_launch(session.selection,launch,o)||!connect.validated_port||session.selection.resolved.mod_count||session.selection.resolved.inventory_profile!=SessionInventoryProfile::legacy){result=MenuResult::error;break;}
                    o.remote_port=connect.validated_port;strcpy(o.remote_address,connect.address);
                    if(o.menu_smoke==MenuSmoke::connect||o.menu_smoke==MenuSmoke::connect_refusal)printf("Connect menu: actual ECS text fields, invalid remote address rejected, valid %s port selected PASS\n",o.remote_address);
                    result=MenuResult::connect;break;
                }
                if(action.action==MenuAction::back){connect_page_hide(connect,m);in_connect=false;in_session=true;
                    if(!session_page_show(session,c)){result=MenuResult::error;break;}continue;}
            }else if(in_settings){
                const auto action=settings_page_action(settings,m,c,intent);
                if(action==SettingsAction::error){result=MenuResult::error;break;}
                if(action==SettingsAction::back){
                    menu_tree_destroy(m);in_settings=false;
                    if(!home(m,c,session)){result=MenuResult::error;break;}
                    continue;
                }
            }else if(in_session){
                const auto action=session_page_intent(session,c,intent);
                if(action.action==MenuAction::error||(o.menu_smoke!=MenuSmoke::none&&session.status!=SESSION_RESOLVE_OK)){result=MenuResult::error;break;}
                if(action.action==MenuAction::save_page){
                    if(remote_session||!session.allow_load){result=MenuResult::error;break;}
                    session_page_hide(session);in_session=false;in_save=true;
                    if(!save_page_show(saves,c,false)){result=MenuResult::error;break;}continue;
                }
                if(action.action==MenuAction::start){
                    o.load_slot[0]=0;
                    if(remote_session){
                        session_page_hide(session);in_session=false;in_connect=true;
                        if(!connect_page_show(connect,m,c,(session.selection.resolved.mod_count!=0||session.selection.resolved.inventory_profile!=SessionInventoryProfile::legacy),o.tls_trust&&o.principal)){result=MenuResult::error;break;}
                        continue;
                    }
                    if(!session_selection_launch(session.selection,launch,o)){result=MenuResult::error;break;}
                    printf("Session: %s (%u resolved mods), scenario=%s match=%s economy=%s\n",
                           session.selection.resolved.map->key,session.selection.resolved.mod_count,o.scenario,o.match,o.economy);
                    printf("Session selection fingerprint=%016llx\n",(unsigned long long)session_selection_fingerprint(session.selection.resolved));
                    result=MenuResult::start;break;
                }
                if(action.action==MenuAction::back){
                    session_page_hide(session);in_session=false;remote_session=false;
                    if(!home(m,c,session)){result=MenuResult::error;break;}
                    continue;
                }
            }else if(intent.action==MenuAction::session||intent.action==MenuAction::connect){
                remote_session=intent.action==MenuAction::connect;session.allow_load=!remote_session;menu_tree_destroy(m);in_session=true;
                if(!session_page_show(session,c)){result=MenuResult::error;break;}
                continue;
            }else if(intent.action==MenuAction::back){result=MenuResult::exit;break;}
            else if(intent.action==MenuAction::settings){
                menu_tree_destroy(m);in_settings=true;
                if(!settings_page_create(settings,m,c)){result=MenuResult::error;break;}
                continue;
            }
            if(o.menu_smoke!=MenuSmoke::none||flags&SDL_WINDOW_MINIMIZED||c.w<=0||c.h<=0||c.pw<=0||c.ph<=0)continue;
            if(!menu_tree_layout(active,c)||!menu_tree_render(active,c)||!pl::window_present(c.window,&c.window_error))result=MenuResult::error;
        }
    }
    if(in_connect)connect_page_hide(connect,m);
    save_page_close(saves);session_page_close(session);menu_tree_destroy(m);
    // Destroy the retained UI trees before dropping their texture lease.
    if(!client_assets_release_menu_background(c.assets))return MenuResult::error;
    return result;
}
}
