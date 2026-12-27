#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <math.h>
using namespace veingine::ecs;
using namespace veingine::ui;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
int main(){
    auto *w=ecs_create({20,ui_component_count(),12});auto *tree=ui_tree_create({20,4,22});UiComponents ids{};
    CHECK(w&&tree&&ui_register_components(w,&ids)==ECS_OK);
    Node list_node{};list_node.position_type=PositionType::Absolute;list_node.left=px(10);list_node.top=px(0);
    list_node.width=px(100);list_node.height=percent(100);list_node.overflow_y=Overflow::Scroll;
    EcsEntity list{},rows[4]{};
    CHECK(ui_node_spawn(w,ids,list_node,{},&list)==ECS_OK);
    const VirtualList model{100000,20,2,1};CHECK(ecs_add(w,list,ids.virtual_list,&model)==ECS_OK&&ecs_has(w,list,ids.scroll));
    const Node row{};const FocusTarget focus{true,false,true}; // generic reveal must not interfere with virtual seek/rebind
    const Interaction interaction{};const VirtualRow initial{};
    for(int i=0;i<4;++i){
        CHECK(ui_node_spawn(w,ids,row,{list,i},&rows[i])==ECS_OK&&ecs_add(w,rows[i],ids.virtual_row,&initial)==ECS_OK&&
              ecs_add(w,rows[i],ids.interaction,&interaction)==ECS_OK&&ecs_add(w,rows[i],ids.focus,&focus)==ECS_OK);
    }
    auto layout=[&](float h=45){return ui_tree_layout(tree,w,ids,{0,0,180,h});};
    auto binding=[&](uint32_t slot){return *static_cast<const VirtualRow *>(ecs_get_const(w,rows[slot],ids.virtual_row));};
    auto computed=[&](EcsEntity e){return *static_cast<const ComputedNode *>(ecs_get_const(w,e,ids.computed));};
    auto scroll=[&](){return static_cast<ScrollPosition *>(ecs_get(w,list,ids.scroll));};
    auto clicked=[&](uint32_t slot){return static_cast<const Interaction *>(ecs_get_const(w,rows[slot],ids.interaction))->clicked;};
    UiTreeRoute route{};auto input=[&](UiPoint p={},bool down=false,bool press=false,bool release=false,uint32_t keys=0,float wheel=0){
        return ui_tree_interact(tree,{p,wheel,down,press,release,keys,nullptr,0},&route)==TREE_OK;
    };
    CHECK(layout()==TREE_OK&&binding(0).item==0&&binding(1).item==1&&binding(2).item==2&&binding(3).item==UINT32_MAX&&
          binding(0).owner==list&&binding(0).changed&&!computed(rows[3]).laid_out&&computed(list).max_scroll.y==2199953);
    const auto bytes=ui_tree_stats(tree).allocated_bytes;CHECK(ui_tree_stats(tree).nodes==5);
    CHECK(layout()==TREE_OK&&!binding(0).changed&&ui_tree_stats(tree).allocated_bytes==bytes);
    CHECK(input({20,15},true,true)&&input({20,15},true,false,false,0,-1)&&route.layout_required&&route.wheel_consumed);
    CHECK(ui_tree_interact(tree,{},&route)==TREE_STALE&&layout()==TREE_OK&&binding(0).item==1&&binding(0).changed);
    CHECK(input({20,15},false,false,true)&&route.pointer_consumed&&!clicked(0));
    CHECK(ui_tree_focus(tree,rows[1])==TREE_OK&&input({20,15},false,false,false,0,1)&&route.layout_required&&layout()==TREE_OK);
    CHECK(ui_tree_focused(tree)==rows[2]&&binding(2).item==2); // same logical item, new pooled node
    CHECK(input({},false,false,false,UI_END)&&route.layout_required&&layout()==TREE_OK);
    CHECK(scroll()->y==computed(list).max_scroll.y&&binding(2).item==99999&&ui_tree_focused(tree)==rows[2]);
    CHECK(input({},false,false,false,UI_HOME)&&route.layout_required&&layout()==TREE_OK&&scroll()->y==0&&ui_tree_focused(tree)==rows[0]);
    const Disabled disabled{};CHECK(ecs_add(w,rows[1],ids.disabled,&disabled)==ECS_OK&&layout()==TREE_OK&&
          input({},false,false,false,UI_DOWN)&&ui_tree_focused(tree)==rows[2]);
    CHECK(ecs_remove(w,rows[1],ids.disabled)==ECS_OK&&layout()==TREE_OK);
    CHECK(layout(80)==TREE_OK&&binding(3).item==3);
    const auto old=computed(list);
    CHECK(layout(140)==TREE_LIMIT&&computed(list).rect.height==old.rect.height&&binding(3).item==3);
    CHECK(layout()==TREE_OK&&binding(3).item==UINT32_MAX);
    CHECK(ui_tree_focus(tree,rows[0])==TREE_OK&&input({20,15},true,true));
    auto revised=model;revised.revision=2;
    CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_OK&&binding(0).changed&&binding(0).revision==2&&
          !ui_tree_focused(tree).generation&&input({20,15},false,false,true)&&!clicked(0));
    scroll()->y=9999999;CHECK(layout()==TREE_OK&&scroll()->y==computed(list).max_scroll.y);
    revised.item_count=1;revised.revision=3;
    CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_OK&&scroll()->y==0&&binding(0).item==0&&
          binding(1).item==UINT32_MAX&&!computed(rows[1]).visible);
    Node popup_node{};popup_node.position_type=PositionType::Absolute;popup_node.width=px(20);popup_node.height=px(10);
    EcsEntity pop{};const Popup popup{false,true,true,true};
    CHECK(ui_node_spawn(w,ids,popup_node,{rows[0],0},&pop)==ECS_OK&&ecs_add(w,pop,ids.popup,&popup)==ECS_OK&&
          layout()==TREE_OK&&ui_tree_popup_open(tree,pop)==TREE_OK&&layout()==TREE_OK);
    revised.item_count=100000;revised.revision=4;
    CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_OK&&scroll()->y==0&&
          !static_cast<const Popup *>(ecs_get_const(w,pop,ids.popup))->open);
    // Nested virtual lists cannot preserve stale capture/focus through an
    // outer binding change, even if the inner item/revision remains equal.
    Node inner_node{};inner_node.width=px(20);inner_node.height=px(10);inner_node.overflow_y=Overflow::Scroll;
    const VirtualList inner_model{1,10,0,1};EcsEntity inner{},inner_row{};
    CHECK(ui_node_spawn(w,ids,inner_node,{rows[0],1},&inner)==ECS_OK&&ecs_add(w,inner,ids.virtual_list,&inner_model)==ECS_OK&&
          ui_node_spawn(w,ids,row,{inner,0},&inner_row)==ECS_OK&&ecs_add(w,inner_row,ids.virtual_row,&initial)==ECS_OK&&
          ecs_add(w,inner_row,ids.interaction,&interaction)==ECS_OK&&ecs_add(w,inner_row,ids.focus,&focus)==ECS_OK&&layout()==TREE_OK);
    CHECK(input({12,5},true,true)&&ui_tree_focused(tree)==inner_row);
    revised.revision=5;CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_OK&&
          !ui_tree_focused(tree).generation&&input({12,5},false,false,true)&&
          !static_cast<const Interaction *>(ecs_get_const(w,inner_row,ids.interaction))->clicked);

    scroll()->y=21;CHECK(layout()==TREE_OK&&binding(0).item==1&&fabsf(computed(rows[0]).rect.y-1)<.01f);
    revised.revision=0;CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_INVALID);
    revised.revision=6;revised.row_height=NAN;CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout()==TREE_INVALID);
    // Uniform grid uses the same bounded pool and logical binding, not one
    // node per item. Geometry and keyboard seek account for rows/columns.
    revised={100000,20,2,7,2,4};scroll()->y=0;
    CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout(42)==TREE_OK&&
          binding(0).item==0&&binding(1).item==1&&binding(2).item==2&&binding(3).item==3&&
          computed(rows[0]).rect.width==48&&computed(rows[1]).rect.x==62&&computed(rows[2]).rect.y==22);
    CHECK(ui_tree_focus(tree,rows[0])==TREE_OK&&input({},false,false,false,UI_RIGHT)&&ui_tree_focused(tree)==rows[1]&&
          input({},false,false,false,UI_DOWN)&&ui_tree_focused(tree)==rows[3]&&
          input({},false,false,false,UI_DOWN)&&route.layout_required&&layout(42)==TREE_OK&&binding(3).item==5&&ui_tree_focused(tree)==rows[3]);
    CHECK(input({},false,false,false,UI_HOME)&&route.layout_required&&layout(42)==TREE_OK&&binding(0).item==0);
    CHECK(input({20,15},true,true)&&input({20,15},true,false,false,0,-1)&&route.layout_required&&layout(42)==TREE_OK&&
          binding(0).item==2&&input({20,15},false,false,true)&&!clicked(0));
    revised.columns=0;CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout(42)==TREE_INVALID);
    revised.columns=2;revised.column_gap=101;CHECK(ecs_set(w,list,ids.virtual_list,&revised)==ECS_OK&&layout(42)==TREE_INVALID);
    ui_tree_destroy(tree);ecs_destroy(w);return 0;
}
