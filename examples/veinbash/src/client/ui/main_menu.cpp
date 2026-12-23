#include "client/ui/main_menu.hpp"
#include "client/ui/menu_tree.hpp"
#include "client/ui/settings_page.hpp"
#include "client/app/util.hpp"
#include "client/render/render.hpp"
#include "veingine/ecs/query.hpp"
namespace veingine::examples::veinbash::client {
namespace {
bool home(MenuTree &m,Client &c){
    const auto &style=c.config->menu;
    if(!menu_tree_create(m,c,7))return false;
    ecs::EcsEntity p{},t{},map{};
    if(!menu_tree_panel(m,c,float(style.height),&p))return false;
    ui::Node title{};title.height=ui::px(float(style.title_height));
    if(!menu_tree_node(m,title,p,0,&t)||!menu_tree_label(m,c,t,style.title,float(style.title_font),color(c.config->colors.ui_accent)))return false;
    title.height=ui::px(float(style.map_height));
    if(!menu_tree_node(m,title,p,1,&map)||!menu_tree_label(m,c,map,c.config->scenario_title,float(style.map_font),color(c.config->colors.ui_text)))return false;
    ui::Node b{};b.height=ui::px(float(style.button_height));
    return menu_tree_button(m,c,b,p,2,style.start,float(style.button_font),{MenuAction::start})&&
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
MenuResult main_menu(Client &c,const RunOptions &o){
    status(c,"Main menu");
    MenuTree m{};SettingsPage settings{};bool in_settings=false;
    MenuResult result=MenuResult::error;
    if(home(m,c)&&menu_tree_layout(m,c)){
        result=MenuResult::pending;
        unsigned diagnostic_step=0;
        UserSettings initial=c.settings;
        while(result==MenuResult::pending){
            const auto flags=SDL_GetWindowFlags(c.window.handle);
            pace_frame(c,flags);
            if(!menu_tree_layout(m,c)){result=MenuResult::error;break;}
            MenuIntent intent{};
            if(o.menu_smoke!=MenuSmoke::none){
                if(c.match||c.audio||c.render||c.present.ecs||!menu_tree_render(m,c)){result=MenuResult::error;break;}
                if(o.capture_path&&diagnostic_step==0&&!capture(c,o.capture_path)){result=MenuResult::error;break;}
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
                }else{
                    const auto action=o.menu_smoke==MenuSmoke::start?MenuAction::start:MenuAction::quit;
                    if(click(m,action,0,true).action!=MenuAction::none){result=MenuResult::error;break;}
                    intent=click(m,action,0);
                    if(intent.action!=action){result=MenuResult::error;break;}
                    puts("Main menu: no match/audio, ECS input, resize, outside release PASS");
                }
            }else{
                SDL_Event e{};
                while(intent.action==MenuAction::none&&SDL_PollEvent(&e)){
                    if(e.type==SDL_EVENT_WINDOW_RESIZED&&!menu_tree_layout(m,c)){intent={MenuAction::error};break;}
                    intent=menu_tree_event(m,e);
                }
            }
            if(intent.action==MenuAction::error){result=MenuResult::error;break;}
            if(intent.action==MenuAction::quit){result=MenuResult::exit;break;}
            if(in_settings){
                const auto action=settings_page_action(settings,m,c,intent);
                if(action==SettingsAction::error){result=MenuResult::error;break;}
                if(action==SettingsAction::back){
                    menu_tree_destroy(m);in_settings=false;
                    if(!home(m,c)){result=MenuResult::error;break;}
                    continue;
                }
            }else if(intent.action==MenuAction::start){result=MenuResult::start;break;}
            else if(intent.action==MenuAction::back){result=MenuResult::exit;break;}
            else if(intent.action==MenuAction::settings){
                menu_tree_destroy(m);in_settings=true;
                if(!settings_page_create(settings,m,c)){result=MenuResult::error;break;}
                continue;
            }
            if(o.menu_smoke!=MenuSmoke::none||flags&SDL_WINDOW_MINIMIZED||c.w<=0||c.h<=0||c.pw<=0||c.ph<=0)continue;
            if(!menu_tree_layout(m,c)||!menu_tree_render(m,c)||!pl::window_present(c.window,&c.window_error))result=MenuResult::error;
        }
    }
    menu_tree_destroy(m);return result;
}
}
