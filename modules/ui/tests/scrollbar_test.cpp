#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::ecs;
using namespace veingine::ui;
namespace {
void require(bool ok,const char *label,int line){if(!ok){fprintf(stderr,"scrollbar %d: %s\n",line,label);exit(1);}}
#define CHECK(x) require(bool(x),#x,__LINE__)
constexpr UiRect view{0,0,320,240};
constexpr UiColor track{.12f,.18f,.24f,1},thumb{.35f,.7f,.8f,1},accent{.8f,.3f,.6f,1};
constexpr ScrollbarStyle style{track,thumb,thumb,thumb,track,track,accent,accent,0};
struct Fixture {EcsWorld *w{};UiTree *tree{};UiContext *ctx{};UiComponents ids{};UiTreeRoute route{};};
Fixture fixture(){Fixture f{};f.w=ecs_create({32,ui_component_count(),12});f.tree=ui_tree_create({32,4,10});f.ctx=ui_create({4096,128,16,1,{}});CHECK(f.w&&f.tree&&f.ctx&&ui_register_components(f.w,&f.ids)==ECS_OK);return f;}
void destroy(Fixture &f){ui_destroy(f.ctx);ui_tree_destroy(f.tree);ecs_destroy(f.w);}
Node box(float x,float y,float width,float height){Node n{};n.position_type=PositionType::Absolute;n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);return n;}
EcsEntity node(Fixture &f,Node n,Parent p={}){EcsEntity e{};CHECK(ui_node_spawn(f.w,f.ids,n,p,&e)==ECS_OK);return e;}
EcsEntity bar(Fixture &f,Node n,EcsEntity target,UiAxis axis,float min_thumb=10,Parent p={}){
    auto e=node(f,n,p);const Scrollbar s{target,axis,min_thumb,15};CHECK(ecs_add(f.w,e,f.ids.scrollbar,&s)==ECS_OK&&ecs_has(f.w,e,f.ids.interaction)&&ecs_has(f.w,e,f.ids.focus));
    CHECK(ecs_add(f.w,e,f.ids.scrollbar_style,&style)==ECS_OK);return e;
}
TreeStatus layout(Fixture &f){return ui_tree_layout(f.tree,f.w,f.ids,view);}
ScrollPosition &scroll(Fixture &f,EcsEntity e){auto *p=static_cast<ScrollPosition*>(ecs_get(f.w,e,f.ids.scroll));CHECK(p);return *p;}
ComputedNode computed(Fixture &f,EcsEntity e){auto *p=static_cast<const ComputedNode*>(ecs_get_const(f.w,e,f.ids.computed));CHECK(p);return *p;}
Interaction interaction(Fixture &f,EcsEntity e){auto *p=static_cast<const Interaction*>(ecs_get_const(f.w,e,f.ids.interaction));CHECK(p);return *p;}
void input(Fixture &f,UiPoint point={},bool down=false,bool press=false,bool release=false,uint32_t keys=0,float wheel=0,bool available=true){
    UiInput in{point,wheel,down,press,release,keys,nullptr,0};in.pointer_available=available;CHECK(ui_tree_interact(f.tree,in,&f.route)==TREE_OK);
}
bool near(float a,float b){return fabsf(a-b)<.002f;}
void bounds(Fixture &f,UiRect expected,unsigned occurrences){
    CHECK(ui_begin(f.ctx,view,{})==UI_OK&&ui_tree_draw(f.tree,f.ctx)==TREE_OK&&ui_end(f.ctx)==UI_OK);
    UiDrawData d{};CHECK(ui_draw_data(f.ctx,&d)==UI_OK);
    unsigned found=0;
    for(uint32_t i=0;i+5<d.vertex_count;i+=6){
        const auto &v=d.vertices[i];if(v.color[0]!=thumb.r||v.color[1]!=thumb.g||v.color[2]!=thumb.b||v.color[3]!=thumb.a)continue;
        float x=v.position[0],y=v.position[1],right=x,bottom=y;
        for(uint32_t j=1;j<6;++j){const auto &p=d.vertices[i+j];x=fminf(x,p.position[0]);y=fminf(y,p.position[1]);right=fmaxf(right,p.position[0]);bottom=fmaxf(bottom,p.position[1]);}
        if(near(x,expected.x)&&near(y,expected.y)&&near(right-x,expected.width)&&near(bottom-y,expected.height))++found;
    }
    CHECK(found==occurrences);
}
void ordinary(){
    auto f=fixture();Node pane=box(10,10,100,100);pane.overflow_x=pane.overflow_y=Overflow::Scroll;
    const auto target=node(f,pane);const ScrollPosition zero{};CHECK(ecs_add(f.w,target,f.ids.scroll,&zero)==ECS_OK);
    const auto content=node(f,box(0,0,300,300),{target,0});
    const auto vertical=bar(f,box(115,10,12,100),target,UI_VERTICAL);
    const auto horizontal=bar(f,box(10,115,100,12),target,UI_HORIZONTAL);
    CHECK(layout(f)==TREE_OK&&computed(f,target).max_scroll.x==200&&computed(f,target).max_scroll.y==200);
    const auto bytes=ui_tree_stats(f.tree).allocated_bytes;
    bounds(f,{115,10,12,100.f/3},1);bounds(f,{10,115,100.f/3,12},1);
    input(f,{121,20},true,true);CHECK(scroll(f,target).y==0&&!f.route.layout_required&&f.route.pointer_consumed&&f.route.focused==vertical);
    input(f,{121,20},true);CHECK(scroll(f,target).y==0&&!f.route.layout_required);
    input(f,{121,53.333333f},true);CHECK(near(scroll(f,target).y,100)&&f.route.layout_required&&!interaction(f,vertical).clicked);
    CHECK(computed(f,target).scroll.y==0&&layout(f)==TREE_OK&&near(computed(f,target).scroll.y,100)&&ui_tree_stats(f.tree).allocated_bytes==bytes);
    bounds(f,{115,43.333333f,12,100.f/3},1);
    input(f,{250,140},true);CHECK(scroll(f,target).y==200&&f.route.layout_required&&f.route.pointer_consumed&&layout(f)==TREE_OK);
    input(f,{250,140},false,false,true);CHECK(!interaction(f,vertical).clicked);
    input(f,{},false,false,false,UI_HOME);CHECK(scroll(f,target).y==0&&f.route.layout_required&&ui_tree_interact(f.tree,{},&f.route)==TREE_STALE&&layout(f)==TREE_OK);
    input(f,{},false,false,false,UI_DOWN);CHECK(scroll(f,target).y==15&&f.route.layout_required&&layout(f)==TREE_OK);
    input(f,{},false,false,false,UI_RIGHT);CHECK(scroll(f,target).y==15&&!f.route.layout_required);
    input(f,{20,20},false,false,false,0,-1);CHECK(scroll(f,target).y==25&&f.route.layout_required&&layout(f)==TREE_OK);
    input(f,{20,20},false,false,false,0,1);CHECK(scroll(f,target).y==15&&f.route.layout_required&&layout(f)==TREE_OK);
    // A caller's queued offset must not be overwritten using stale thumb geometry.
    scroll(f,target).y=37;input(f,{},false,false,false,UI_END);
    CHECK(scroll(f,target).y==37&&f.route.layout_required&&layout(f)==TREE_OK);
    scroll(f,target).y=15;CHECK(layout(f)==TREE_OK);
    // Track click centers the thumb, then dragging follows the same grab point.
    input(f,{60,121},true,true);CHECK(near(scroll(f,target).x,100)&&scroll(f,target).y==15&&f.route.layout_required&&layout(f)==TREE_OK);
    input(f,{60,121},false,false,true);CHECK(!interaction(f,horizontal).clicked&&!f.route.layout_required);
    input(f,{},false,false,false,UI_END);CHECK(scroll(f,target).x==200&&f.route.layout_required&&layout(f)==TREE_OK);
    input(f,{60,121},false,false,false,0,1);CHECK(scroll(f,target).x==190&&f.route.wheel_consumed&&f.route.layout_required&&layout(f)==TREE_OK);
    // A loss of pointer or Escape cancels the existing capture, not a second click.
    CHECK(ui_tree_focus(f.tree,vertical)==TREE_OK);input(f,{121,20},true,true);CHECK(!f.route.layout_required);
    input(f,{121,100},true,false,false,0,0,false);CHECK(scroll(f,target).y==15&&!f.route.layout_required&&f.route.pointer_consumed);
    input(f,{121,100},false,false,true);CHECK(scroll(f,target).y==15&&!interaction(f,vertical).clicked);
    input(f,{121,20},true,true);input(f,{121,90},true,false,false,UI_ESCAPE);CHECK(scroll(f,target).y==15);
    input(f,{121,90},false,false,true);CHECK(scroll(f,target).y==15&&!interaction(f,vertical).clicked);
    input(f,{121,20},true,true);input(f,{121,40},true);CHECK(f.route.layout_required);
    const float prior=scroll(f,target).y;
    CHECK(ui_tree_interact(f.tree,{},&f.route)==TREE_STALE&&layout(f)==TREE_OK);
    input(f,{121,90},true);input(f,{121,90},false,false,true);CHECK(scroll(f,target).y==prior&&!interaction(f,vertical).clicked);
    scroll(f,target).y=15;CHECK(layout(f)==TREE_OK);
    // Invalid target or incompatible axis rejects before computed publication.
    const auto saved=computed(f,target);auto bad=*static_cast<const Scrollbar*>(ecs_get_const(f.w,vertical,f.ids.scrollbar));const auto valid=bad;
    bad.target=vertical;CHECK(ecs_set(f.w,vertical,f.ids.scrollbar,&bad)==ECS_OK&&layout(f)==TREE_INVALID&&computed(f,target).scroll.y==saved.scroll.y);
    bad=valid;bad.axis=static_cast<UiAxis>(7);CHECK(ecs_set(f.w,vertical,f.ids.scrollbar,&bad)==ECS_OK&&layout(f)==TREE_INVALID);
    bad=valid;bad.min_thumb=NAN;CHECK(ecs_set(f.w,vertical,f.ids.scrollbar,&bad)==ECS_OK&&layout(f)==TREE_INVALID);
    CHECK(ecs_set(f.w,vertical,f.ids.scrollbar,&valid)==ECS_OK&&layout(f)==TREE_OK);
    auto malformed=style;malformed.border_width=-1;CHECK(ecs_set(f.w,vertical,f.ids.scrollbar_style,&malformed)==ECS_OK&&layout(f)==TREE_INVALID);
    CHECK(ecs_set(f.w,vertical,f.ids.scrollbar_style,&style)==ECS_OK&&layout(f)==TREE_OK);
    const Slider duplicate{};CHECK(ecs_add(f.w,vertical,f.ids.slider,&duplicate)==ECS_OK&&layout(f)==TREE_INVALID);
    CHECK(ecs_remove(f.w,vertical,f.ids.slider)==ECS_OK&&layout(f)==TREE_OK);
    const Parent inside{target,0};CHECK(ecs_set(f.w,vertical,f.ids.parent,&inside)==ECS_OK&&layout(f)==TREE_INVALID);
    const Parent root{};CHECK(ecs_set(f.w,vertical,f.ids.parent,&root)==ECS_OK&&layout(f)==TREE_OK);
    const Visibility hidden{false};CHECK(ecs_add(f.w,target,f.ids.visibility,&hidden)==ECS_OK&&layout(f)==TREE_OK&&ui_tree_focus(f.tree,vertical)==TREE_INVALID);
    input(f,{121,90},true,true);input(f,{121,90},false,false,true);CHECK(scroll(f,target).y==15&&!interaction(f,vertical).clicked);
    CHECK(ecs_remove(f.w,target,f.ids.visibility)==ECS_OK&&layout(f)==TREE_OK);
    const Disabled disabled{};CHECK(ecs_add(f.w,target,f.ids.disabled,&disabled)==ECS_OK&&layout(f)==TREE_OK&&ui_tree_focus(f.tree,horizontal)==TREE_INVALID);
    CHECK(ecs_remove(f.w,target,f.ids.disabled)==ECS_OK&&layout(f)==TREE_OK);
    const auto small=box(0,0,100,100);CHECK(ecs_set(f.w,content,f.ids.node,&small)==ECS_OK&&layout(f)==TREE_OK&&ui_tree_focus(f.tree,vertical)==TREE_INVALID);
    CHECK(computed(f,target).max_scroll.y==0);
    CHECK(ecs_despawn(f.w,content)==ECS_OK&&ecs_despawn(f.w,target)==ECS_OK&&layout(f)==TREE_INVALID&&ui_tree_interact(f.tree,{},&f.route)==TREE_STALE);
    destroy(f);
}
void virtual_list(){
    auto f=fixture();Node pane=box(10,10,110,60);pane.overflow_y=Overflow::Scroll;
    const auto list=node(f,pane);const VirtualList model{100000,20,2,1};CHECK(ecs_add(f.w,list,f.ids.virtual_list,&model)==ECS_OK);
    EcsEntity rows[4]{};const VirtualRow initial{};const Interaction state{};
    for(uint32_t i=0;i<4;++i){rows[i]=node(f,Node{},{list,int32_t(i)});CHECK(ecs_add(f.w,rows[i],f.ids.virtual_row,&initial)==ECS_OK&&ecs_add(f.w,rows[i],f.ids.interaction,&state)==ECS_OK);}
    const auto v=bar(f,box(125,10,12,60),list,UI_VERTICAL,12);
    CHECK(layout(f)==TREE_OK);bounds(f,{125,10,12,12},1);
    auto horizontal=*static_cast<const Scrollbar*>(ecs_get_const(f.w,v,f.ids.scrollbar));const auto vertical=horizontal;horizontal.axis=UI_HORIZONTAL;
    CHECK(ecs_set(f.w,v,f.ids.scrollbar,&horizontal)==ECS_OK&&layout(f)==TREE_INVALID);
    CHECK(ecs_set(f.w,v,f.ids.scrollbar,&vertical)==ECS_OK&&layout(f)==TREE_OK);
    auto item=[&](uint32_t slot){return static_cast<const VirtualRow*>(ecs_get_const(f.w,rows[slot],f.ids.virtual_row))->item;};
    CHECK(item(0)==0);
    input(f,{130,16},true,true);CHECK(!f.route.layout_required);
    input(f,{130,64},true);CHECK(scroll(f,list).y==computed(f,list).max_scroll.y&&f.route.layout_required);
    CHECK(computed(f,list).scroll.y==0&&layout(f)==TREE_OK&&ui_tree_focused(f.tree)==v);
    CHECK(item(0)>=99996&&(item(0)==99999||item(1)==99999||item(2)==99999||item(3)==99999));
    input(f,{130,64},false,false,true);CHECK(!interaction(f,v).clicked);
    input(f,{},false,false,false,UI_HOME);CHECK(f.route.layout_required&&layout(f)==TREE_OK&&item(0)==0&&scroll(f,list).y==0);
    input(f,{130,16},true,true);auto revised=model;revised.revision=2;
    CHECK(ecs_set(f.w,list,f.ids.virtual_list,&revised)==ECS_OK&&layout(f)==TREE_OK);
    input(f,{130,60},true);CHECK(!f.route.layout_required&&scroll(f,list).y==0);
    input(f,{130,60},false,false,true);CHECK(!interaction(f,v).clicked);
    // Cross-popup binding is rejected, and an independent active modal traps input.
    Node popup_node=box(180,10,100,100);const auto pop=node(f,popup_node);const Popup popup{false,true,true,true};
    CHECK(ecs_add(f.w,pop,f.ids.popup,&popup)==ECS_OK&&layout(f)==TREE_OK&&ui_tree_popup_open(f.tree,pop)==TREE_OK&&layout(f)==TREE_OK);
    input(f,{130,60},true,true);CHECK(f.route.closed_popup==pop&&scroll(f,list).y==0&&f.route.pointer_consumed);
    input(f,{130,60},false,false,true);CHECK(scroll(f,list).y==0);
    const Parent cross{pop,0};CHECK(ecs_set(f.w,v,f.ids.parent,&cross)==ECS_OK&&layout(f)==TREE_INVALID);
    const Parent root{};CHECK(ecs_set(f.w,v,f.ids.parent,&root)==ECS_OK&&layout(f)==TREE_OK);
    destroy(f);
}
void popup_and_rebinding(){
    auto f=fixture();
    const auto popup=node(f,box(20,25,240,180));const Popup open{true,true,true,true};
    CHECK(ecs_add(f.w,popup,f.ids.popup,&open)==ECS_OK);
    Node list_node=box(0,0,100,60);list_node.overflow_y=Overflow::Scroll;
    const auto outer=node(f,list_node,{popup,0});const VirtualList model{20,55,0,1};
    CHECK(ecs_add(f.w,outer,f.ids.virtual_list,&model)==ECS_OK);
    EcsEntity rows[2]{};const VirtualRow initial{};
    for(uint32_t i=0;i<2;++i)rows[i]=node(f,Node{},{outer,int32_t(i)});
    for(auto e:rows)CHECK(ecs_add(f.w,e,f.ids.virtual_row,&initial)==ECS_OK);
    Node inner_node=box(0,0,70,45);inner_node.overflow_y=Overflow::Scroll;
    const auto inner=node(f,inner_node,{rows[0],0});const ScrollPosition initial_scroll{};
    CHECK(ecs_add(f.w,inner,f.ids.scroll,&initial_scroll)==ECS_OK);
    node(f,box(0,0,60,200),{inner,0});
    const auto v=bar(f,box(110,0,12,60),inner,UI_VERTICAL,12,{popup,1});
    CHECK(layout(f)==TREE_OK&&computed(f,inner).visible&&ui_tree_focus(f.tree,v)==TREE_OK);
    input(f,{},false,false,false,UI_END);CHECK(f.route.layout_required&&layout(f)==TREE_OK&&scroll(f,inner).y==155);
    input(f,{},false,false,false,UI_HOME);CHECK(f.route.layout_required&&layout(f)==TREE_OK&&scroll(f,inner).y==0);
    const auto br=computed(f,v).content;
    input(f,{br.x+6,br.y+5},true,true);CHECK(!f.route.layout_required&&ui_tree_focused(f.tree)==v);
    // Target entity is a descendant of a pooled outer row. Rebinding that
    // row while the bar lives outside it must cancel the old gesture.
    scroll(f,outer).y=55;CHECK(layout(f)==TREE_OK&&static_cast<const VirtualRow*>(ecs_get_const(f.w,rows[0],f.ids.virtual_row))->item==1);
    input(f,{br.x+6,br.y+50},true);input(f,{br.x+6,br.y+50},false,false,true);
    CHECK(scroll(f,inner).y==0&&!interaction(f,v).clicked);
    CHECK(ui_tree_popup_close(f.tree,popup)==TREE_OK&&!ui_tree_focused(f.tree).generation);
    destroy(f);
}
}
int main(){ordinary();virtual_list();popup_and_rebinding();puts("ECS scrollbar: both axes, proportional thumb, input capture, authored/invalid targets, popup and 100k virtual list PASS");}
