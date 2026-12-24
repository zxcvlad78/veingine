#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
using namespace veingine::ui;
using namespace veingine::ecs;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
int main(){
    auto *w=ecs_create({20,ui_component_count(),12});auto *tree=ui_tree_create({20,4,0});
    auto *ctx=ui_create({4096,128,8,1,{}});UiComponents ids{};
    CHECK(w&&tree&&ctx&&ui_register_components(w,&ids)==ECS_OK);
    auto make=[&](float x,float y,float width,float height,EcsEntity parent,int32_t order,EcsEntity *out){
        Node n{};n.position_type=PositionType::Absolute;n.left=px(x);n.top=px(y);n.width=px(width);n.height=px(height);
        return ui_node_spawn(w,ids,n,{parent,order},out)==ECS_OK;
    };
    EcsEntity underneath{},combo{},popup{},a{},b{},c{};
    const Interaction inter{};const RadioButton option{};const Disabled off{};
    const UiColor panel{.1f,.1f,.1f,1},accent{.8f,.5f,.2f,1},grey{.4f,.4f,.4f,1};
    const ChoiceStyle skin{panel,grey,grey,panel,accent,grey,grey,accent,20,1};
    const UiGlyph glyphs[]{{63,4,8,0,8,5,{0,0,.1f,.1f}},{65,4,8,0,8,5,{0,0,.1f,.1f}},
        {66,4,8,0,8,5,{0,0,.1f,.1f}},{67,4,8,0,8,5,{0,0,.1f,.1f}}};
    const UiFont font{glyphs,4,10,8,1,63,10};
    const TextFont face{&font,10};
    const Text labels[]{{"A",1},{"B",1},{"C",1}};
    const TextColor ink{accent};
    CHECK(make(0,0,180,180,{},0,&underneath)&&make(10,20,120,28,{},1,&combo)&&make(0,28,120,90,combo,0,&popup));
    CHECK(make(0,0,120,30,popup,0,&a)&&make(0,30,120,30,popup,1,&b)&&make(0,60,120,30,popup,2,&c));
    const RadioGroup starting{a};const Popup modal{false,true,true,true};
    const ComboBox trigger{popup};
    CHECK(ecs_add(w,underneath,ids.interaction,&inter)==ECS_OK&&ecs_add(w,combo,ids.combo_box,&trigger)==ECS_OK&&
          ecs_set(w,combo,ids.text_font,&face)==ECS_OK&&ecs_add(w,combo,ids.text_color,&ink)==ECS_OK&&
          ecs_add(w,combo,ids.choice_style,&skin)==ECS_OK&&ecs_add(w,popup,ids.radio_group,&starting)==ECS_OK&&
          ecs_add(w,popup,ids.popup,&modal)==ECS_OK&&ecs_add(w,b,ids.disabled,&off)==ECS_OK);
    EcsEntity choices[]{a,b,c};
    for(uint32_t i=0;i<3;++i)CHECK(ecs_add(w,choices[i],ids.radio_button,&option)==ECS_OK&&ecs_add(w,choices[i],ids.choice_style,&skin)==ECS_OK&&
          ecs_add(w,choices[i],ids.text,&labels[i])==ECS_OK&&ecs_add(w,choices[i],ids.text_font,&face)==ECS_OK&&ecs_add(w,choices[i],ids.text_color,&ink)==ECS_OK);
    auto layout=[&](float height=180){return ui_tree_layout(tree,w,ids,{0,0,180,height});};
    auto changed=[&](){return static_cast<const ComboBox *>(ecs_get_const(w,combo,ids.combo_box))->changed;};
    auto selected=[&](){return static_cast<const RadioGroup *>(ecs_get_const(w,popup,ids.radio_group))->selected;};
    auto opened=[&](){return static_cast<const Popup *>(ecs_get_const(w,popup,ids.popup))->open;};
    auto clicked=[&](){return static_cast<const Interaction *>(ecs_get_const(w,underneath,ids.interaction))->clicked;};
    UiTreeRoute route{};auto input=[&](UiPoint p={},bool down=false,bool press=false,bool release=false,uint32_t keys=0){
        return ui_tree_interact(tree,{p,0,down,press,release,keys,nullptr,0},&route)==TREE_OK;
    };
    auto key=[&](uint32_t k){return input({},false,false,false,k);};
    auto draw=[&](){return ui_begin(ctx,{0,0,180,180},{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK;};
    CHECK(layout()==TREE_OK&&!opened()&&selected()==a&&draw());
    CHECK(input({20,30},true,true)&&input({20,30},false,false,true)&&opened()&&route.opened_popup==popup&&!changed()&&route.pointer_consumed);
    CHECK(ui_tree_interact(tree,{},&route)==TREE_STALE&&layout()==TREE_OK&&ui_tree_focused(tree)==a&&draw());
    CHECK(key(UI_DOWN)&&route.focused==c&&selected()==a&&!changed()); // skip disabled, no commit
    CHECK(key(UI_ESCAPE)&&route.closed_popup==popup&&!opened()&&selected()==a&&!changed()&&route.focused==combo);
    CHECK(key(UI_SPACE)&&route.opened_popup==popup&&layout()==TREE_OK&&ui_tree_focused(tree)==a);
    CHECK(key(UI_UP)&&route.focused==c&&key(UI_ENTER)&&route.closed_popup==popup&&!opened()&&selected()==c&&changed()&&route.focused==combo);
    CHECK(input()&&!changed()&&draw());
    CHECK(key(UI_ENTER)&&layout()==TREE_OK&&ui_tree_focused(tree)==c);
    CHECK(input({25,60},true,true)&&input({25,60},false,false,true)&&selected()==a&&changed()&&!opened()&&route.closed_popup==popup);
    CHECK(key(UI_ENTER)&&layout()==TREE_OK&&input({25,90},true,true)&&input({25,90},false,false,true)&&opened()&&selected()==a&&!changed()); // disabled row
    CHECK(input({170,160},true,true)&&route.closed_popup==popup&&route.pointer_consumed&&!opened()&&
          input({170,160},false,false,true)&&route.pointer_consumed&&!clicked()&&selected()==a);
    CHECK(key(UI_ENTER)&&layout()==TREE_OK&&layout(48)==TREE_OK&&!opened()&&selected()==a&&ui_tree_focused(tree)==combo); // no visible popup option on resize
    CHECK(layout()==TREE_OK&&key(UI_ENTER)&&layout()==TREE_OK);
    CHECK(ecs_add(w,combo,ids.disabled,&off)==ECS_OK&&layout()==TREE_OK&&!opened()&&ui_tree_focus(tree,combo)==TREE_INVALID);
    CHECK(input({20,30},true,true)&&route.pointer_consumed&&input({20,30},false,false,true)&&!clicked()&&!changed()&&!opened());
    CHECK(ecs_remove(w,combo,ids.disabled)==ECS_OK&&ecs_add(w,a,ids.disabled,&off)==ECS_OK&&ecs_add(w,c,ids.disabled,&off)==ECS_OK&&
          layout()==TREE_OK&&ui_tree_focus(tree,combo)==TREE_INVALID); // no enabled options
    CHECK(ecs_remove(w,a,ids.disabled)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,combo)==TREE_OK);
    const Visibility hidden{false};CHECK(ecs_add(w,popup,ids.visibility,&hidden)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,combo)==TREE_INVALID);
    CHECK(ecs_remove(w,popup,ids.visibility)==ECS_OK&&layout()==TREE_OK&&ui_tree_focus(tree,combo)==TREE_OK);
    const ComboBox invalid{underneath};CHECK(ecs_set(w,combo,ids.combo_box,&invalid)==ECS_OK&&layout()==TREE_INVALID);
    CHECK(ecs_set(w,combo,ids.combo_box,&trigger)==ECS_OK&&layout()==TREE_OK);
    CHECK(ecs_remove(w,a,ids.text)==ECS_OK&&layout()==TREE_INVALID);
    ui_destroy(ctx);ui_tree_destroy(tree);ecs_destroy(w);return 0;
}
