#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace u=veingine::ui;
namespace e=veingine::ecs;
namespace {
void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"anchored popup: %s\n",label);exit(1);}
}
struct Fixture {e::EcsWorld *world;u::UiTree *tree;u::UiContext *ctx;u::UiComponents ids;};
Fixture create(){
    Fixture f{e::ecs_create({32,u::ui_component_count(),20}),u::ui_tree_create({32,4,0}),u::ui_create({4096,128,8,1,{}}),{}};
    check(f.world&&f.tree&&f.ctx&&u::ui_register_components(f.world,&f.ids)==e::ECS_OK,"fixture");
    return f;
}
void destroy(Fixture &f){u::ui_destroy(f.ctx);u::ui_tree_destroy(f.tree);e::ecs_destroy(f.world);}
u::Node absolute(float x,float y,float width,float height){
    u::Node n{};n.position_type=u::PositionType::Absolute;n.left=u::px(x);n.top=u::px(y);n.width=u::px(width);n.height=u::px(height);
    return n;
}
u::Node popup_node(float width,float height){
    u::Node n{};n.position_type=u::PositionType::Absolute;n.width=u::px(width);n.height=u::px(height);return n;
}
e::EcsEntity spawn(Fixture &f,u::Node n,e::EcsEntity parent={},int32_t order=0){
    e::EcsEntity entity{};check(u::ui_node_spawn(f.world,f.ids,n,{parent,order},&entity)==e::ECS_OK,"spawn");return entity;
}
template<class T> void add(Fixture &f,e::EcsEntity entity,e::EcsComponent id,const T &value){
    check(e::ecs_add(f.world,entity,id,&value)==e::ECS_OK,"add");
}
template<class T> void set(Fixture &f,e::EcsEntity entity,e::EcsComponent id,const T &value){
    check(e::ecs_set(f.world,entity,id,&value)==e::ECS_OK,"set");
}
template<class T> T get(Fixture &f,e::EcsEntity entity,e::EcsComponent id){
    const auto *v=static_cast<const T *>(e::ecs_get_const(f.world,entity,id));check(v,"get");return *v;
}
u::ComputedNode geometry(Fixture &f,e::EcsEntity entity){return get<u::ComputedNode>(f,entity,f.ids.computed);}
bool rect(u::UiRect r,float x,float y,float w,float h){return r.x==x&&r.y==y&&r.width==w&&r.height==h;}
bool open(Fixture &f,e::EcsEntity p){return get<u::Popup>(f,p,f.ids.popup).open;}
void layout(Fixture &f,u::UiRect viewport={0,0,180,180}){
    check(u::ui_tree_layout(f.tree,f.world,f.ids,viewport)==u::TREE_OK,"layout");
}
u::UiTreeRoute input(Fixture &f,u::UiPoint point,bool down=false,bool pressed=false,bool released=false,uint32_t keys=0){
    u::UiTreeRoute route{};
    check(u::ui_tree_interact(f.tree,{point,0,down,pressed,released,keys,nullptr,0},&route)==u::TREE_OK,"route");
    return route;
}
void paint(Fixture &f,e::EcsEntity id,u::UiColor color){add(f,id,f.ids.background,u::BackgroundColor{color});}
void focusable(Fixture &f,e::EcsEntity id){add(f,id,f.ids.interaction,u::Interaction{});u::FocusTarget focus{};focus.activate_on_keys=true;add(f,id,f.ids.focus,focus);}
void draw(Fixture &f){
    check(u::ui_begin(f.ctx,{0,0,180,180},{})==u::UI_OK&&u::ui_tree_draw(f.tree,f.ctx)==u::TREE_OK&&u::ui_end(f.ctx)==u::UI_OK,"draw");
}
void authored_extent(){
    Fixture f=create();
    auto n=absolute(0,0,100,100);n.overflow_y=u::Overflow::Scroll;
    const auto root=spawn(f,n);add(f,root,f.ids.scroll,u::ScrollPosition{});
    const auto content=spawn(f,absolute(0,0,80,20),root);
    const auto popup=spawn(f,absolute(0,70,80,80),root,1);
    add(f,popup,f.ids.popup,u::Popup{false,false,true,true});layout(f);
    check(geometry(f,root).max_scroll.y==50&&!geometry(f,popup).visible,"legacy closed geometry occupies scroll extent");
    check(u::ui_tree_popup_open(f.tree,popup)==u::TREE_OK,"legacy open");layout(f);
    set(f,root,f.ids.scroll,u::ScrollPosition{0,50});layout(f);
    check(geometry(f,root).scroll.y==50&&geometry(f,popup).rect.y==20,"legacy popup scrolls with content");
    check(u::ui_tree_popup_close(f.tree,popup)==u::TREE_OK,"legacy close");
    layout(f);check(geometry(f,root).max_scroll.y==50,"legacy closed remains");
    set(f,popup,f.ids.node,popup_node(80,80));
    auto p=get<u::Popup>(f,popup,f.ids.popup);p.placement=u::PopupPlacement::Below;set(f,popup,f.ids.popup,p);
    layout(f);
    check(geometry(f,root).max_scroll.y==0&&geometry(f,root).scroll.y==0&&geometry(f,content).rect.y==0&&
          !geometry(f,popup).laid_out&&u::ui_tree_popup_open(f.tree,popup)==u::TREE_INVALID,
          "anchored overlay no phantom scroll and cannot escape parent clip");
    // Authored non-popup absolute nodes retain their former scroll ownership.
    const auto normal=spawn(f,absolute(0,70,80,80),root,2);layout(f);
    check(geometry(f,root).max_scroll.y==50&&geometry(f,normal).rect.y==20,"normal absolute remains scroll content");
    destroy(f);
}
void anchored_geometry(){
    Fixture f=create();const auto scratch=u::ui_tree_stats(f.tree).allocated_bytes;
    auto n=absolute(20,20,140,100);n.overflow_x=u::Overflow::Clip;n.overflow_y=u::Overflow::Scroll;
    const auto root=spawn(f,n);add(f,root,f.ids.scroll,u::ScrollPosition{});
    auto trigger=absolute(100,70,30,20);const auto anchor=spawn(f,trigger,root);focusable(f,anchor);
    const auto popup=spawn(f,popup_node(60,45),anchor);
    u::Popup policy{false,true,true,true};policy.placement=u::PopupPlacement::Below;policy.align=u::PopupAlign::End;policy.gap=4;
    add(f,popup,f.ids.popup,policy);paint(f,popup,{.2f,.4f,.6f,1});
    const auto option=spawn(f,absolute(0,0,60,20),popup);focusable(f,option);paint(f,option,{.8f,.3f,.1f,1});
    const auto nested=spawn(f,popup_node(50,14),option);
    auto nested_policy=policy;nested_policy.align=u::PopupAlign::Start;nested_policy.gap=1;
    add(f,nested,f.ids.popup,nested_policy);paint(f,nested,{.2f,.8f,.3f,1});
    const auto nested_option=spawn(f,absolute(0,0,50,14),nested);focusable(f,nested_option);
    layout(f);
    check(rect(geometry(f,popup).rect,90,41,60,45)&&rect(geometry(f,popup).clip,20,20,140,100)&&
          !geometry(f,popup).visible&&geometry(f,root).max_scroll.y==0,"preferred below flips above in inherited clip");
    check(u::ui_tree_focus(f.tree,anchor)==u::TREE_OK&&u::ui_tree_popup_open(f.tree,popup)==u::TREE_OK,"open anchored");
    layout(f);draw(f);
    check(open(f,popup)&&u::ui_tree_focused(f.tree)==option,"anchored modal focus");
    check(input(f,{100,50},true,true).pointer_consumed&&input(f,{100,50},false,false,true).pointer_consumed&&
          get<u::Interaction>(f,option,f.ids.interaction).clicked,"actual relocated child pointer geometry");
    check(u::ui_tree_popup_open(f.tree,nested)==u::TREE_OK,"nested anchored open");layout(f);
    check(open(f,nested)&&u::ui_tree_focused(f.tree)==nested_option,"nested focus");
    check(input(f,{},false,false,false,u::UI_ESCAPE).closed_popup==nested&&!open(f,nested)&&open(f,popup)&&
          u::ui_tree_focused(f.tree)==option,"nested escape restores focus");
    check(u::ui_tree_popup_open(f.tree,nested)==u::TREE_OK,"nested reopen");layout(f);
    check(u::ui_tree_popup_close(f.tree,popup)==u::TREE_OK&&!open(f,popup)&&!open(f,nested)&&u::ui_tree_focused(f.tree)==anchor,"parent close consumes nested popup");
    trigger.top=u::px(5);set(f,anchor,f.ids.node,trigger);layout(f);
    check(rect(geometry(f,popup).rect,90,49,60,45),"top placement prefers below");
    // Larger popup cannot fit; preserve authored size and clip to the larger side.
    set(f,popup,f.ids.node,popup_node(200,200));layout(f);
    check(rect(geometry(f,popup).rect,20,49,200,200)&&geometry(f,popup).clip.width==140&&
          geometry(f,root).max_scroll.y==0,"oversize clip, no resize or parent scroll");
    set(f,popup,f.ids.node,popup_node(60,45));policy.placement=u::PopupPlacement::Above;policy.align=u::PopupAlign::Center;
    set(f,popup,f.ids.popup,policy);layout(f);
    check(rect(geometry(f,popup).rect,100,49,60,45),"above preference flips, horizontal center clamps");
    // Genuine content creates scrolling; popup follows the visible anchor's
    // clipped border, not the original unscrolled position or own reservation.
    const auto scroll_content=spawn(f,absolute(0,160,20,20),root,2);
    (void)scroll_content;
    trigger.top=u::px(95);set(f,anchor,f.ids.node,trigger);layout(f);
    check(geometry(f,root).max_scroll.y==80&&geometry(f,popup).rect.y==66,"partially visible anchor uses clipped bounds");
    set(f,root,f.ids.scroll,u::ScrollPosition{0,80});layout(f);
    check(geometry(f,anchor).rect.y==35&&geometry(f,popup).rect.y==59,"follow scrolled anchor");
    check(u::ui_tree_popup_open(f.tree,popup)==u::TREE_OK,"open after scroll");layout(f);
    trigger.top=u::px(0);set(f,anchor,f.ids.node,trigger);layout(f);
    check(!geometry(f,popup).laid_out&&!open(f,popup)&&!u::ui_tree_focused(f.tree).generation,"offscreen anchor closes modal");
    check(u::ui_tree_popup_open(f.tree,popup)==u::TREE_INVALID,"offscreen anchor cannot open");
    set(f,root,f.ids.scroll,u::ScrollPosition{});layout(f);
    check(geometry(f,popup).laid_out&&u::ui_tree_popup_open(f.tree,popup)==u::TREE_OK,"recover after scroll");layout(f);
    // Viewport collapse closes open anchors instead of leaving invisible modal blockers.
    layout(f,{0,0,15,180});check(!open(f,popup)&&!geometry(f,popup).laid_out,"resize invalidates anchor");
    layout(f);check(geometry(f,popup).laid_out,"resize recovery");
    check(u::ui_tree_stats(f.tree).allocated_bytes==scratch,"no per-layout scratch allocation");
    const auto before=geometry(f,popup);
    policy.gap=NAN;set(f,popup,f.ids.popup,policy);
    check(u::ui_tree_layout(f.tree,f.world,f.ids,{0,0,180,180})==u::TREE_INVALID&&
          rect(geometry(f,popup).rect,before.rect.x,before.rect.y,before.rect.width,before.rect.height),"invalid gap fails before publication");
    policy.gap=4;set(f,popup,f.ids.popup,policy);
    auto conflicting=popup_node(60,45);conflicting.top=u::px(1);set(f,popup,f.ids.node,conflicting);
    check(u::ui_tree_layout(f.tree,f.world,f.ids,{0,0,180,180})==u::TREE_INVALID,"ambiguous authored offset rejected");
    set(f,popup,f.ids.node,popup_node(60,45));layout(f);
    const auto orphan=spawn(f,popup_node(30,20));add(f,orphan,f.ids.popup,policy);
    check(u::ui_tree_layout(f.tree,f.world,f.ids,{0,0,180,180})==u::TREE_INVALID,"anchored popup requires parent");
    destroy(f);
}
void anchored_reveal(){
    Fixture f=create();
    auto n=absolute(20,20,140,100);n.overflow_y=u::Overflow::Scroll;
    const auto root=spawn(f,n);add(f,root,f.ids.scroll,u::ScrollPosition{0,20});
    const auto anchor=spawn(f,absolute(20,70,30,20),root);
    spawn(f,absolute(0,200,30,20),root,1);
    auto popup_node_value=popup_node(60,100);const auto popup=spawn(f,popup_node_value,anchor);
    u::Popup policy{false,false,true,true};policy.placement=u::PopupPlacement::Below;policy.gap=4;
    add(f,popup,f.ids.popup,policy);
    const auto hidden=spawn(f,absolute(0,43,30,8),popup);focusable(f,hidden);
    auto focus=get<u::FocusTarget>(f,hidden,f.ids.focus);focus.reveal_on_tab=true;set(f,hidden,f.ids.focus,focus);
    const auto visible=spawn(f,absolute(0,70,30,8),popup,1);focusable(f,visible);
    layout(f);check(u::ui_tree_popup_open(f.tree,popup)==u::TREE_OK,"non-modal anchored open");layout(f);
    check(geometry(f,popup).rect.y==-34&&geometry(f,hidden).rect.y==9&&geometry(f,visible).rect.y==36&&
          u::ui_tree_focus(f.tree,visible)==u::TREE_OK,"offscreen anchored descendant setup");
    const auto route=input(f,{},false,false,false,u::UI_TAB);
    check(!route.layout_required&&u::ui_tree_focused(f.tree)==visible&&get<u::ScrollPosition>(f,root,f.ids.scroll).y==20,
          "Tab cannot scroll across an anchored placement boundary");
    check(u::ui_tree_popup_close(f.tree,popup)==u::TREE_OK,"close");
    // Its own scrolling content still reveals offscreen options.
    popup_node_value.height=u::px(40);popup_node_value.overflow_y=u::Overflow::Scroll;
    set(f,popup,f.ids.node,popup_node_value);add(f,popup,f.ids.scroll,u::ScrollPosition{});
    set(f,hidden,f.ids.node,absolute(0,55,30,8));set(f,visible,f.ids.node,absolute(0,0,30,8));
    layout(f);check(u::ui_tree_popup_open(f.tree,popup)==u::TREE_OK,"open inner scroller");layout(f);
    check(u::ui_tree_focus(f.tree,visible)==u::TREE_OK,"visible inner option");
    const auto inner=input(f,{},false,false,false,u::UI_TAB);
    check(inner.layout_required&&get<u::ScrollPosition>(f,root,f.ids.scroll).y==20&&
          get<u::ScrollPosition>(f,popup,f.ids.scroll).y==23,"Tab scrolls only anchored popup content");
    layout(f);check(u::ui_tree_focused(f.tree)==hidden&&geometry(f,hidden).rect.y+geometry(f,hidden).rect.height<=
          geometry(f,hidden).clip.y+geometry(f,hidden).clip.height,"revealed popup option");
    destroy(f);
}
}
int main(){authored_extent();anchored_geometry();anchored_reveal();puts("Anchored popup geometry, actual input, lifetime, scroll and legacy extent PASS");}
