#include "client/ui/menu_tree.hpp"
#include "client/app/util.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/graphics/device.hpp"
#include <GL/glew.h>
namespace veingine::examples::veinbash::client {
template<typename T>bool add(MenuTree &m,ecs::EcsEntity entity,ecs::EcsComponent id,const T &value){
    const auto result=ecs::ecs_add(m.world,entity,id,&value);
    if(result!=ecs::ECS_OK)fprintf(stderr,"Menu ECS component %u: %d\n",unsigned(id),int(result));
    return result==ecs::ECS_OK;
}
bool menu_tree_node(MenuTree &m,ui::Node n,ecs::EcsEntity parent,int32_t order,ecs::EcsEntity *out){
    const auto result=ui::ui_node_spawn(m.world,m.ids,n,{parent,order},out);
    if(result!=ecs::ECS_OK)fprintf(stderr,"Menu ECS node: %d\n",int(result));
    return result==ecs::ECS_OK;
}
bool menu_tree_label(MenuTree &m,Client &c,ecs::EcsEntity e,const char *s,float size,ui::UiColor tint){
    const ui::Text text{s,strlen(s)};
    return add(m,e,m.ids.text,text)&&add(m,e,m.ids.text_font,ui::TextFont{&c.font.font,size})&&
           add(m,e,m.ids.text_color,ui::TextColor{tint})&&add(m,e,m.ids.text_layout,ui::TextLayout{ui::TextAlign::Center,true});
}
bool menu_tree_art(MenuTree &m,Client &c,ecs::EcsEntity e,HudFrame frame){
    const auto &a=c.config->hud_art;
    const auto *tex=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    if(!tex){status(c,"Menu artwork lease missing");return false;}
    const float n=float(a.tile_size-2*a.padding);
    return add(m,e,m.ids.image,ui::ImageNode{tex->id,hud_tile_uv(a,a.frame[frame]),{n,n},{1,1,1,1}});
}
bool menu_tree_create(MenuTree &m,Client &c,uint32_t capacity){
    status(c,"Create retained menu ECS");
    if(m.world||m.tree||!capacity)return false;
    m.world=ecs::ecs_create({capacity,ui::ui_component_count()+1,8});
    m.tree=ui::ui_tree_create({capacity,1,0});
    return m.world&&m.tree&&ui::ui_register_components(m.world,&m.ids)==ecs::ECS_OK&&
           ecs::ecs_register(m.world,{sizeof(MenuIntent),alignof(MenuIntent),ecs::ECS_SPARSE},&m.intent)==ecs::ECS_OK;
}
void menu_tree_destroy(MenuTree &m){ui::ui_tree_destroy(m.tree);ecs::ecs_destroy(m.world);m={};}
bool menu_tree_panel(MenuTree &m,Client &c,float height,ecs::EcsEntity *out){
    const auto &style=c.config->menu;
    ui::Node root{};root.width=root.height=ui::percent(100);
    root.flex_direction=ui::FlexDirection::Column;root.align_items=ui::Align::Center;root.justify_content=ui::Justify::Center;
    ecs::EcsEntity r{};
    if(!menu_tree_node(m,root,{},0,&r)||!add(m,r,m.ids.background,ui::BackgroundColor{color(c.config->colors.clear)}))return false;
    m.root=r;
    if(c.assets.menu_background.generation){
        const auto *texture=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.menu_background,c.assets.hud_texture_type));
        if(!texture||texture->width<=0||texture->height<=0)return false;
        if(!add(m,r,m.ids.image,ui::ImageNode{texture->id,{0,0,1,1},{float(texture->width),float(texture->height)},{1,1,1,1}}))return false;
    }
    ui::Node panel{};panel.width=ui::percent(float(style.width_percent));panel.max_width=ui::px(float(style.max_width));panel.height=ui::px(height);
    panel.align_items=ui::Align::Stretch;panel.flex_direction=ui::FlexDirection::Column;
    panel.justify_content=ui::Justify::Center;panel.padding=ui::all(ui::px(float(style.padding)));panel.row_gap=ui::px(float(style.gap));
    return menu_tree_node(m,panel,r,0,out)&&menu_tree_art(m,c,*out,HUD_PANEL);
}
bool menu_tree_button(MenuTree &m,Client &c,ui::Node n,ecs::EcsEntity parent,int32_t order,const char *label,float size,MenuIntent action,ecs::EcsEntity *out){
    ecs::EcsEntity e{};
    if(!menu_tree_node(m,n,parent,order,&e)||!menu_tree_art(m,c,e,HUD_SLOT)||
       !menu_tree_label(m,c,e,label,size,color(c.config->colors.ui_text))||
       !add(m,e,m.ids.interaction,ui::Interaction{})||!add(m,e,m.intent,action))return false;
    if(out)*out=e;
    return true;
}
bool menu_tree_layout(MenuTree &m,Client &c){
    if(!pl::window_sizes(c.window,&c.w,&c.h,&c.pw,&c.ph)){status(c,SDL_GetError());return false;}
    if(c.w<=0||c.h<=0||c.pw<=0||c.ph<=0){m.presented=false;return true;}
    if(m.width==c.w&&m.height==c.h&&m.pixel_width==c.pw&&m.pixel_height==c.ph)return true;
    if(c.assets.menu_background.generation){
        const auto *current=static_cast<const ui::ImageNode *>(ecs::ecs_get_const(m.world,m.root,m.ids.image));
        if(!current||current->intrinsic.x<=0||current->intrinsic.y<=0)return false;
        // Cover the drawable without stretching the image; crop only the longer axis.
        auto image=*current;const float aspect=float(c.pw)/float(c.ph),source=image.intrinsic.x/image.intrinsic.y;
        const float u=aspect<source?aspect/source:1.f,v=aspect>source?source/aspect:1.f;
        image.uv={(1.f-u)*.5f,(1.f-v)*.5f,u,v};
        if(ecs::ecs_set(m.world,m.root,m.ids.image,&image)!=ecs::ECS_OK)return false;
    }
    const auto laid=ui::ui_tree_layout(m.tree,m.world,m.ids,{0,0,float(c.w),float(c.h)});
    if(laid!=ui::TREE_OK){snprintf(c.status,sizeof(c.status),"Menu layout status %d",int(laid));return false;}
    m.width=c.w;m.height=c.h;m.pixel_width=c.pw;m.pixel_height=c.ph;m.presented=false;
    m.input={{-1,-1},0,false,false,true,0,nullptr,0};
    const auto interacted=ui::ui_tree_interact(m.tree,m.input);
    if(interacted!=ui::TREE_OK)snprintf(c.status,sizeof(c.status),"Menu layout input status %d",int(interacted));
    return interacted==ui::TREE_OK;
}
namespace {
MenuIntent pointer(MenuTree &m,const ui::UiInput &in){
    if(!m.presented)return {};
    if(ui::ui_tree_interact(m.tree,in)!=ui::TREE_OK)return {MenuAction::error};
    ecs::EcsQuery q{};
    if(ecs::ecs_query_begin(m.world,{&m.intent,1},{},&q)!=ecs::ECS_OK)return {MenuAction::error};
    ecs::EcsBatch b{};ecs::EcsStatus result;MenuIntent selected{};
    while((result=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)for(uint32_t i=0;i<b.count;++i){
        const auto e=b.entities[i];
        const auto *state=static_cast<const ui::Interaction *>(ecs::ecs_get_const(m.world,e,m.ids.interaction));
        auto *im=static_cast<ui::ImageNode *>(ecs::ecs_get(m.world,e,m.ids.image));
        const auto *intent=static_cast<const MenuIntent *>(ecs::ecs_get_const(m.world,e,m.intent));
        if(!state||!im||!intent)return {MenuAction::error};
        const float tone=state->held?.68f:state->hovered?1.f:.82f;im->tint={tone,tone,tone,1};
        if(state->clicked){
            if(selected.action!=MenuAction::none)return {MenuAction::error};
            selected=*intent;
        }
    }
    return result==ecs::ECS_END?selected:MenuIntent{MenuAction::error};
}
}
MenuIntent menu_tree_event(MenuTree &m,const SDL_Event &ev){
    if(ev.type==SDL_EVENT_QUIT||ev.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED)return {MenuAction::quit};
    if(ev.type==SDL_EVENT_KEY_DOWN&&ev.key.scancode==SDL_SCANCODE_ESCAPE)return {MenuAction::back};
    auto &in=m.input;in.left_pressed=in.left_released=false;
    if(ev.type==SDL_EVENT_MOUSE_MOTION)in.mouse={ev.motion.x,ev.motion.y};
    else if((ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN||ev.type==SDL_EVENT_MOUSE_BUTTON_UP)&&ev.button.button==SDL_BUTTON_LEFT){
        in.mouse={ev.button.x,ev.button.y};in.left_down=ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN;
        in.left_pressed=in.left_down;in.left_released=!in.left_down;
    }else if(ev.type==SDL_EVENT_WINDOW_FOCUS_LOST){
        in.mouse={-1,-1};in.left_down=false;in.left_released=true;
    }else return MenuIntent{};
    return pointer(m,in);
}
bool menu_tree_render(MenuTree &m,Client &c){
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
}
