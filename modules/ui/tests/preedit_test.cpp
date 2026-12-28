#include "veingine/ui/context.hpp"
#include "veingine/ui/widgets.hpp"
#include "veingine/ui/interaction.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/component.hpp"
#include "../src/text_preedit.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace {
using namespace veingine::ui;
using namespace veingine::ecs;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"preedit:%d %s\n",__LINE__,#x);exit(1);}}while(0)
constexpr char value[]="A\xd0\x96\xe4\xb8\xad\xf0\x9f\x98\x80";
constexpr size_t n=sizeof(value)-1;
const UiGlyph glyphs[]{{63,5,8,0,7,6,{0,0,.1f,.1f}}};
const UiFont font{glyphs,1,12,9,1,63};
const UiRect viewport{0,0,120,100},box{0,0,80,30};
const UiColor white{1,1,1,1},black{0,0,0,1},blue{0,0,1,1};
const UiStyle style{black,black,black,black,white,white,blue,2,1,2};
UiInput editing(const char*text=value,size_t bytes=n,int32_t start=1,int32_t len=2){
    UiInput in{};in.preedit={text,bytes,start,len,true};return in;
}
UiInput key(uint32_t keys){UiInput in{};in.keys_pressed=keys;return in;}
UiInput commit(const char *text){UiInput in{};in.text=text;in.text_bytes=strlen(text);return in;}
void offsets(){
    using namespace veingine::ui::detail;
    char bytes[16]{};Preedit p{bytes,sizeof(bytes)};
    const size_t wanted[]{0,1,3,6,10};
    for(int start=0;start<=4;++start)for(int len=0;len<=4-start;++len){
        CHECK(preedit_update(p,{value,n,start,len,true})==PreeditResult::updated);
        CHECK(p.length==n&&p.caret==wanted[start]&&p.selection_end==wanted[start+len]&&!memcmp(bytes,value,n));
    }
    const UiPreeditEvent invalid[]{
        {value,n,5,0,true},{value,n,1,4,true},{value,n,-1,1,true},
        {value,n,-2,0,true},{value,n,0,-2,true},{value,n,INT32_MAX,INT32_MAX,true},
        {nullptr,1,0,0,true},{"\xf0\x80\x80\x80",4,0,0,true},
        {"\xed\xa0\x80",3,0,0,true},{"\xe4\xb8",2,0,0,true},
        {"A\0B",3,0,0,true},{"\n",1,0,0,true},{"\x7f",1,0,0,true},
        {"12345678901234567",17,0,0,true}
    };
    for(const auto &event:invalid){
        CHECK(preedit_update(p,{value,n,2,1,true})==PreeditResult::updated);
        CHECK(preedit_update(p,event)==PreeditResult::rejected&&!p.length&&!p.caret&&!p.selection_end);
    }
    CHECK(preedit_update(p,{value,n,-1,-1,true})==PreeditResult::updated&&p.caret==n&&p.selection_end==n);
    CHECK(preedit_update(p,{})==PreeditResult::unchanged&&p.length==n);
    CHECK(preedit_update(p,{nullptr,0,-1,-1,true})==PreeditResult::cleared&&!p.length);
    CHECK(preedit_update(p,{"\xef\xbf\xbd",3,1,0,true})==PreeditResult::updated&&p.caret==3);
    CHECK(preedit_update(p,{"1234567890123456",16,16,0,true})==PreeditResult::updated&&p.length==16&&p.caret==16);
}
uint64_t output(UiContext *ctx){
    UiDrawData d{};CHECK(ui_draw_data(ctx,&d)==UI_OK&&d.vertex_count);
    uint64_t hash=UINT64_C(14695981039346656037);
    const auto *b=reinterpret_cast<const unsigned char*>(d.vertices);
    for(size_t i=0;i<size_t(d.vertex_count)*sizeof(UiVertex);++i){hash^=b[i];hash*=UINT64_C(1099511628211);}
    return hash;
}
void immediate(){
    UiConfig cfg{4096,128,8,1,style};cfg.max_preedit_bytes=16;
    auto *ctx=ui_create(cfg);auto *history=ui_text_history_create(8,128);
    CHECK(ctx&&history);char text[32]="A\xd0\x96" "B";const auto id=ui_id("edit");
    CHECK(ui_text_focus(ctx,id)==UI_OK);
    auto run=[&](UiInput input){
        CHECK(ui_begin(ctx,viewport,input)==UI_OK);
        const auto result=ui_text_input(ctx,id,box,font,text,sizeof(text),history);
        CHECK(ui_end(ctx)==UI_OK);return result;
    };
    run(key(UI_HOME));run(key(UI_RIGHT));run(key(UI_SHIFT|UI_RIGHT));
    size_t first{},last{};CHECK(ui_text_selection(ctx,id,&first,&last)&&first==1&&last==3);
    const auto baseline=output(ctx),bytes=ui_stats(ctx).allocated_bytes;
    UiTextInputArea before{},after{};CHECK(ui_text_input_area(ctx,&before)&&before.cursor==12);
    auto r=run(editing());CHECK(!r.changed&&!r.submitted&&ui_preedit_active(ctx)&&!strcmp(text,"A\xd0\x96" "B"));
    const auto composing=output(ctx);CHECK(composing!=baseline);
    CHECK(ui_text_input_area(ctx,&after)&&after.cursor==12&&after.rect.width==before.rect.width);
    r=run({});CHECK(!r.changed&&ui_preedit_active(ctx)&&output(ctx)==composing);
    r=run(key(UI_ENTER|UI_DELETE|UI_UNDO));CHECK(!r.changed&&!r.submitted&&ui_preedit_active(ctx)&&output(ctx)==composing);
    CHECK(ui_text_history_stats(history).undo==0);
    r=run(key(UI_ESCAPE));CHECK(!r.changed&&!r.submitted&&!ui_preedit_active(ctx)&&ui_focused(ctx)==id&&output(ctx)==baseline);
    auto mixed=editing();mixed.text="bad";mixed.text_bytes=3;mixed.keys_pressed=UI_ENTER;
    r=run(mixed);CHECK(!r.changed&&!r.submitted&&ui_preedit_active(ctx)&&!strcmp(text,"A\xd0\x96" "B"));
    UiInput canceled=commit("bad");canceled.cancel_preedit=true;canceled.keys_pressed=UI_ENTER;
    r=run(canceled);CHECK(!r.changed&&!r.submitted&&!ui_preedit_active(ctx)&&!strcmp(text,"A\xd0\x96" "B"));
    run(editing());r=run(commit("\xe4\xb8\xad"));
    CHECK(r.changed&&!r.submitted&&!ui_preedit_active(ctx)&&!strcmp(text,"A\xe4\xb8\xad" "B")&&ui_text_history_stats(history).undo==1);
    CHECK(run(key(UI_UNDO)).history==UiHistoryResult::Undone&&!strcmp(text,"A\xd0\x96" "B"));
    run(editing());CHECK(ui_text_focus(ctx,ui_id("another"))==UI_OK&&!ui_preedit_active(ctx));
    CHECK(ui_text_focus(ctx,id)==UI_OK);run(editing());run(editing("12345678901234567",17));
    CHECK(!ui_preedit_active(ctx)&&!strcmp(text,"A\xd0\x96" "B")&&ui_stats(ctx).allocated_bytes==bytes);
    ui_text_history_destroy(history);ui_destroy(ctx);
}
void retained(){
    UiConfig cfg{4096,128,8,1,style};auto *ctx=ui_create(cfg);
    auto *tree=ui_tree_create({8,4,0,16});auto *w=ecs_create({8,ui_component_count(),12});
    UiComponents ids{};CHECK(ctx&&tree&&w&&ui_register_components(w,&ids)==ECS_OK);
    auto *history=ui_text_history_create(8,128);CHECK(history);
    char text[32]="A\xd0\x96" "B",other[32]="other";
    auto create=[&](float x,char *storage,UiTextHistory *h){
        Node node{};node.position_type=PositionType::Absolute;node.left=px(x);node.top=px(0);node.width=px(50);node.height=px(30);
        EcsEntity e{};CHECK(ui_node_spawn(w,ids,node,{},&e)==ECS_OK);
        TextField field{storage,32,{},false,false,h};
        TextFont tf{&font};FocusTarget focus{true};Interaction interaction{};
        // Required registration provides Node/Interaction/FocusTarget/TextFont;
        // set their explicit values and the actual field in native ECS.
        CHECK(ecs_add(w,e,ids.text_field,&field)==ECS_OK);
        CHECK(ecs_set(w,e,ids.text_font,&tf)==ECS_OK&&ecs_set(w,e,ids.focus,&focus)==ECS_OK&&ecs_set(w,e,ids.interaction,&interaction)==ECS_OK);
        return e;
    };
    const auto a=create(0,text,history),b=create(60,other,nullptr);
    auto layout=[&](){CHECK(ui_tree_layout(tree,w,ids,viewport)==TREE_OK);};layout();
    CHECK(ui_tree_focus(tree,a)==TREE_OK);
    auto run=[&](UiInput in){
        UiTreeRoute route{};CHECK(ui_tree_interact(tree,in,&route)==TREE_OK);
        if(route.layout_required)layout();
        CHECK(ui_begin(ctx,viewport,{})==UI_OK&&ui_tree_draw(tree,ctx)==TREE_OK&&ui_end(ctx)==UI_OK);
        return route;
    };
    run(key(UI_HOME));run(key(UI_RIGHT));run(key(UI_SHIFT|UI_RIGHT));
    const auto baseline=output(ctx),bytes=ui_tree_stats(tree).allocated_bytes;
    UiTextInputArea before{},after{};CHECK(ui_tree_text_input_area(tree,&before)&&before.cursor==12);
    CHECK(run(editing()).keyboard_consumed&&ui_tree_preedit_active(tree)&&output(ctx)!=baseline);
    const auto composed=output(ctx);run({});CHECK(output(ctx)==composed);
    CHECK(ui_tree_text_input_area(tree,&after)&&after.cursor==12&&after.rect.width==before.rect.width);
    auto route=run(key(UI_ENTER|UI_TAB|UI_DELETE));CHECK(route.keyboard_consumed&&route.focused==a&&ui_tree_preedit_active(tree)&&!strcmp(text,"A\xd0\x96" "B"));
    const auto *field=static_cast<const TextField*>(ecs_get_const(w,a,ids.text_field));CHECK(field&&!field->changed&&!field->submitted);
    UiInput press{};press.mouse={65,10};press.left_pressed=press.left_down=true;
    press.keys_pressed=UI_ENTER;press.text="bad";press.text_bytes=3;
    UiInput release{};release.mouse=press.mouse;release.left_released=true;
    CHECK(run(press).pointer_consumed&&!ui_tree_preedit_active(tree)&&ui_tree_focused(tree)==a&&!strcmp(text,"A\xd0\x96" "B"));
    press.keys_pressed=0;press.text=nullptr;press.text_bytes=0;
    CHECK(run(release).pointer_consumed&&ui_tree_focused(tree)==a&&!strcmp(other,"other"));
    CHECK(run(press).focused==b&&run(release).focused==b);
    CHECK(ui_tree_focus(tree,b)==TREE_OK&&!ui_tree_preedit_active(tree));
    CHECK(ui_tree_focus(tree,a)==TREE_OK);run(editing());run(commit("\xe4\xb8\xad"));
    CHECK(!ui_tree_preedit_active(tree)&&!strcmp(text,"A\xe4\xb8\xad" "B")&&ui_text_history_stats(history).undo==1);
    run(key(UI_UNDO));CHECK(!strcmp(text,"A\xd0\x96" "B"));
    run(editing());run(key(UI_ESCAPE));CHECK(!ui_tree_preedit_active(tree)&&ui_tree_focused(tree)==a);
    CHECK(ui_tree_stats(tree).allocated_bytes==bytes&&!strcmp(other,"other"));
    ui_text_history_destroy(history);ui_tree_destroy(tree);ui_destroy(ctx);ecs_destroy(w);
}
}
int main(){offsets();immediate();retained();puts("Preedit UTF-8 limits, focus, commit/history, and native composition geometry passed");}
