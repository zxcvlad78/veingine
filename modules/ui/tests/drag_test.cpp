#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <math.h>
using namespace veingine::ui;
using namespace veingine::ecs;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
int main(){
    auto *w=ecs_create({32,ui_component_count(),16});auto *tree=ui_tree_create({32,8,20});
    auto *ctx=ui_create({4096,128,8,1,{}});UiComponents ids{};
    CHECK(w&&tree&&ctx&&ui_register_components(w,&ids)==ECS_OK);
    auto make=[&](float x,float y,float width,float height,EcsEntity parent,int32_t order,EcsEntity *out){
        Node n{};n.position_type=PositionType::Absolute;n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);
        return ui_node_spawn(w,ids,n,{parent,order},out)==ECS_OK;
    };
    const UiRect viewport{0,0,240,160};
    EcsEntity a{},b{},blocker{},popup{},p_source{},p_target{};
    CHECK(make(0,0,40,40,{},0,&a)&&make(70,0,40,40,{},1,&b)&&make(70,0,40,40,{},2,&blocker));
    CHECK(make(0,60,180,90,{},3,&popup)&&make(0,0,40,40,popup,0,&p_source)&&make(70,0,40,40,popup,1,&p_target));
    const DragSource source{{1,{71,9},2},5,{13,{0,1,1,-1},{16,16},{1,1,1,.75f}},{4,4},true};
    const DropTarget target{1,{2,{101,9},3},true};
    const Visibility invisible{false},visible{true};
    const Interaction inter{};
    const Popup modal{true,true,true,true,{}};
    CHECK(ecs_add(w,a,ids.drag_source,&source)==ECS_OK&&ecs_has(w,a,ids.interaction)&&
          ecs_add(w,b,ids.drop_target,&target)==ECS_OK&&ecs_has(w,b,ids.interaction)&&
          ecs_add(w,blocker,ids.interaction,&inter)==ECS_OK&&ecs_add(w,blocker,ids.visibility,&invisible)==ECS_OK&&
          ecs_add(w,popup,ids.popup,&modal)==ECS_OK&&ecs_add(w,p_source,ids.drag_source,&source)==ECS_OK&&
          ecs_add(w,p_target,ids.drop_target,&target)==ECS_OK);
    const Popup closed{};
    CHECK(ecs_set(w,popup,ids.popup,&closed)==ECS_OK);
    auto layout=[&](){return ui_tree_layout(tree,w,ids,viewport);};
    auto clicked=[&](EcsEntity e){return static_cast<const Interaction *>(ecs_get_const(w,e,ids.interaction))->clicked;};
    UiTreeRoute route{};
    auto input=[&](UiPoint p={},bool down=false,bool press=false,bool release=false,uint32_t keys=0,float wheel=0){
        return ui_tree_interact(tree,{p,wheel,down,press,release,keys,nullptr,0},&route)==TREE_OK;
    };
    auto drag=[&](){return input({10,10},true,true)&&input({90,10},true)&&route.drag_started.entity==a&&ui_tree_drag_view(tree).target.entity==b;};
    CHECK(layout()==TREE_OK);
    const size_t bytes=ui_tree_stats(tree).allocated_bytes;
    CHECK(input({10,10},true,true)&&!ui_tree_drag_view(tree).dragging&&input({14,10},false,false,true)&&clicked(a)&&!route.drop.source.entity.generation);
    CHECK(input({10,10},true,true)&&input({15,10},true)&&route.drag_started.entity==a&&ui_tree_drag_view(tree).dragging);
    CHECK(input({15,10},false,false,true)&&!clicked(a)&&!route.drop.source.entity.generation);
    CHECK(drag());
    CHECK(ui_begin(ctx,viewport,{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK);
    UiDrawData draw{};CHECK(ui_draw_data(ctx,&draw)==UI_OK&&draw.vertex_count==6);
    CHECK(input({90,10},false,false,true)&&route.drop.source.entity==a&&route.drop.target.entity==b&&
          route.drop.source.token.key[0]==71&&route.drop.target.token.key[0]==101&&route.drop.target.token.revision==3&&
          route.pointer_consumed&&!clicked(a)&&!clicked(b)&&!ui_tree_drag_view(tree).source.entity.generation);
    CHECK(input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    // Release without a held target confirmation cannot successfully drop.
    CHECK(input({10,10},true,true)&&input({90,10},false,false,true)&&!route.drop.source.entity.generation&&!clicked(a));
    CHECK(ecs_set(w,blocker,ids.visibility,&visible)==ECS_OK&&layout()==TREE_OK);
    CHECK(input({10,10},true,true)&&input({90,10},true)&&!ui_tree_drag_view(tree).target.entity.generation&&
          input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(ecs_set(w,blocker,ids.visibility,&invisible)==ECS_OK&&layout()==TREE_OK);
    auto wrong=target;wrong.accepted_type=5;
    CHECK(ecs_set(w,b,ids.drop_target,&wrong)==ECS_OK&&layout()==TREE_OK&&input({10,10},true,true)&&input({90,10},true)&&
          !ui_tree_drag_view(tree).target.entity.generation&&input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(ecs_set(w,b,ids.drop_target,&target)==ECS_OK&&layout()==TREE_OK&&drag());
    auto next=target;++next.token.revision;
    CHECK(ecs_set(w,b,ids.drop_target,&next)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).target.entity.generation);
    CHECK(input({90,10},true)&&!ui_tree_drag_view(tree).target.entity.generation&&input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(ecs_set(w,b,ids.drop_target,&target)==ECS_OK&&layout()==TREE_OK&&drag());
    auto rebound=source;++rebound.token.revision;
    CHECK(ecs_set(w,a,ids.drag_source,&rebound)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).source.entity.generation&&
          input({90,10},false,false,true)&&route.pointer_consumed&&!route.drop.source.entity.generation);
    CHECK(ecs_set(w,a,ids.drag_source,&source)==ECS_OK&&layout()==TREE_OK&&drag());
    auto scoped=source;++scoped.token.scope;
    CHECK(ecs_set(w,a,ids.drag_source,&scoped)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).source.entity.generation&&
          input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(ecs_set(w,a,ids.drag_source,&source)==ECS_OK&&layout()==TREE_OK&&drag()&&input({90,10})&&
          !ui_tree_drag_view(tree).source.entity.generation&&input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    const Disabled disabled{};
    CHECK(ecs_add(w,b,ids.disabled,&disabled)==ECS_OK&&layout()==TREE_OK&&input({10,10},true,true)&&input({90,10},true)&&
          !ui_tree_drag_view(tree).target.entity.generation&&input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(ecs_remove(w,b,ids.disabled)==ECS_OK&&layout()==TREE_OK&&drag());
    CHECK(ecs_add(w,a,ids.disabled,&disabled)==ECS_OK&&ui_tree_interact(tree,{},&route)==TREE_STALE&&layout()==TREE_OK&&
          !ui_tree_drag_view(tree).source.entity.generation&&input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(ecs_remove(w,a,ids.disabled)==ECS_OK&&layout()==TREE_OK&&drag());
    CHECK(ui_tree_layout(tree,w,ids,{0,0,50,160})==TREE_OK&&!ui_tree_drag_view(tree).source.entity.generation&&
          input({90,10},false,false,true)&&!route.drop.source.entity.generation&&layout()==TREE_OK);
    CHECK(drag());
    const auto old_target=b;
    CHECK(ecs_despawn(w,b)==ECS_OK&&make(70,0,40,40,{},1,&b)&&b!=old_target&&
          ecs_add(w,b,ids.drop_target,&target)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).target.entity.generation&&
          input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(drag());
    const auto old_source=a;
    CHECK(ecs_despawn(w,a)==ECS_OK&&make(0,0,40,40,{},0,&a)&&a!=old_source&&
          ecs_add(w,a,ids.drag_source,&source)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).source.entity.generation&&
          input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    // Programmatic modal scope changes cancel capture; Escape first cancels drag.
    Popup authored{false,true,true,true,{}};
    CHECK(ecs_set(w,popup,ids.popup,&authored)==ECS_OK&&layout()==TREE_OK&&drag()&&ui_tree_popup_open(tree,popup)==TREE_OK&&layout()==TREE_OK&&
          !ui_tree_drag_view(tree).source.entity.generation&&input({90,70},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(input({10,70},true,true)&&input({90,70},true)&&ui_tree_drag_view(tree).target.entity==p_target);
    CHECK(input({90,70},true,false,false,UI_ESCAPE)&&!route.closed_popup.generation&&!ui_tree_drag_view(tree).source.entity.generation);
    CHECK(input({90,70},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(input({},false,false,false,UI_ESCAPE)&&route.closed_popup==popup);
    // Failed layout cannot retain a stale capture. Repeated gestures allocate no tree memory.
    CHECK(layout()==TREE_OK&&drag());
    auto bad=source;bad.threshold=NAN;
    CHECK(ecs_set(w,a,ids.drag_source,&bad)==ECS_OK&&layout()==TREE_INVALID&&!ui_tree_drag_view(tree).source.entity.generation);
    CHECK(ecs_set(w,a,ids.drag_source,&source)==ECS_OK&&layout()==TREE_OK&&input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    for(unsigned i=0;i<1000;++i){
        CHECK(drag()&&input({90,10},false,false,true)&&route.drop.target.entity==b);
        CHECK(ui_tree_stats(tree).allocated_bytes==bytes);
    }
    // A three-row pool representing 100k logical rows. Scrolling rebinds
    // destinations, and an outer model revision invalidates a held source.
    EcsEntity list{},rows[3]{};
    Node list_node{};list_node.position_type=PositionType::Absolute;list_node.left=px(150);list_node.top=px(0);
    list_node.width=px(80);list_node.height=px(45);list_node.overflow_y=Overflow::Scroll;
    const Node row{};const VirtualRow initial{};const VirtualList model{100000,20,2,1};
    CHECK(ui_node_spawn(w,ids,list_node,{},&list)==ECS_OK&&ecs_add(w,list,ids.virtual_list,&model)==ECS_OK);
    for(int i=0;i<3;++i)CHECK(ui_node_spawn(w,ids,row,{list,i},&rows[i])==ECS_OK&&ecs_add(w,rows[i],ids.virtual_row,&initial)==ECS_OK&&
          ecs_add(w,rows[i],ids.drop_target,&target)==ECS_OK);
    CHECK(ecs_add(w,rows[0],ids.drag_source,&source)==ECS_OK&&layout()==TREE_OK);
    CHECK(input({10,10},true,true)&&input({160,10},true)&&ui_tree_drag_view(tree).target.entity==rows[0]);
    CHECK(input({160,10},true,false,false,0,-1)&&route.layout_required&&route.wheel_consumed&&layout()==TREE_OK&&
          !ui_tree_drag_view(tree).target.entity.generation);
    CHECK(input({160,10},true)&&!ui_tree_drag_view(tree).target.entity.generation&&input({160,10},false,false,true)&&!route.drop.source.entity.generation);
    auto *offset=static_cast<ScrollPosition *>(ecs_get(w,list,ids.scroll));CHECK(offset);offset->y=0;
    CHECK(layout()==TREE_OK&&input({160,10},true,true)&&input({90,10},true)&&ui_tree_drag_view(tree).source.entity==rows[0]);
    auto revised=model;++revised.revision;
    CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).source.entity.generation&&
          input({90,10},false,false,true)&&route.pointer_consumed&&!route.drop.source.entity.generation);
    EcsEntity child{};CHECK(make(0,0,20,10,rows[0],0,&child)&&ecs_add(w,child,ids.drag_source,&source)==ECS_OK&&layout()==TREE_OK);
    CHECK(input({155,5},true,true)&&input({90,10},true)&&ui_tree_drag_view(tree).source.entity==child);
    ++revised.revision;
    CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).source.entity.generation&&
          input({90,10},false,false,true)&&route.pointer_consumed&&!route.drop.source.entity.generation);
    EcsEntity slider{};const Slider slider_value{};
    CHECK(make(0,110,40,25,{},4,&slider)&&ecs_add(w,slider,ids.slider,&slider_value)==ECS_OK&&
          ecs_add(w,slider,ids.drop_target,&target)==ECS_OK&&layout()==TREE_INVALID);
    CHECK(ecs_remove(w,slider,ids.drop_target)==ECS_OK&&layout()==TREE_OK);
    CHECK(input({10,120},true,true)&&input({30,120},true)&&input({30,120},false,false,true)&&!route.drop.source.entity.generation);
    // Stable scroll-pane item, unlike a recycled virtual row: opt-in
    // retained capture across clipping, still exact target confirmation.
    EcsEntity scroll_pane{},scroll_source{},scroll_extent{};
    Node pane{};pane.position_type=PositionType::Absolute;pane.left=px(150);pane.top=px(70);
    pane.width=px(80);pane.height=px(60);pane.overflow_y=Overflow::Scroll;
    const ScrollPosition zero{};
    CHECK(ui_node_spawn(w,ids,pane,{},&scroll_pane)==ECS_OK&&ecs_add(w,scroll_pane,ids.scroll,&zero)==ECS_OK&&
          make(0,0,40,30,scroll_pane,0,&scroll_source)&&make(0,140,40,30,scroll_pane,1,&scroll_extent));
    auto stable=source;stable.retain_when_scrolled=true;
    CHECK(ecs_add(w,scroll_source,ids.drag_source,&stable)==ECS_OK&&layout()==TREE_OK);
    CHECK(input({160,80},true,true)&&input({90,10},true)&&ui_tree_drag_view(tree).source.entity==scroll_source&&
          input({160,100},true,false,false,0,-10)&&route.wheel_consumed&&route.layout_required&&layout()==TREE_OK&&
          ui_tree_drag_view(tree).source.entity==scroll_source&&!ui_tree_drag_view(tree).target.entity.generation);
    CHECK(input({90,10},true)&&ui_tree_drag_view(tree).target.entity==b&&input({90,10},false,false,true)&&
          route.drop.source.entity==scroll_source&&route.drop.target.entity==b);
    CHECK(ecs_set(w,scroll_pane,ids.scroll,&zero)==ECS_OK&&layout()==TREE_OK&&input({160,80},true,true)&&input({90,10},true));
    CHECK(input({160,100},true,false,false,0,-10)&&layout()==TREE_OK&&ui_tree_drag_view(tree).dragging);
    ++stable.token.revision;
    CHECK(ecs_set(w,scroll_source,ids.drag_source,&stable)==ECS_OK&&layout()==TREE_OK&&!ui_tree_drag_view(tree).source.entity.generation&&
          input({90,10},false,false,true)&&!route.drop.source.entity.generation);
    CHECK(ui_tree_stats(tree).allocated_bytes==bytes);
    ui_destroy(ctx);ui_tree_destroy(tree);ecs_destroy(w);puts("ECS drag/drop exact value, modal, stale, virtual pool and passive preview PASS");return 0;
}
