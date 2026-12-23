#include "client/ui/main_menu.hpp"
#include "client/app/util.hpp"
#include "client/render/render.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/graphics/device.hpp"
#include <GL/glew.h>
namespace veingine::examples::veinbash::client {
namespace {
struct Menu {
    ecs::EcsWorld *world{};
    ui::UiTree *tree{};
    ui::UiComponents ids{};ecs::EcsComponent intent{};
    ecs::EcsEntity buttons[2]{};
    ui::UiInput input{};
    int width{},height{};bool presented{};
};
template<typename T>bool add(Menu &m,ecs::EcsEntity entity,ecs::EcsComponent id,const T &value){
    const auto result=ecs::ecs_add(m.world,entity,id,&value);
    if(result!=ecs::ECS_OK)fprintf(stderr,"Menu ECS component %u: %d\n",unsigned(id),int(result));
    return result==ecs::ECS_OK;
}
bool node(Menu &m,ui::Node n,ecs::EcsEntity parent,int32_t order,ecs::EcsEntity *out){
    const auto result=ui::ui_node_spawn(m.world,m.ids,n,{parent,order},out);
    if(result!=ecs::ECS_OK)fprintf(stderr,"Menu ECS node: %d\n",int(result));
    return result==ecs::ECS_OK;
}
bool label(Menu &m,Client &c,ecs::EcsEntity e,const char *s,float size,ui::UiColor tint){
    const ui::Text text{s,strlen(s)};
    return add(m,e,m.ids.text,text)&&add(m,e,m.ids.text_font,ui::TextFont{&c.font.font,size})&&
           add(m,e,m.ids.text_color,ui::TextColor{tint})&&add(m,e,m.ids.text_layout,ui::TextLayout{ui::TextAlign::Center,true});
}
bool artwork(Menu &m,Client &c,ecs::EcsEntity e,HudFrame frame){
    const auto &a=c.config->hud_art;
    const auto *tex=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    if(!tex){status(c,"Menu artwork lease missing");return false;}
    const float n=float(a.tile_size-2*a.padding);
    return add(m,e,m.ids.image,ui::ImageNode{tex->id,hud_tile_uv(a,a.frame[frame]),{n,n},{1,1,1,1}});
}
bool create(Menu &m,Client &c){
    status(c,"Create retained menu ECS");
    // Six retained nodes; the only authority is the eventual explicit menu intent.
    m.world=ecs::ecs_create({6,ui::ui_component_count()+1,8});
    m.tree=ui::ui_tree_create({6,1,0});
    if(!m.world||!m.tree)return false;
    const auto registered=ui::ui_register_components(m.world,&m.ids);
    if(registered!=ecs::ECS_OK){snprintf(c.status,sizeof(c.status),"Menu UI registration status %d",int(registered));return false;}
    const auto intent=ecs::ecs_register(m.world,{sizeof(MenuResult),alignof(MenuResult),ecs::ECS_SPARSE},&m.intent);
    if(intent!=ecs::ECS_OK){snprintf(c.status,sizeof(c.status),"Menu intent registration status %d",int(intent));return false;}
    status(c,"Populate retained menu nodes");
    const auto &palette=c.config->colors;const auto &style=c.config->menu;
    ui::Node root{};root.width=root.height=ui::percent(100);
    root.flex_direction=ui::FlexDirection::Column;root.align_items=ui::Align::Center;root.justify_content=ui::Justify::Center;
    ecs::EcsEntity r{};
    if(!node(m,root,{},0,&r)||!add(m,r,m.ids.background,ui::BackgroundColor{color(palette.clear)}))return false;
    ui::Node panel{};panel.width=ui::percent(float(style.width_percent));panel.max_width=ui::px(float(style.max_width));panel.height=ui::px(float(style.height));
    panel.align_items=ui::Align::Stretch;panel.flex_direction=ui::FlexDirection::Column;
    panel.justify_content=ui::Justify::Center;panel.padding=ui::all(ui::px(float(style.padding)));panel.row_gap=ui::px(float(style.gap));
    ecs::EcsEntity p{};
    // The textured inset is an authored atlas tile, not a new game renderer.
    if(!node(m,panel,r,0,&p)||!artwork(m,c,p,HUD_PANEL))return false;
    ui::Node title{};title.height=ui::px(float(style.title_height));
    ecs::EcsEntity t{},map{};
    if(!node(m,title,p,0,&t)||!label(m,c,t,style.title,float(style.title_font),color(palette.ui_accent)))return false;
    title.height=ui::px(float(style.map_height));
    if(!node(m,title,p,1,&map)||!label(m,c,map,c.config->scenario_title,float(style.map_font),color(palette.ui_text)))return false;
    ui::Node button{};button.height=ui::px(float(style.button_height));
    const char *labels[]{style.start,style.exit};
    const MenuResult intents[]{MenuResult::start,MenuResult::exit};
    for(int i=0;i<2;++i){
        auto &e=m.buttons[i];
        if(!node(m,button,p,i+2,&e)||!artwork(m,c,e,HUD_SLOT)||!label(m,c,e,labels[i],float(style.button_font),color(palette.ui_text))||
           !add(m,e,m.ids.interaction,ui::Interaction{})||!add(m,e,m.intent,intents[i]))return false;
    }
    return true;
}
bool layout(Menu &m,Client &c){
    if(!pl::window_sizes(c.window,&c.w,&c.h,&c.pw,&c.ph)){status(c,SDL_GetError());return false;}
    if(c.w<=0||c.h<=0||c.pw<=0||c.ph<=0){m.presented=false;return true;}
    if(m.width==c.w&&m.height==c.h)return true;
    const auto laid=ui::ui_tree_layout(m.tree,m.world,m.ids,{0,0,float(c.w),float(c.h)});
    if(laid!=ui::TREE_OK){snprintf(c.status,sizeof(c.status),"Menu layout status %d",int(laid));return false;}
    m.width=c.w;m.height=c.h;m.presented=false;
    m.input={{-1,-1},0,false,false,true,0,nullptr,0};
    const auto interacted=ui::ui_tree_interact(m.tree,m.input);
    if(interacted!=ui::TREE_OK)snprintf(c.status,sizeof(c.status),"Menu layout input status %d",int(interacted));
    return interacted==ui::TREE_OK;
}
MenuResult pointer(Menu &m,const ui::UiInput &in){
    if(!m.presented)return MenuResult::pending;
    if(ui::ui_tree_interact(m.tree,in)!=ui::TREE_OK)return MenuResult::error;
    for(int i=0;i<2;++i){
        const auto *state=static_cast<const ui::Interaction *>(ecs::ecs_get_const(m.world,m.buttons[i],m.ids.interaction));
        if(!state)return MenuResult::error;
        auto *im=static_cast<ui::ImageNode *>(ecs::ecs_get(m.world,m.buttons[i],m.ids.image));
        if(!im)return MenuResult::error;
        const float tone=state->held?.68f:state->hovered?1.f:.82f;
        im->tint={tone,tone,tone,1};
        if(state->clicked){
            const auto *intent=static_cast<const MenuResult *>(ecs::ecs_get_const(m.world,m.buttons[i],m.intent));
            return intent&&(*intent==MenuResult::start||*intent==MenuResult::exit)?*intent:MenuResult::error;
        }
    }
    return MenuResult::pending;
}
MenuResult event(Menu &m,const SDL_Event &ev){
    if(ev.type==SDL_EVENT_QUIT||ev.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED||
       (ev.type==SDL_EVENT_KEY_DOWN&&ev.key.scancode==SDL_SCANCODE_ESCAPE))return MenuResult::exit;
    auto &in=m.input;in.left_pressed=in.left_released=false;
    if(ev.type==SDL_EVENT_MOUSE_MOTION)in.mouse={ev.motion.x,ev.motion.y};
    else if((ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN||ev.type==SDL_EVENT_MOUSE_BUTTON_UP)&&ev.button.button==SDL_BUTTON_LEFT){
        in.mouse={ev.button.x,ev.button.y};in.left_down=ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN;
        in.left_pressed=in.left_down;in.left_released=!in.left_down;
    }else if(ev.type==SDL_EVENT_WINDOW_FOCUS_LOST){
        in.mouse={-1,-1};in.left_down=false;in.left_released=true;
    }else return MenuResult::pending;
    return pointer(m,in);
}
bool render(Menu &m,Client &c){
    gfx::target_bind(nullptr);glDisable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glDisable(GL_FRAMEBUFFER_SRGB);
    const auto *bg=c.config->colors.clear;glClearColor(bg[0],bg[1],bg[2],1);glClear(GL_COLOR_BUFFER_BIT);
    ui::UiDrawData draw{};
    status(c,"Begin retained menu draw");
    if(ui::ui_begin(c.hud,{0,0,float(c.w),float(c.h)},{})!=ui::UI_OK)return false;
    const auto tree_status=ui::ui_tree_draw(m.tree,c.hud);
    if(tree_status!=ui::TREE_OK){snprintf(c.status,sizeof(c.status),"Menu draw tree status %d",int(tree_status));return false;}
    status(c,"Publish retained menu draw data");
    if(ui::ui_end(c.hud)!=ui::UI_OK||ui::ui_draw_data(c.hud,&draw)!=ui::UI_OK)return false;
    status(c,"Render menu framebuffer");
    const bool ok=ug::ui_gl_draw(&c.hud_gl,draw,c.w,c.h,{0,0,c.pw,c.ph},&c.error);
    m.presented=ok;return ok;
}
MenuResult smoke(Menu &m,Client &c,const RunOptions &o){
    if(c.match||c.audio||c.render||c.present.ecs){status(c,"Unexpected game state before menu");return MenuResult::error;}
    if(!render(m,c))return MenuResult::error;
    if(o.capture_path&&!capture(c,o.capture_path)){status(c,"Capture menu framebuffer failed");return MenuResult::error;}
    // Actual window resize followed by fresh layout; press/release through exactly
    // the same SDL event adapter as the ordinary menu (including outside release).
    if(!SDL_SetWindowSize(c.window.handle,960,640)||!SDL_SyncWindow(c.window.handle)){snprintf(c.status,sizeof(c.status),"Menu resize: %s",SDL_GetError());return MenuResult::error;}
    if(!layout(m,c))return MenuResult::error;
    pace_frame(c,SDL_GetWindowFlags(c.window.handle));
    if(!render(m,c))return MenuResult::error;
    status(c,"Menu click/capture test");
    const int target=o.menu_smoke==MenuSmoke::start?0:1;
    const auto *rect=static_cast<const ui::ComputedNode *>(ecs::ecs_get_const(m.world,m.buttons[target],m.ids.computed));
    if(!rect||!rect->visible||rect->rect.width<=0||rect->rect.height<=0)return MenuResult::error;
    SDL_Event e{};e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.button=SDL_BUTTON_LEFT;
    e.button.x=rect->rect.x+rect->rect.width*.5f;e.button.y=rect->rect.y+rect->rect.height*.5f;
    if(event(m,e)!=MenuResult::pending)return MenuResult::error;
    const float x=e.button.x,y=e.button.y;
    e.type=SDL_EVENT_MOUSE_BUTTON_UP;e.button.x=e.button.y=0;
    if(event(m,e)!=MenuResult::pending)return MenuResult::error;
    e.type=SDL_EVENT_MOUSE_BUTTON_DOWN;e.button.x=x;e.button.y=y;
    if(event(m,e)!=MenuResult::pending)return MenuResult::error;
    e.type=SDL_EVENT_MOUSE_BUTTON_UP;
    const auto result=event(m,e);
    if(result!=(target==0?MenuResult::start:MenuResult::exit))return MenuResult::error;
    puts("Main menu: no match/audio, ECS input, resize, outside release PASS");
    return result;
}
}
MenuResult main_menu(Client &c,const RunOptions &o){
    status(c,"Main menu");
    Menu m{};MenuResult result=MenuResult::error;
    if(create(m,c)&&layout(m,c)){
        result=MenuResult::pending;
        while(result==MenuResult::pending){
            const auto flags=SDL_GetWindowFlags(c.window.handle);
            pace_frame(c,flags);
            if(!layout(m,c)){result=MenuResult::error;break;}
            if(o.menu_smoke!=MenuSmoke::none){result=smoke(m,c,o);break;}
            SDL_Event e{};
            while(result==MenuResult::pending&&SDL_PollEvent(&e)){
                if(e.type==SDL_EVENT_WINDOW_RESIZED&&!layout(m,c)){result=MenuResult::error;break;}
                result=event(m,e);
            }
            if(result!=MenuResult::pending)break;
            if(flags&SDL_WINDOW_MINIMIZED||c.w<=0||c.h<=0||c.pw<=0||c.ph<=0)continue;
            if(!render(m,c)||!pl::window_present(c.window,&c.window_error))result=MenuResult::error;
        }
    }
    ui::ui_tree_destroy(m.tree);ecs::ecs_destroy(m.world);
    return result;
}
}
