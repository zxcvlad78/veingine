#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
using namespace veingine::ecs;
using namespace veingine::ui;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
int main(){
    auto *w=ecs_create({20,ui_component_count(),12});auto *tree=ui_tree_create({20,4,20});
    const UiColor panel{.1f,.1f,.1f,1},light{1,1,1,1};
    const UiStyle style{panel,panel,panel,panel,light,light,light,2,1,3};
    auto *ctx=ui_create({4096,128,8,1,style});UiComponents ids{};
    CHECK(w&&tree&&ctx&&ui_register_components(w,&ids)==ECS_OK);
    const UiGlyph glyphs[]{{'a',5,8,0,8,5,{0,0,1,1}}};
    const UiFont font{glyphs,1,10,8,2,'a',10};
    Tooltip hint{{"aaaa",4},{&font,10},100,false};
    auto make=[&](float x,float y,float width,float height,EcsEntity parent,int32_t order,EcsEntity *out){
        Node n{};n.position_type=PositionType::Absolute;n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);
        return ui_node_spawn(w,ids,n,{parent,order},out)==ECS_OK;
    };
    EcsEntity clip{},source{},other{},block{},popup{};
    Node parent{};parent.position_type=PositionType::Absolute;parent.left=px(60);parent.top=px(50);
    parent.width=px(30);parent.height=px(20);parent.overflow_x=Overflow::Clip;parent.overflow_y=Overflow::Clip;
    CHECK(ui_node_spawn(w,ids,parent,{},&clip)==ECS_OK&&make(10,0,40,20,clip,0,&source)&&make(0,0,30,20,{},1,&other)&&
          make(70,50,20,20,{},2,&block)&&make(0,0,70,30,{},3,&popup));
    const Interaction inter{};const Visibility hidden{false};const Popup modal{false,true,true,true};
    CHECK(ecs_add(w,source,ids.tooltip,&hint)==ECS_OK&&ecs_add(w,source,ids.interaction,&inter)==ECS_OK&&
          ecs_add(w,other,ids.tooltip,&hint)==ECS_OK&&ecs_add(w,block,ids.interaction,&inter)==ECS_OK&&
          ecs_add(w,block,ids.visibility,&hidden)==ECS_OK&&ecs_add(w,popup,ids.popup,&modal)==ECS_OK);
    UiRect viewport{0,0,100,80};
    auto layout=[&](){return ui_tree_layout(tree,w,ids,viewport)==TREE_OK;};
    UiTreeRoute route{};
    auto input=[&](UiPoint point,uint64_t time,bool down=false,bool press=false,bool release=false,uint32_t keys=0,float wheel=0,bool available=true){
        UiInput in{};in.mouse=point;in.time_ns=time;in.left_down=down;in.left_pressed=press;in.left_released=release;
        in.keys_pressed=keys;in.wheel_y=wheel;in.pointer_available=available;return ui_tree_interact(tree,in,&route)==TREE_OK;
    };
    const UiPoint inside{80,60},clipped{95,60};
    CHECK(layout()&&input(inside,1000)&&!ui_tree_tooltip(tree).generation&&layout()&&
          input(inside,1099)&&!ui_tree_tooltip(tree).generation&&input(inside,1100)&&ui_tree_tooltip(tree)==source);
    CHECK(ui_begin(ctx,viewport,{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK);
    UiDrawData data{};CHECK(ui_draw_data(ctx,&data)==UI_OK&&data.vertex_count>=30&&ui_tree_stats(tree).nodes==5);
    CHECK(data.vertices[0].position[0]==70&&data.vertices[0].position[1]==31);
    for(uint32_t i=0;i<data.vertex_count;++i)CHECK(data.vertices[i].position[0]>=0&&data.vertices[i].position[0]<=100&&
        data.vertices[i].position[1]>=0&&data.vertices[i].position[1]<=80);
    CHECK(input(clipped,1200)&&!ui_tree_tooltip(tree).generation&&!route.pointer_consumed);
    CHECK(input(inside,1300)&&input(inside,1400)&&ui_tree_tooltip(tree)==source);
    const Visibility shown{true};CHECK(ecs_set(w,block,ids.visibility,&shown)==ECS_OK&&layout()&&!ui_tree_tooltip(tree).generation&&
          input(inside,1500)&&input(inside,1600)&&!ui_tree_tooltip(tree).generation);
    CHECK(ecs_set(w,block,ids.visibility,&hidden)==ECS_OK&&layout());
    const Disabled disabled{};CHECK(ecs_add(w,source,ids.disabled,&disabled)==ECS_OK&&layout()&&
          input(inside,1700)&&input(inside,1800)&&!ui_tree_tooltip(tree).generation);
    hint.show_disabled=true;CHECK(ecs_set(w,source,ids.tooltip,&hint)==ECS_OK&&layout()&&input(inside,1900)&&input(inside,2000)&&
          ui_tree_tooltip(tree)==source&&route.pointer_consumed);
    CHECK(input(inside,2100,false,false,false,0,0,false)&&!ui_tree_tooltip(tree).generation&&
          input(inside,2200)&&!ui_tree_tooltip(tree).generation&&input(inside,2300)&&ui_tree_tooltip(tree)==source);
    CHECK(input(inside,2400,false,false,false,0,1)&&!ui_tree_tooltip(tree).generation&&
          input(inside,2500)&&input(inside,2600)&&ui_tree_tooltip(tree)==source);
    CHECK(ui_tree_popup_open(tree,popup)==TREE_OK&&layout()&&!ui_tree_tooltip(tree).generation&&
          input(inside,2700)&&input(inside,2800)&&!ui_tree_tooltip(tree).generation&&ui_tree_popup_close(tree,popup)==TREE_OK);
    EcsEntity modal_hint{};
    CHECK(make(10,5,40,20,popup,0,&modal_hint)&&ecs_add(w,modal_hint,ids.tooltip,&hint)==ECS_OK&&layout()&&
          ui_tree_popup_open(tree,popup)==TREE_OK&&layout()&&input({15,10},2810)&&input({15,10},2910)&&ui_tree_tooltip(tree)==modal_hint&&
          layout()&&ui_tree_tooltip(tree)==modal_hint&&input(inside,2920)&&!ui_tree_tooltip(tree).generation&&ui_tree_popup_close(tree,popup)==TREE_OK);
    CHECK(input(inside,3000)&&input(inside,3100)&&ui_tree_tooltip(tree)==source);
    viewport.width=98;CHECK(layout()&&!ui_tree_tooltip(tree).generation);
    CHECK(ecs_remove(w,source,ids.disabled)==ECS_OK&&layout()&&input(inside,3100)&&input(inside,3200)&&ui_tree_tooltip(tree)==source);
    CHECK(input(inside,3300,true,true)&&!ui_tree_tooltip(tree).generation&&input(inside,3400,true)&&
          !ui_tree_tooltip(tree).generation&&input(inside,3500,false,false,true)&&!ui_tree_tooltip(tree).generation);
    CHECK(input({5,5},3600)&&input({5,5},3700)&&ui_tree_tooltip(tree)==other&&!route.pointer_consumed);
    CHECK(input({5,5},3600)&&!ui_tree_tooltip(tree).generation);
    CHECK(input({5,5},3700)&&ui_tree_tooltip(tree)==other&&input({5,5},3800,false,false,false,UI_ESCAPE)&&
          !ui_tree_tooltip(tree).generation);
    Node list_node{};list_node.position_type=PositionType::Absolute;list_node.width=px(50);list_node.height=px(20);
    list_node.overflow_y=Overflow::Scroll;EcsEntity list{},row{};
    VirtualList model{4,20,0,1};const VirtualRow binding{};
    CHECK(ui_node_spawn(w,ids,list_node,{{},4},&list)==ECS_OK&&ecs_add(w,list,ids.virtual_list,&model)==ECS_OK&&
          ui_node_spawn(w,ids,Node{},{list,0},&row)==ECS_OK&&ecs_add(w,row,ids.virtual_row,&binding)==ECS_OK&&
          ecs_add(w,row,ids.tooltip,&hint)==ECS_OK&&layout());
    CHECK(input({5,5},3900)&&input({5,5},4000)&&ui_tree_tooltip(tree)==row);
    ++model.revision;CHECK(ecs_set(w,list,ids.virtual_list,&model)==ECS_OK&&layout()&&!ui_tree_tooltip(tree).generation&&
          input({5,5},4100)&&!ui_tree_tooltip(tree).generation&&input({5,5},4200)&&ui_tree_tooltip(tree)==row);
    hint.font.font=nullptr;CHECK(ecs_set(w,source,ids.tooltip,&hint)==ECS_OK&&ui_tree_layout(tree,w,ids,viewport)==TREE_INVALID&&
          !ui_tree_tooltip(tree).generation);
    ui_destroy(ctx);ui_tree_destroy(tree);ecs_destroy(w);return 0;
}
