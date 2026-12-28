#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>
namespace u=veingine::ui;
namespace e=veingine::ecs;
namespace {
void check(bool valid,const char *label){if(!valid){fprintf(stderr,"wrapped text: %s\n",label);exit(1);}}
struct Fixture {e::EcsWorld *world;u::UiTree *tree;u::UiContext *ctx;u::UiComponents ids;};
Fixture create(){
    const u::UiColor panel{.1f,.1f,.1f,1},light{1,1,1,1};
    const u::UiStyle style{panel,panel,panel,panel,light,light,light,2,1,3};
    Fixture f{e::ecs_create({8,u::ui_component_count(),12}),u::ui_tree_create({8,4,0}),u::ui_create({4096,128,8,1,style}),{}};
    check(f.world&&f.tree&&f.ctx&&u::ui_register_components(f.world,&f.ids)==e::ECS_OK,"create");return f;
}
void destroy(Fixture &f){u::ui_destroy(f.ctx);u::ui_tree_destroy(f.tree);e::ecs_destroy(f.world);}
const u::UiGlyph glyphs[]{{' ',0,0,0,0,5,{0,0,0,0}},{'a',5,8,0,8,5,{0,0,1,1}},{0x410,5,8,0,8,5,{0,0,1,1}}};
const u::UiFont font{glyphs,3,10,8,2,'a',10};
template<class T> void add(Fixture &f,e::EcsEntity id,e::EcsComponent comp,const T &value){
    check(e::ecs_add(f.world,id,comp,&value)==e::ECS_OK,"add");
}
template<class T> void set(Fixture &f,e::EcsEntity id,e::EcsComponent comp,const T &value){
    check(e::ecs_set(f.world,id,comp,&value)==e::ECS_OK,"set");
}
u::Node node(float x,float y,float width,float height){
    u::Node n{};n.position_type=u::PositionType::Absolute;n.left=u::px(x);n.top=u::px(y);n.width=u::px(width);n.height=u::px(height);return n;
}
e::EcsEntity spawn(Fixture &f,u::Node n){
    e::EcsEntity id{};check(u::ui_node_spawn(f.world,f.ids,n,{},&id)==e::ECS_OK,"spawn");return id;
}
void layout(Fixture &f,u::UiRect viewport){check(u::ui_tree_layout(f.tree,f.world,f.ids,viewport)==u::TREE_OK,"layout");}
u::UiDrawData draw(Fixture &f,u::UiRect viewport){
    check(u::ui_begin(f.ctx,viewport,{})==u::UI_OK&&u::ui_tree_draw(f.tree,f.ctx)==u::TREE_OK&&u::ui_end(f.ctx)==u::UI_OK,"draw");
    u::UiDrawData out{};check(u::ui_draw_data(f.ctx,&out)==u::UI_OK,"data");return out;
}
struct Geometry{uint32_t count{};u::UiPoint first[32]{};};
Geometry text_geometry(const u::UiDrawData &data){
    Geometry out{};
    for(uint32_t c=0;c<data.command_count;++c){
        const auto cmd=data.commands[c];if(cmd.texture!=font.texture)continue;
        check(cmd.count%6==0,"quad stream");
        for(uint32_t i=0;i<cmd.count;i+=6){
            check(out.count<32,"test geometry limit");
            const auto &v=data.vertices[cmd.first+i];out.first[out.count++]={v.position[0],v.position[1]};
        }
    }
    return out;
}
void tooltip(){
    auto f=create();const auto source=spawn(f,node(5,5,10,10));
    const char text[]="aaaa aaaa aaaa aaaa";add(f,source,f.ids.tooltip,u::Tooltip{{text,sizeof(text)-1},{&font,10},0,false});
    const auto bytes=u::ui_stats(f.ctx).allocated_bytes;
    auto run=[&](u::UiRect viewport){
        layout(f,viewport);u::UiInput in{};in.mouse={10,10};in.time_ns=1;u::UiTreeRoute route{};
        check(u::ui_tree_interact(f.tree,in,&route)==u::TREE_OK&&u::ui_tree_tooltip(f.tree)==source&&!route.pointer_consumed,"passive tooltip route");
        return text_geometry(draw(f,viewport));
    };
    const auto full=run({0,0,60,80});
    check(full.count==16&&full.first[0].y==21&&full.first[7].y==21&&full.first[8].y==31&&full.first[15].y==31,"full 16 glyphs over two lines");
    const auto capped=run({0,0,60,25});
    check(capped.count==8&&capped.first[0].y==capped.first[7].y,"only full readable line within height");
    check(run({0,0,60,14}).count==0,"no incomplete tooltip line in tiny viewport");
    set(f,source,f.ids.tooltip,u::Tooltip{{text,sizeof(text)-1},{&font,10},0,false,40});
    const auto bounded=run({0,0,60,80});
    check(bounded.count==16&&bounded.first[4].y==31&&bounded.first[8].y==41&&bounded.first[12].y==51,
          "authored outer width smaller than viewport wraps into four lines");
    check(u::ui_stats(f.ctx).allocated_bytes==bytes,"no draw allocation");
    set(f,source,f.ids.tooltip,u::Tooltip{{text,sizeof(text)-1},{&font,10},0,false,-1});
    check(u::ui_tree_layout(f.tree,f.world,f.ids,{0,0,60,80})==u::TREE_INVALID,"negative authored limit rejected");
    auto invalid=font;invalid.line_height=FLT_MAX;invalid.nominal_size=1;
    set(f,source,f.ids.tooltip,u::Tooltip{{text,sizeof(text)-1},{&invalid,2},0,false});
    check(u::ui_tree_layout(f.tree,f.world,f.ids,{0,0,60,80})==u::TREE_INVALID,"scaled finite inputs overflow line rejected");
    invalid.line_height=FLT_MIN;set(f,source,f.ids.tooltip,u::Tooltip{{text,sizeof(text)-1},{&invalid,FLT_MIN},0,false});
    check(u::ui_tree_layout(f.tree,f.world,f.ids,{0,0,60,80})==u::TREE_INVALID,"underflow to zero scaled line rejected");
    destroy(f);
}
void retained(){
    auto f=create();
    const u::UiRect viewport{0,0,100,100};const auto id=spawn(f,node(10,10,25,40));
    const char text[]="aaaa aaaa aaaa";add(f,id,f.ids.text,u::Text{text,sizeof(text)-1});
    add(f,id,f.ids.text_font,u::TextFont{&font,10});
    u::TextLayout style{u::TextAlign::Center,true,false,true};add(f,id,f.ids.text_layout,style);
    layout(f,viewport);auto g=text_geometry(draw(f,viewport));
    check(g.count==12&&g.first[0].x==12.5f&&g.first[0].y==15&&g.first[4].y==25&&g.first[8].y==35,"center per-line and vertically align visible lines");
    style.align=u::TextAlign::Left;style.vertical_center=false;set(f,id,f.ids.text_layout,style);
    set(f,id,f.ids.node,node(10,10,25,20));layout(f,viewport);g=text_geometry(draw(f,viewport));
    check(g.count==8&&g.first[0].x==10&&g.first[0].y==10&&g.first[4].y==20,"height bound no partial third line");
    const char newline[]="aa\r\naa\n";set(f,id,f.ids.text,u::Text{newline,sizeof(newline)-1});
    style.vertical_center=true;set(f,id,f.ids.text_layout,style);set(f,id,f.ids.node,node(10,10,25,40));layout(f,viewport);g=text_geometry(draw(f,viewport));
    check(g.count==4&&g.first[0].y==15&&g.first[2].y==25,"CRLF and final blank line retained");
    const char bad[]="\xD0\x90\xFF";
    set(f,id,f.ids.text,u::Text{bad,sizeof(bad)-1});style.vertical_center=false;set(f,id,f.ids.text_layout,style);
    layout(f,viewport);g=text_geometry(draw(f,viewport));check(g.count==2&&g.first[0].x==10&&g.first[1].x==15,"Cyrillic and malformed fallback");
    const u::UiKerningPair kern{'a','a',-1};auto kerned=font;kerned.kerning=&kern;kerned.kerning_count=1;
    const char word[]="aaaa";set(f,id,f.ids.text,u::Text{word,sizeof(word)-1});set(f,id,f.ids.text_font,u::TextFont{&kerned,10});
    set(f,id,f.ids.node,node(10,10,16,30));layout(f,viewport);g=text_geometry(draw(f,viewport));
    check(g.count==4&&g.first[0].x==10&&g.first[1].x==14&&g.first[2].x==18&&g.first[3].x==10&&g.first[3].y==20,"kerning width and wrap reset on next line");
    set(f,id,f.ids.text_font,u::TextFont{&font,10});
    style.align=u::TextAlign::Right;set(f,id,f.ids.text_layout,style);
    set(f,id,f.ids.node,node(10,10,16,30));layout(f,viewport);g=text_geometry(draw(f,viewport));
    check(g.count==4&&g.first[0].x==11&&g.first[3].x==21&&g.first[3].y==20,"right alignment per individual line");
    set(f,id,f.ids.node,node(10,10,3,20));layout(f,viewport);const auto clipped=draw(f,viewport);g=text_geometry(clipped);
    check(g.count==2&&g.first[0].x==10&&g.first[0].y==10&&g.first[1].y==20,"overwide word consumes one scalar per line");
    check(clipped.command_count==1&&clipped.commands[0].clip.width==3&&clipped.commands[0].clip.height==20,"actual scissor clips overwide glyph");
    set(f,id,f.ids.node,node(10,10,0,50));layout(f,viewport);check(!text_geometry(draw(f,viewport)).count,"zero width no glyph");
    set(f,id,f.ids.node,node(10,10,100,9));layout(f,viewport);check(!text_geometry(draw(f,viewport)).count,"only complete lines in tiny label");
    style.ellipsize=true;set(f,id,f.ids.text_layout,style);
    check(u::ui_tree_layout(f.tree,f.world,f.ids,viewport)==u::TREE_INVALID,"conflicting wrap and ellipsize rejected");
    destroy(f);
}
}
int main(){tooltip();retained();puts("Bounded wrapped tooltip, actual glyph stream, alignment and kerning PASS");}
