#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdio.h>
using namespace veingine::ui;
using namespace veingine::ecs;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
int main(){
    auto *w=ecs_create({16,ui_component_count(),12});auto *tree=ui_tree_create({16,4,0});
    auto *ctx=ui_create({4096,128,8,1,{}});UiComponents ids{};
    CHECK(w&&tree&&ctx&&ui_register_components(w,&ids)==ECS_OK);
    auto make=[&](float x,float y,float width,float height,EcsEntity parent,int32_t order,EcsEntity *out){
        Node n{};n.position_type=PositionType::Absolute;n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);
        return ui_node_spawn(w,ids,n,{parent,order},out)==ECS_OK;
    };
    EcsEntity underneath{},check{},group{},a{},b{},c{};
    const Interaction inter{};const Checkbox initial{};const RadioButton option{};const Disabled off{};
    const UiColor panel{.1f,.1f,.1f,1},accent{.8f,.5f,.2f,1},grey{.4f,.4f,.4f,1};
    const ChoiceStyle skin{panel,grey,grey,panel,accent,grey,grey,accent,24,1};
    CHECK(make(0,0,50,40,{},0,&underneath)&&make(0,0,50,40,{},1,&check)&&make(0,50,150,40,{},2,&group));
    CHECK(make(0,0,40,40,group,0,&a)&&make(50,0,40,40,group,1,&b)&&make(100,0,40,40,group,2,&c));
    const RadioGroup starting{a};
    CHECK(ecs_add(w,underneath,ids.interaction,&inter)==ECS_OK&&ecs_add(w,check,ids.checkbox,&initial)==ECS_OK&&
          ecs_has(w,check,ids.focus)&&ecs_has(w,check,ids.interaction)&&ecs_add(w,check,ids.choice_style,&skin)==ECS_OK&&
          ecs_add(w,group,ids.radio_group,&starting)==ECS_OK&&ecs_add(w,a,ids.radio_button,&option)==ECS_OK&&
          ecs_add(w,b,ids.radio_button,&option)==ECS_OK&&ecs_add(w,c,ids.radio_button,&option)==ECS_OK&&
          ecs_add(w,b,ids.disabled,&off)==ECS_OK&&ecs_add(w,a,ids.choice_style,&skin)==ECS_OK&&ecs_add(w,c,ids.choice_style,&skin)==ECS_OK);
    auto layout=[&](){return ui_tree_layout(tree,w,ids,{0,0,180,120});};
    auto checkbox=[&](){return *static_cast<const Checkbox *>(ecs_get_const(w,check,ids.checkbox));};
    auto selection=[&](){return *static_cast<const RadioGroup *>(ecs_get_const(w,group,ids.radio_group));};
    auto radio=[&](EcsEntity e){return *static_cast<const RadioButton *>(ecs_get_const(w,e,ids.radio_button));};
    auto clicked=[&](EcsEntity e){return static_cast<const Interaction *>(ecs_get_const(w,e,ids.interaction))->clicked;};
    UiTreeRoute route{};auto input=[&](UiPoint p={},bool down=false,bool press=false,bool release=false,uint32_t keys=0){
        return ui_tree_interact(tree,{p,0,down,press,release,keys,nullptr,0},&route)==TREE_OK;
    };
    CHECK(layout()==TREE_OK);
    CHECK(input({20,20},true,true)&&!checkbox().checked&&!checkbox().changed);
    CHECK(input({20,20},false,false,true,UI_SPACE)&&checkbox().checked&&checkbox().changed&&route.focused==check&&!clicked(underneath));
    CHECK(input()&&!checkbox().changed&&input({},false,false,false,UI_SPACE)&&!checkbox().checked&&checkbox().changed&&!route.keyboard_target.generation);
    CHECK(input({},false,false,false,UI_ENTER)&&checkbox().checked&&checkbox().changed);
    CHECK(input({20,20},true,true)&&input({-1,-1})&&input({20,20},false,false,true)&&checkbox().checked&&!checkbox().changed);
    CHECK(ecs_add(w,check,ids.disabled,&off)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,check)==TREE_INVALID);
    CHECK(input({20,20},true,true)&&route.pointer_consumed&&input({20,20},false,false,true)&&!checkbox().changed&&!clicked(underneath)&&route.pointer_consumed);
    CHECK(input({},false,false,false,UI_TAB)&&route.focused==a);
    CHECK(input({},false,false,false,UI_RIGHT)&&selection().selected==c&&selection().changed&&radio(c).changed&&!radio(a).changed&&route.focused==c);
    CHECK(input({},false,false,false,UI_DOWN)&&selection().selected==a&&radio(a).changed&&route.focused==a);
    CHECK(input({},false,false,false,UI_SPACE)&&!selection().changed&&!radio(a).changed);
    CHECK(input({115,65},true,true)&&input({115,65},false,false,true)&&selection().selected==c&&selection().changed&&radio(c).changed);
    CHECK(input({65,65},true,true)&&route.pointer_consumed&&input({65,65},false,false,true)&&!selection().changed&&selection().selected==c);
    CHECK(ui_begin(ctx,{0,0,180,120},{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK);
    UiDrawData draw{};CHECK(ui_draw_data(ctx,&draw)==UI_OK&&draw.vertex_count>24);
    const RadioGroup bad{underneath};CHECK(ecs_set(w,group,ids.radio_group,&bad)==ECS_OK&&layout()==TREE_INVALID);
    CHECK(ecs_set(w,group,ids.radio_group,&starting)==ECS_OK&&layout()==TREE_OK);
    auto malformed=skin;malformed.indicator_size=NAN;CHECK(ecs_set(w,a,ids.choice_style,&malformed)==ECS_OK&&layout()==TREE_INVALID);
    CHECK(ecs_set(w,a,ids.choice_style,&skin)==ECS_OK&&layout()==TREE_OK);
    CHECK(ecs_add(w,check,ids.radio_button,&option)==ECS_OK&&layout()==TREE_INVALID);
    CHECK(ecs_remove(w,check,ids.radio_button)==ECS_OK&&layout()==TREE_OK);
    CHECK(ecs_despawn(w,a)==ECS_OK&&layout()==TREE_INVALID);
    const RadioGroup none{};CHECK(ecs_set(w,group,ids.radio_group,&none)==ECS_OK&&layout()==TREE_OK);
    CHECK(ui_tree_focus(tree,c)==TREE_OK&&input({},false,false,false,UI_ENTER)&&selection().selected==c);
    ui_destroy(ctx);ui_tree_destroy(tree);ecs_destroy(w);return 0;
}
