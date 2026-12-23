#include "client/ui/main_menu.hpp"
#include "client/ui/menu_tree.hpp"
#include "client/ui/settings_page.hpp"
#include "client/ui/session_page.hpp"
#include "client/app/util.hpp"
#include "client/render/render.hpp"
#include "veingine/ecs/query.hpp"
namespace veingine::examples::veinbash::client {
namespace {
bool home(MenuTree &m,Client &c,const SessionPage &session){
    const auto &style=c.config->menu;
    if(!menu_tree_create(m,c,7))return false;
    ecs::EcsEntity p{},t{},map{};
    if(!menu_tree_panel(m,c,float(style.height),&p))return false;
    ui::Node title{};title.height=ui::px(float(style.title_height));
    if(!menu_tree_node(m,title,p,0,&t)||!menu_tree_label(m,c,t,style.title,float(style.title_font),color(c.config->colors.ui_accent)))return false;
    title.height=ui::px(float(style.map_height));
    if(!menu_tree_node(m,title,p,1,&map)||!menu_tree_label(m,c,map,session.selection.resolved.map->name,float(style.map_font),color(c.config->colors.ui_text)))return false;
    ui::Node b{};b.height=ui::px(float(style.button_height));
    return menu_tree_button(m,c,b,p,2,style.start,float(style.button_font),{MenuAction::session})&&
           menu_tree_button(m,c,b,p,3,style.settings,float(style.button_font),{MenuAction::settings})&&
           menu_tree_button(m,c,b,p,4,style.exit,float(style.button_font),{MenuAction::quit});
}
MenuIntent click(MenuTree &m,MenuAction target,int32_t index,bool outside=false){
    ecs::EcsQuery q{};
    if(ecs::ecs_query_begin(m.world,{&m.intent,1},{},&q)!=ecs::ECS_OK)return {MenuAction::error};
    ecs::EcsBatch b{};ecs::EcsStatus result;ui::UiRect rect{};bool found=false;
    while((result=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];const auto *a=static_cast<const MenuIntent *>(ecs::ecs_get_const(m.world,e,m.intent));
            if(a&&a->action==target&&a->index==index){
                const auto *n=static_cast<const ui::ComputedNode *>(ecs::ecs_get_const(m.world,e,m.ids.computed));
                if(found||!n||!n->visible||n->rect.width<=0||n->rect.height<=0)return {MenuAction::error};
                rect=n->rect;found=true;
            }
        }
    if(result!=ecs::ECS_END||!found)return {MenuAction::error};
    SDL_Event e{};e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.button=SDL_BUTTON_LEFT;
    e.button.x=rect.x+rect.width*.5f;e.button.y=rect.y+rect.height*.5f;
    if(menu_tree_event(m,e).action!=MenuAction::none)return {MenuAction::error};
    e.type=SDL_EVENT_MOUSE_BUTTON_UP;
    if(outside)e.button.x=e.button.y=0;
    return menu_tree_event(m,e);
}
}
MenuResult main_menu(Client &c,RunOptions &o,SessionLaunchPaths &launch){
    status(c,"Main menu");
    c.config=nullptr;c.match_config=nullptr;
    if(!client_assets_load_catalog(c.assets,o.catalog))return MenuResult::error;
    c.config=client_config(c.assets);c.match_config=client_match_config(c.assets);
    const auto *catalog=client_session_catalog(c.assets);
    if(!catalog||!c.config||!c.match_config)return MenuResult::error;
    MenuTree m{};SettingsPage settings{};SessionPage session{};bool in_settings=false,in_session=false;
    // The catalog and view config remain retained while the menu's own
    // background lease is loaded. It is not part of match preload.
    if(!client_assets_load_menu_background(c.assets)){status(c,"Menu background asset failed");return MenuResult::error;}
    if(!session_page_open(session,c,*catalog)){
        client_assets_release_menu_background(c.assets);return MenuResult::error;
    }
    MenuResult result=MenuResult::error;
    if(home(m,c,session)&&menu_tree_layout(m,c)){
        result=MenuResult::pending;
        unsigned diagnostic_step=0;
        UserSettings initial=c.settings;
        while(result==MenuResult::pending){
            const auto flags=SDL_GetWindowFlags(c.window.handle);
            pace_frame(c,flags);
            auto &active=in_session?session.tree:m;
            if(!menu_tree_layout(active,c)){result=MenuResult::error;break;}
            MenuIntent intent{};
            if(o.menu_smoke!=MenuSmoke::none){
                if(c.match||c.audio||c.render||c.present.ecs||!menu_tree_render(active,c)){result=MenuResult::error;break;}
                const bool capture_home=o.menu_smoke!=MenuSmoke::session&&o.menu_smoke!=MenuSmoke::settings&&diagnostic_step==0;
                const bool capture_settings=o.menu_smoke==MenuSmoke::settings&&in_settings&&diagnostic_step==1;
                if(o.capture_path&&(capture_home||capture_settings)&&!capture(c,o.capture_path)){result=MenuResult::error;break;}
                if(o.menu_smoke==MenuSmoke::settings){
                    // Exercise actual ECS clicks: Cancel must not change the live
                    // settings; Apply writes and publishes the selected volume.
                    static constexpr MenuIntent actions[]{{MenuAction::settings},{MenuAction::volume_step,-1},{MenuAction::fullscreen,1},{MenuAction::cancel},
                        {MenuAction::settings},{MenuAction::volume_step,-1},{MenuAction::foreground_step,-1},{MenuAction::apply}};
                    if(diagnostic_step==4&&(c.settings.master_percent!=initial.master_percent||c.settings.fullscreen!=initial.fullscreen)){result=MenuResult::error;break;}
                    if(diagnostic_step==sizeof(actions)/sizeof(*actions)){
                        UserSettings reloaded{};
                        const auto expected=initial.master_percent>c.config->menu.volume_step?initial.master_percent-c.config->menu.volume_step:0;
                        if(in_settings||c.settings.master_percent!=expected||
                           settings_read(c.settings_path,c.config->max_catchup,c.match_config->step_ns,&reloaded)!=SettingsRead::ready||
                           reloaded.master_percent!=expected||reloaded.foreground!=c.settings.foreground||reloaded.fullscreen!=initial.fullscreen){result=MenuResult::error;break;}
                        puts("Settings: actual ECS edit, Cancel, Apply and persisted reload PASS");
                        result=MenuResult::exit;break;
                    }
                    const auto action=actions[diagnostic_step++];
                    intent=click(m,action.action,action.index);
                    if(intent.action!=action.action||intent.index!=action.index){result=MenuResult::error;break;}
                }else if(diagnostic_step++==0){
                    status(c,"Menu resize diagnostic");
                    if(!SDL_SetWindowSize(c.window.handle,960,640)||!SDL_SyncWindow(c.window.handle)){result=MenuResult::error;break;}
                    continue;
                }else if(!in_session){
                    const auto action=(o.menu_smoke==MenuSmoke::start||o.menu_smoke==MenuSmoke::session)?MenuAction::session:MenuAction::quit;
                    if(click(active,action,0,true).action!=MenuAction::none){result=MenuResult::error;break;}
                    intent=click(active,action,0);
                    if(intent.action!=action){result=MenuResult::error;break;}
                    puts("Main menu: no match/audio, ECS input, resize, outside release PASS");
                }else{
                    // Injected catalogs with real alternative files exercise
                    // actual retained map/mod controls before launching.
                    MenuIntent target{MenuAction::start,0};
                    if(catalog->map_count>1&&session.selection.map_index!=1){
                        target=session.map_offset+c.config->session_menu.rows<=1?MenuIntent{MenuAction::map_page,1}:MenuIntent{MenuAction::map_select,1};
                    }else if(catalog->mod_count&&!session.mods)target={MenuAction::mod_page,0};
                    else if(catalog->mod_count&&session_selection_choice(session.selection,0)!=SessionModChoice::explicit_enabled)target={MenuAction::mod_toggle,0};
                    if(target.action==MenuAction::start&&o.menu_smoke==MenuSmoke::session&&o.capture_path&&!capture(c,o.capture_path)){
                        result=MenuResult::error;break;
                    }
                    intent=click(active,target.action,target.index);
                    if(intent.action!=target.action||intent.index!=target.index){result=MenuResult::error;break;}
                }
            }else{
                SDL_Event e{};
                while(intent.action==MenuAction::none&&SDL_PollEvent(&e)){
                    if(e.type==SDL_EVENT_WINDOW_RESIZED&&!menu_tree_layout(active,c)){intent={MenuAction::error};break;}
                    intent=menu_tree_event(active,e);
                }
            }
            if(intent.action==MenuAction::error){result=MenuResult::error;break;}
            if(intent.action==MenuAction::quit){result=MenuResult::exit;break;}
            if(in_settings){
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
                if(action.action==MenuAction::start){
                    if(!session_selection_launch(session.selection,launch,o)){result=MenuResult::error;break;}
                    printf("Session: %s (%u resolved mods), scenario=%s match=%s economy=%s\n",
                           session.selection.resolved.map->key,session.selection.resolved.mod_count,o.scenario,o.match,o.economy);
                    result=MenuResult::start;break;
                }
                if(action.action==MenuAction::back){
                    session_page_hide(session);in_session=false;
                    if(!home(m,c,session)){result=MenuResult::error;break;}
                    continue;
                }
            }else if(intent.action==MenuAction::session){
                menu_tree_destroy(m);in_session=true;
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
    session_page_close(session);menu_tree_destroy(m);
    // Destroy the retained UI trees before dropping their texture lease.
    if(!client_assets_release_menu_background(c.assets))return MenuResult::error;
    return result;
}
}
