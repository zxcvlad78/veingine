#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace ui=veingine::ui;
namespace e=veingine::ecs;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"UI scroll focus: %s\n",label);exit(1);}}
struct Fixture {e::EcsWorld *world;ui::UiTree *tree;ui::UiComponents ids;ui::UiTreeRoute route;ui::UiRect viewport;size_t bytes;};
static Fixture fixture(){
    Fixture f{};f.world=e::ecs_create({40,64,16});f.tree=ui::ui_tree_create({40,8,20});f.viewport={0,0,100,100};
    check(f.world&&f.tree&&ui::ui_register_components(f.world,&f.ids)==e::ECS_OK,"registry");
    f.bytes=ui::ui_tree_stats(f.tree).allocated_bytes;return f;
}
static void close(Fixture &f){check(ui::ui_tree_stats(f.tree).allocated_bytes==f.bytes,"fixed retained tree capacity");ui::ui_tree_destroy(f.tree);e::ecs_destroy(f.world);}
static ui::Node absolute(float x,float y,float width,float height){ui::Node n{};n.position_type=ui::PositionType::Absolute;n.left=ui::px(x);n.top=ui::px(y);n.width=ui::px(width);n.height=ui::px(height);return n;}
static e::EcsEntity spawn(Fixture &f,ui::Node n,e::EcsEntity parent={},int32_t order=0){e::EcsEntity entity{};check(ui::ui_node_spawn(f.world,f.ids,n,{parent,order},&entity)==e::ECS_OK,"node");return entity;}
template<typename T>static void add(Fixture &f,e::EcsEntity entity,e::EcsComponent id,const T &value){check(e::ecs_add(f.world,entity,id,&value)==e::ECS_OK,"component");}
template<typename T>static T *get(Fixture &f,e::EcsEntity entity,e::EcsComponent id){auto *p=static_cast<T *>(e::ecs_get(f.world,entity,id));check(p,"component present");return p;}
static void focus(Fixture &f,e::EcsEntity entity,bool reveal=true){add(f,entity,f.ids.focus,ui::FocusTarget{true,true,reveal});add(f,entity,f.ids.interaction,ui::Interaction{});}
static e::EcsEntity scroll_pane(Fixture &f,float x,float y,float width,float height,e::EcsEntity parent={},int32_t order=0,
                               ui::Overflow overflow_x=ui::Overflow::Scroll,ui::Overflow overflow_y=ui::Overflow::Scroll){
    auto n=absolute(x,y,width,height);n.overflow_x=overflow_x;n.overflow_y=overflow_y;
    auto entity=spawn(f,n,parent,order);add(f,entity,f.ids.scroll,ui::ScrollPosition{});return entity;
}
static void layout(Fixture &f){check(ui::ui_tree_layout(f.tree,f.world,f.ids,f.viewport)==ui::TREE_OK,"layout");}
static ui::TreeStatus key(Fixture &f,uint32_t keys,bool route=true){ui::UiInput input{};input.mouse={99,99};input.keys_pressed=keys;return ui::ui_tree_interact(f.tree,input,route?&f.route:nullptr);}
static void at(Fixture &f,e::EcsEntity entity,float x,float y){const auto *p=get<ui::ScrollPosition>(f,entity,f.ids.scroll);check(fabsf(p->x-x)<.0001f&&fabsf(p->y-y)<.0001f,"exact authored scroll position");}
static void revealed(Fixture &f,e::EcsEntity entity){
    check(f.route.focused==entity&&f.route.layout_required&&f.route.keyboard_consumed&&!f.route.keyboard_target.generation,"deferred reveal routes only focus");
    check(!ui::ui_tree_focused(f.tree).generation&&key(f,ui::UI_ENTER)==ui::TREE_STALE,"requires actual relayout before use");
    layout(f);check(ui::ui_tree_focused(f.tree)==entity,"visible focus after relayout");
    check(!get<ui::Interaction>(f,entity,f.ids.interaction)->clicked,"no activation from Tab or stale events");
}
static void simple(){
    auto f=fixture();auto root=scroll_pane(f,0,0,100,60,{},0,ui::Overflow::Visible);
    auto first=spawn(f,absolute(0,0,20,20),root,0),second=spawn(f,absolute(0,80,20,20),root,1),third=spawn(f,absolute(0,160,20,20),root,2);
    focus(f,first);focus(f,second);focus(f,third);layout(f);
    check(ui::ui_tree_focus(f.tree,second)==ui::TREE_INVALID,"programmatic focus remains visible-only");
    check(key(f,ui::UI_TAB)==ui::TREE_OK&&f.route.focused==first&&!f.route.layout_required,"first tab");
    check(key(f,ui::UI_TAB|ui::UI_ENTER)==ui::TREE_OK,"mixed reveal event");at(f,root,0,40);revealed(f,second);
    check(key(f,ui::UI_ENTER)==ui::TREE_OK&&get<ui::Interaction>(f,second,f.ids.interaction)->clicked,"activation only after relayout");
    check(key(f,ui::UI_TAB)==ui::TREE_OK,"third tab");at(f,root,0,120);revealed(f,third);
    check(key(f,ui::UI_TAB)==ui::TREE_OK,"forward wrap");at(f,root,0,0);revealed(f,first);
    check(key(f,ui::UI_TAB|ui::UI_SHIFT)==ui::TREE_OK,"reverse wrap");at(f,root,0,120);revealed(f,third);
    check(key(f,ui::UI_TAB|ui::UI_SHIFT)==ui::TREE_OK,"reverse sequence");at(f,root,0,80);revealed(f,second);
    // Without a route pointer, no implicit layout invalidation; visible-only navigation remains.
    check(key(f,ui::UI_TAB,false)==ui::TREE_OK&&ui::ui_tree_focused(f.tree)==second,"null route visible-only");at(f,root,0,80);
    close(f);
}
static void typed_and_pointer(){
    auto f=fixture();auto root=scroll_pane(f,0,0,100,60,{},0,ui::Overflow::Visible);
    auto first=spawn(f,absolute(0,0,20,20),root,0);focus(f,first);
    auto slider=spawn(f,absolute(0,80,40,20),root,1);
    const ui::Slider value{0,10,5,1,1,false};add(f,slider,f.ids.slider,value);
    // Required typed FocusTarget remains its only keyboard reducer.
    get<ui::FocusTarget>(f,slider,f.ids.focus)->reveal_on_tab=true;
    layout(f);check(key(f,ui::UI_TAB)==ui::TREE_OK&&f.route.focused==first,"pointer fixture first");
    ui::UiInput input{};input.mouse={10,10};input.left_down=input.left_pressed=true;input.keys_pressed=ui::UI_TAB;
    check(ui::ui_tree_interact(f.tree,input,&f.route)==ui::TREE_OK&&!f.route.layout_required&&ui::ui_tree_focused(f.tree)==first,"active pointer cannot reveal on Tab");at(f,root,0,0);
    input.left_down=input.left_pressed=false;input.left_released=true;
    check(ui::ui_tree_interact(f.tree,input,&f.route)==ui::TREE_OK&&!f.route.layout_required,"release cannot reveal on Tab");
    check(key(f,ui::UI_TAB|ui::UI_RIGHT)==ui::TREE_OK,"typed reveal");revealed(f,slider);
    auto *v=get<ui::Slider>(f,slider,f.ids.slider);check(v->value==5&&!v->changed,"reveal event not delivered to slider reducer");
    check(key(f,ui::UI_RIGHT)==ui::TREE_OK&&v->changed&&v->value==6,"typed slider consumes subsequent key");close(f);
}
static void modal(){
    auto f=fixture();auto outside=scroll_pane(f,0,0,100,60,{},0,ui::Overflow::Visible);
    auto background=spawn(f,absolute(0,110,20,20),outside,0);focus(f,background);
    auto popup=spawn(f,absolute(0,0,80,60),outside,1);add(f,popup,f.ids.popup,ui::Popup{true,true,true,true});
    auto inner=scroll_pane(f,0,0,80,40,popup,0,ui::Overflow::Visible);
    auto first=spawn(f,absolute(0,0,20,20),inner,0),second=spawn(f,absolute(0,80,20,20),inner,1);focus(f,first);focus(f,second);
    layout(f);check(ui::ui_tree_focused(f.tree)==first,"modal initial visible focus");
    check(key(f,ui::UI_TAB)==ui::TREE_OK,"modal internal reveal");at(f,inner,0,60);at(f,outside,0,0);revealed(f,second);
    check(key(f,ui::UI_TAB)==ui::TREE_OK,"modal wraps without underlying focus");at(f,outside,0,0);revealed(f,first);close(f);
}
static void nested(){
    auto f=fixture();auto root=scroll_pane(f,0,0,100,100);auto first=spawn(f,absolute(0,0,20,20),root,0);focus(f,first);
    auto inner=scroll_pane(f,110,120,60,60,root,1);auto target=spawn(f,absolute(90,80,20,20),inner);focus(f,target);
    // Extend outer content independently so both offsets permit the target.
    spawn(f,absolute(250,260,5,5),root,2);layout(f);
    check(key(f,ui::UI_TAB)==ui::TREE_OK&&f.route.focused==first,"nested first");
    check(key(f,ui::UI_TAB)==ui::TREE_OK,"nested reveal");at(f,inner,50,40);at(f,root,70,80);revealed(f,target);
    const auto *c=get<ui::ComputedNode>(f,target,f.ids.computed);check(c->rect.x==80&&c->rect.y==80&&c->clip.width>0&&c->clip.height>0,"target geometry visible in nested viewport");
    check(key(f,ui::UI_TAB|ui::UI_SHIFT)==ui::TREE_OK,"nested reverse");at(f,root,0,0);at(f,inner,50,40);revealed(f,first);
    close(f);
}
static void blocked(){
    auto f=fixture();auto root=scroll_pane(f,0,0,100,60,{},0,ui::Overflow::Visible);
    auto first=spawn(f,absolute(0,0,20,20),root,0);focus(f,first);
    auto clip_node=absolute(150,0,20,20);clip_node.overflow_x=ui::Overflow::Clip;
    auto clipping=spawn(f,clip_node,root,1);auto inner=scroll_pane(f,40,0,60,60,clipping);
    auto impossible=spawn(f,absolute(0,80,20,20),inner);focus(f,impossible);
    auto hidden=spawn(f,absolute(0,80,20,20),root,2);focus(f,hidden);add(f,hidden,f.ids.visibility,ui::Visibility{false});
    auto disabled=spawn(f,absolute(0,90,20,20),root,3);focus(f,disabled);add(f,disabled,f.ids.disabled,ui::Disabled{});
    auto no_opt=spawn(f,absolute(0,100,20,20),root,4);focus(f,no_opt,false);
    auto last=spawn(f,absolute(0,140,20,20),root,5);focus(f,last);
    layout(f);check(key(f,ui::UI_TAB)==ui::TREE_OK&&f.route.focused==first,"first focus");
    check(key(f,ui::UI_TAB)==ui::TREE_OK,"search across impossible/hidden/disabled/plain");at(f,inner,0,0);at(f,root,0,100);revealed(f,last);
    // Pending scroll writes from a wheel or the caller must not be overwritten.
    get<ui::ScrollPosition>(f,root,f.ids.scroll)->y=80;
    check(key(f,ui::UI_TAB)==ui::TREE_OK&&!f.route.layout_required,"outstanding scroll prevents reveal");at(f,root,0,80);
    close(f);
}
static void oversized(){
    auto f=fixture();auto root=scroll_pane(f,0,0,100,60,{},0,ui::Overflow::Visible);
    auto first=spawn(f,absolute(0,0,20,20),root,0);focus(f,first);
    auto tall=spawn(f,absolute(0,100,20,120),root,1);focus(f,tall);
    layout(f);check(key(f,ui::UI_TAB)==ui::TREE_OK&&key(f,ui::UI_TAB)==ui::TREE_OK,"oversized target");at(f,root,0,100);revealed(f,tall);
    check(key(f,ui::UI_TAB)==ui::TREE_OK,"wrap from oversized");at(f,root,0,0);revealed(f,first);close(f);
}
int main(){simple();typed_and_pointer();modal();nested();blocked();oversized();puts("UI scroll focus: nearest nested two-axis offsets, reverse/wrap, rollback, stale route, hidden/disabled and oversized PASS");}
