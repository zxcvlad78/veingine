#include "ui_input.hpp"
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
bool menu_tree_hint(MenuTree &m,Client &c,ecs::EcsEntity e,const char *s,float size,uint64_t delay){
    return add(m,e,m.ids.tooltip,ui::Tooltip{{s,strlen(s)},{&c.font.font,size},delay,true});
}
bool menu_tree_art(MenuTree &m,Client &c,ecs::EcsEntity e,HudFrame frame){
    const auto &a=c.config->hud_art;
    const auto *tex=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    if(!tex){status(c,"Menu artwork lease missing");return false;}
    const float n=float(a.tile_size-2*a.padding);
    return add(m,e,m.ids.image,ui::ImageNode{tex->id,hud_tile_uv(a,a.frame[frame]),{n,n},{1,1,1,1}});
}
bool menu_tree_create(MenuTree &m,Client &c,uint32_t capacity,size_t preedit_bytes){
    status(c,"Create retained menu ECS");
    if(m.world||m.tree||!capacity||!c.config)return false;
    m.palette=&c.config->colors;m.window=c.window.handle;m.owns_text_input=preedit_bytes!=0;
    const auto flags=SDL_GetWindowFlags(c.window.handle);
    m.window_focused=(flags&SDL_WINDOW_INPUT_FOCUS)!=0;
    m.pointer_inside=(flags&SDL_WINDOW_MOUSE_FOCUS)!=0;
    m.input.mouse={-1,-1};m.input.pointer_available=false;
    m.world=ecs::ecs_create({capacity,ui::ui_component_count()+1,8});
    m.tree=ui::ui_tree_create({capacity,1,0,preedit_bytes});
    return m.world&&m.tree&&ui::ui_register_components(m.world,&m.ids)==ecs::ECS_OK&&
           ecs::ecs_register(m.world,{sizeof(MenuIntent),alignof(MenuIntent),ecs::ECS_SPARSE},&m.intent)==ecs::ECS_OK;
}
void menu_tree_destroy(MenuTree &m){
    if(m.owns_text_input&&SDL_TextInputActive(m.window))SDL_StopTextInput(m.window);
    ui::ui_tree_destroy(m.tree);ecs::ecs_destroy(m.world);m={};
}
static bool menu_tree_frame(MenuTree &m,Client &c,ecs::EcsEntity target){
    const auto *tex=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    return tex&&add(m,target,m.ids.frame,hud_frame_style(tex->id,c.config->hud_art,float(c.config->menu.frame_border)));
}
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
    panel.overflow_x=panel.overflow_y=ui::Overflow::Clip;
    return menu_tree_node(m,panel,r,0,out)&&menu_tree_frame(m,c,*out);
}
bool menu_tree_button(MenuTree &m,Client &c,ui::Node n,ecs::EcsEntity parent,int32_t order,const char *label,float size,MenuIntent action,ecs::EcsEntity *out){
    ecs::EcsEntity e{};
    if(!menu_tree_node(m,n,parent,order,&e)||!menu_tree_art(m,c,e,HUD_SLOT)||
       !menu_tree_label(m,c,e,label,size,color(c.config->colors.ui_text))||
       !add(m,e,m.ids.interaction,ui::Interaction{})||!add(m,e,m.ids.focus,ui::FocusTarget{true,true})||!add(m,e,m.intent,action))return false;
    if(out)*out=e;
    return true;
}
bool menu_tree_slider(MenuTree &m,Client &,ui::Node n,ecs::EcsEntity parent,int32_t order,const ui::Slider &slider,const ui::SliderStyle &skin,MenuIntent intent,ecs::EcsEntity *out){
    return menu_tree_node(m,n,parent,order,out)&&add(m,*out,m.ids.slider,slider)&&add(m,*out,m.ids.slider_style,skin)&&add(m,*out,m.intent,intent);
}
bool menu_tree_checkbox(MenuTree &m,ui::Node n,ecs::EcsEntity parent,int32_t order,const ui::Checkbox &value,const ui::ChoiceStyle &skin,MenuIntent intent,ecs::EcsEntity *out){
    return out&&menu_tree_node(m,n,parent,order,out)&&add(m,*out,m.ids.checkbox,value)&&add(m,*out,m.ids.choice_style,skin)&&add(m,*out,m.intent,intent);
}
bool menu_tree_text_field(MenuTree &m,Client &c,ui::Node n,ecs::EcsEntity parent,int32_t order,char *bytes,size_t capacity,float font,MenuIntent action,ecs::EcsEntity *out){
    if(!out||!bytes||!capacity)return false;
    n.padding.left=n.padding.right=ui::px(float(c.config->menu.frame_border));
    const auto &colors=c.config->colors;
    const ui::TextFont font_component{&c.font.font,font};
    return menu_tree_node(m,n,parent,order,out)&&menu_tree_frame(m,c,*out)&&
        add(m,*out,m.ids.background,ui::BackgroundColor{color(colors.clear)})&&
        add(m,*out,m.ids.text_field,ui::TextField{bytes,capacity})&&
        ecs::ecs_set(m.world,*out,m.ids.text_font,&font_component)==ecs::ECS_OK&&
        add(m,*out,m.ids.text_color,ui::TextColor{color(colors.ui_text)})&&
        add(m,*out,m.ids.text_field_style,ui::TextFieldStyle{color(colors.ui_accent),color(colors.ui_text),color(colors.ui_muted),1})&&
        add(m,*out,m.intent,action);
}
namespace {
bool sync_text(MenuTree &m,bool composing,const ui::UiInput &in){
    if(!m.owns_text_input)return true;
    const auto focused=ui::ui_tree_focused(m.tree);
    const bool field=focused.generation&&ecs::ecs_get_const(m.world,focused,m.ids.text_field);
    const bool active=field&&m.window_focused;
    ui::UiTextInputArea area{};
    return ui_sync_text_input(m.window,active,composing,ui::ui_tree_preedit_active(m.tree),in,
        active&&ui::ui_tree_text_input_area(m.tree,&area)?&area:nullptr);
}
// Cancellation is not a release: a synthetic release would update captured
// sliders from the invalid mouse position and could click a covered button.
ui::TreeStatus cancel_pointer(MenuTree &m){
    const bool composing=ui::ui_tree_preedit_active(m.tree);
    m.input={};m.input.mouse={-1,-1};m.input.pointer_available=false;m.input.cancel_preedit=true;m.pointer_inside=false;
    const auto status=ui::ui_tree_interact(m.tree,m.input);
    m.input.cancel_preedit=false;
    if(status==ui::TREE_OK&&!sync_text(m,composing,m.input))return ui::TREE_INVALID;
    return status;
}
}
bool menu_tree_layout(MenuTree &m,Client &c){
    if(!pl::window_sizes(c.window,&c.w,&c.h,&c.pw,&c.ph)){status(c,SDL_GetError());return false;}
    if(c.w<=0||c.h<=0||c.pw<=0||c.ph<=0){
        if(m.width>0&&cancel_pointer(m)!=ui::TREE_OK)return false;
        m.width=m.height=m.pixel_width=m.pixel_height=0;m.layout_dirty=true;m.presented=false;return true;
    }
    const bool physical=m.width!=c.w||m.height!=c.h||m.pixel_width!=c.pw||m.pixel_height!=c.ph;
    if(!physical&&!m.layout_dirty)return true;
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
    m.width=c.w;m.height=c.h;m.pixel_width=c.pw;m.pixel_height=c.ph;m.presented=false;m.layout_dirty=false;
    // Same-size relayout (e.g. a changing numeric label) keeps the tree's
    // generation-checked capture and focus, and must not consume input twice.
    if(!physical)return sync_text(m,false,{});
    const auto interacted=cancel_pointer(m);
    if(interacted!=ui::TREE_OK)snprintf(c.status,sizeof(c.status),"Menu layout input status %d",int(interacted));
    return interacted==ui::TREE_OK;
}
namespace {
MenuIntent pointer(MenuTree &m,const ui::UiInput &in){
    if(!m.presented)return {};
    const bool composing=ui::ui_tree_preedit_active(m.tree);
    if(ui::ui_tree_interact(m.tree,in)!=ui::TREE_OK)return {MenuAction::error};
    if(!sync_text(m,composing,in))return {MenuAction::error};
    const auto focused=ui::ui_tree_focused(m.tree);
    ecs::EcsQuery q{};
    if(ecs::ecs_query_begin(m.world,{&m.intent,1},{},&q)!=ecs::ECS_OK)return {MenuAction::error};
    ecs::EcsBatch b{};ecs::EcsStatus result;MenuIntent selected{};
    while((result=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)for(uint32_t i=0;i<b.count;++i){
        const auto e=b.entities[i];
        const auto *state=static_cast<const ui::Interaction *>(ecs::ecs_get_const(m.world,e,m.ids.interaction));
        auto *im=static_cast<ui::ImageNode *>(ecs::ecs_get(m.world,e,m.ids.image));
        const auto *intent=static_cast<const MenuIntent *>(ecs::ecs_get_const(m.world,e,m.intent));
        const auto *slider=static_cast<const ui::Slider *>(ecs::ecs_get_const(m.world,e,m.ids.slider));
        const auto *text=static_cast<const ui::TextField *>(ecs::ecs_get_const(m.world,e,m.ids.text_field));
        const auto *checkbox=static_cast<const ui::Checkbox *>(ecs::ecs_get_const(m.world,e,m.ids.checkbox));
        if(!state||(!im&&!slider&&!text&&!checkbox)||!intent)return {MenuAction::error};
        if(im){
            const bool focus=e==focused;
            const float tone=state->held?.68f:(state->hovered||focus)?1.f:.82f;im->tint={tone,tone,tone,1};
            if(auto *label=static_cast<ui::TextColor *>(ecs::ecs_get(m.world,e,m.ids.text_color));label&&m.palette)
                label->color=color(focus?m.palette->ui_accent:m.palette->ui_text);
        }
        if(text?(text->changed||text->submitted):slider?slider->changed:checkbox?checkbox->changed:state->clicked){
            if(selected.action!=MenuAction::none)return {MenuAction::error};
            selected=*intent;
        }
    }
    return result==ecs::ECS_END?selected:MenuIntent{MenuAction::error};
}
}
MenuIntent menu_tree_event(MenuTree &m,const SDL_Event &ev){
    if(ev.type==SDL_EVENT_QUIT||ev.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED)return {MenuAction::quit};
    if(ev.type==SDL_EVENT_KEY_DOWN&&ev.key.scancode==SDL_SCANCODE_ESCAPE&&!ui::ui_tree_preedit_active(m.tree))return {MenuAction::back};
    if(ev.type==SDL_EVENT_WINDOW_FOCUS_LOST){
        m.window_focused=false;
        if(m.width>0&&cancel_pointer(m)!=ui::TREE_OK)return {MenuAction::error};
        return {};
    }
    if(ev.type==SDL_EVENT_WINDOW_FOCUS_GAINED){m.window_focused=true;return sync_text(m,false,{})?MenuIntent{}:MenuIntent{MenuAction::error};}
    if(ev.type==SDL_EVENT_WINDOW_MOUSE_ENTER){m.pointer_inside=true;return {};}
    auto &in=m.input;in.left_pressed=in.left_released=false;in.keys_pressed=0;in.text=nullptr;in.text_bytes=0;in.preedit={};in.cancel_preedit=false;in.clipboard=nullptr;in.wheel_y=0;
    in.time_ns=SDL_GetTicksNS();
    if(ev.type==SDL_EVENT_WINDOW_MOUSE_LEAVE){
        m.pointer_inside=false;in.pointer_available=false;
        if(!in.left_down)in.mouse={-1,-1};
        // Passive hint dismissal does not synthesize a click or release.
        if(m.has_hints&&m.presented&&!in.left_down&&ui::ui_tree_interact(m.tree,in)!=ui::TREE_OK)return {MenuAction::error};
        return {};
    }
    if(ev.type==SDL_EVENT_MOUSE_MOTION){in.mouse={ev.motion.x,ev.motion.y};m.pointer_inside=ev.motion.which!=SDL_TOUCH_MOUSEID;}
    else if((ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN||ev.type==SDL_EVENT_MOUSE_BUTTON_UP)&&ev.button.button==SDL_BUTTON_LEFT){
        in.mouse={ev.button.x,ev.button.y};m.pointer_inside=ev.button.which!=SDL_TOUCH_MOUSEID;in.left_down=ev.type==SDL_EVENT_MOUSE_BUTTON_DOWN;
        in.left_pressed=in.left_down;in.left_released=!in.left_down;
    }else if(ev.type==SDL_EVENT_MOUSE_WHEEL&&m.has_hints){
        in.mouse={ev.wheel.mouse_x,ev.wheel.mouse_y};m.pointer_inside=ev.wheel.which!=SDL_TOUCH_MOUSEID;
        in.wheel_y=ev.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-ev.wheel.y:ev.wheel.y;
        if(in.left_down)return {}; // capture already suppresses the hint
    }else if(ev.type==SDL_EVENT_KEY_DOWN){
        if(!ui_keyboard(in,ev.key))return {};
        // The menu keeps focus through window deactivation for navigation,
        // but a stale event must never reach the OS clipboard.
        if(!m.window_focused)in.clipboard=nullptr;
    }else if(!ui_text_event(in,ev))return MenuIntent{};
    in.pointer_available=m.window_focused&&m.pointer_inside;
    const auto chosen=pointer(m,in);
    in.text=nullptr;in.text_bytes=0;in.preedit={};in.clipboard=nullptr;return chosen;
}
bool menu_tree_render(MenuTree &m,Client &c){
    gfx::target_bind(nullptr);glDisable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glDisable(GL_FRAMEBUFFER_SRGB);
    const auto *bg=c.config->colors.clear;glClearColor(bg[0],bg[1],bg[2],1);glClear(GL_COLOR_BUFFER_BIT);
    ui::UiDrawData draw{};
    status(c,"Begin retained menu draw");
    ui::UiStyle previous{};
    if(m.has_hints){
        // A stationary pointer receives monotonic snapshots without repeating
        // a captured slider drag or processing another semantic action.
        if(!m.input.left_down){
            ui::UiInput idle{};idle.mouse=m.input.mouse;idle.time_ns=SDL_GetTicksNS();
            idle.pointer_available=m.window_focused&&m.pointer_inside;
            if(ui::ui_tree_interact(m.tree,idle)!=ui::TREE_OK)return false;
        }
        if(ui::ui_get_style(c.hud,&previous)!=ui::UI_OK||ui::ui_set_style(c.hud,m.hint_style)!=ui::UI_OK)return false;
    }
    if(ui::ui_begin(c.hud,{0,0,float(c.w),float(c.h)},{})!=ui::UI_OK){
        if(m.has_hints)ui::ui_set_style(c.hud,previous);
        return false;
    }
    const auto tree_status=ui::ui_tree_draw(m.tree,c.hud);
    status(c,"Publish retained menu draw data");
    const auto end_status=ui::ui_end(c.hud);
    const bool restored=!m.has_hints||ui::ui_set_style(c.hud,previous)==ui::UI_OK;
    if(tree_status!=ui::TREE_OK){snprintf(c.status,sizeof(c.status),"Menu draw tree status %d",int(tree_status));return false;}
    if(!restored||end_status!=ui::UI_OK||ui::ui_draw_data(c.hud,&draw)!=ui::UI_OK)return false;
    status(c,"Render menu framebuffer");
    const bool ok=ug::ui_gl_draw(&c.hud_gl,draw,c.w,c.h,{0,0,c.pw,c.ph},&c.error);
    m.presented=ok;return ok;
}
}
