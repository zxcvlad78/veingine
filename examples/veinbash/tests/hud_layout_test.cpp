#include "client/ui/hud.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/draw.hpp"
#include "simulation/economy/inventory.hpp"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
namespace v=veingine::examples::veinbash;
namespace ui=veingine::ui;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"HUD layout: %s\n",label);exit(1);}}
static bool within(ui::UiRect inner,ui::UiRect outer){
    return inner.width>0&&inner.height>0&&inner.x>=outer.x-.001f&&inner.y>=outer.y-.001f&&
           inner.x+inner.width<=outer.x+outer.width+.001f&&inner.y+inner.height<=outer.y+outer.height+.001f;
}
int main(){
    check(v::hud_world_marker_visible(640,320,1280,800,46,208,48.f)&&
          v::hud_world_marker_visible(640,0,1280,800,46,208,48.f)&&
          !v::hud_world_marker_visible(640,740,1280,800,46,208,48.f),
          "selected actor ring visible when header 46 is smaller than cull margin 48");
    char tooltip[64]{},long_name[512];memset(long_name,'a',sizeof(long_name)-1);long_name[sizeof(long_name)-1]=0;
    check(v::hud_headquarters_stock_text(tooltip,sizeof(tooltip),"Timber","18446744073709551615")&&
          !strcmp(tooltip,"HQ stock: 18446744073709551615 | Timber"),"max stock shown in full");
    check(v::hud_headquarters_stock_text(tooltip,sizeof(tooltip),long_name,"18446744073709551615")&&
          strstr(tooltip,"HQ stock: 18446744073709551615 | ")&&strstr(tooltip,"...")&&strlen(tooltip)==sizeof(tooltip)-1,"long authored key never hides quantity");
    char utf8[sizeof("HQ stock: - | ")+4]{};
    check(v::hud_headquarters_stock_text(utf8,sizeof(utf8),"жжж","-")&&!strcmp(utf8,"HQ stock: - | ..."),"UTF8 clipped without partial scalar");
    char detail[128]{};
    v::hud_actor_motion_text(detail,sizeof(detail),2.5f);
    check(!strcmp(detail,"2.5 m/s"),"movement detail only actual speed");
    v::hud_actor_phase_text(detail,sizeof(detail),"Attacking","Target");
    check(!strcmp(detail,"Attacking: Target"),"combat phase and real subject");
    v::hud_actor_phase_text(detail,sizeof(detail),"Moving",nullptr);
    check(!strcmp(detail,"Moving"),"no duplicated inventory mass in phase");
    v::ClientConfig cfg{};cfg.hud_height=208;cfg.header_height=46;cfg.map_side=180;cfg.group_count=10;
    cfg.action_count=v::HUD_ACTION_COUNT;for(uint32_t i=0;i<v::HUD_ACTION_COUNT;++i){cfg.action_order[i]=v::HudAction(i);cfg.actions[i].present=true;}
    const float widths[]{960.f,1280.f,1920.f,3840.f},heights[]{540.f,640.f,800.f,1080.f,2160.f};
    for(float width:widths)for(float height:heights){
        auto l=v::hud_layout(width,height,cfg);
        const v::HudActionMask all=(v::HudActionMask(1)<<v::HUD_ACTION_COUNT)-1;
        v::hud_commands(&l,cfg,all,true);
        check(within(l.top,{0,0,width,height})&&within(l.map,l.map_frame)&&within(l.details,l.details_frame)&&
              within(l.portrait,l.details_frame)&&within(l.status,l.details_frame)&&within(l.inventory,l.inventory_frame),"valid panels and contents");
        check(l.map_frame.x+l.map_frame.width<=l.details_frame.x+.001f&&
              l.details_frame.x+l.details_frame.width<=l.inventory_frame.x+.001f&&
              l.inventory_frame.x+l.inventory_frame.width<=l.commands_frame.x+.001f,"nonoverlapping independent panels");
        const auto global=l.global_build;
        check(within(global,l.top)&&global.x+global.width<=fminf(240,width*.25f)&&
              v::hud_hit(l,global.x+global.width*.5f,global.y+global.height*.5f)==v::HUD_BUILD&&
              l.command_cells[v::HUD_BUILD].width==0,"global Build separate from resource bar and entity commands");
        for(unsigned i=0;i<v::HUD_ACTION_COUNT;++i){
            if(i==v::HUD_BUILD)continue;
            const auto r=l.command_cells[i];
            check(within(r,l.commands_frame)&&v::hud_hit(l,r.x+r.width*.5f,r.y+r.height*.5f)==v::HudAction(i),"visible button hit matches action");
            for(unsigned j=0;j<i;++j){
                if(j==v::HUD_BUILD)continue;
                const auto p=l.command_cells[j];
                check(r.x+r.width<=p.x||p.x+p.width<=r.x||r.y+r.height<=p.y||p.y+p.height<=r.y,"command grid does not overlap");
            }
        }
        const auto first=l.command_cells[v::HUD_MOVE];
        const auto second=l.command_cells[v::HUD_STOP];
        const auto third=l.command_cells[v::HUD_RECIPE];
        const v::HudActionMask worker=v::hud_action_bit(v::HUD_MOVE)|v::hud_action_bit(v::HUD_GATHER)|v::hud_action_bit(v::HUD_STOP);
        v::hud_commands(&l,cfg,worker,false);
        check(l.command_cells[v::HUD_RECIPE].width==0&&l.command_cells[v::HUD_ATTACK].width==0&&l.global_build.width==0,
              "irrelevant actions really removed from hit layout");
        const auto gather=l.command_cells[v::HUD_GATHER];
        check(l.command_cells[v::HUD_MOVE].x==first.x&&l.command_cells[v::HUD_STOP].x==second.x&&gather.x==third.x&&gather.y==third.y&&
              v::hud_hit(l,gather.x+gather.width*.5f,gather.y+gather.height*.5f)==v::HUD_GATHER,
              "visible actions packed without gaps and same hit geometry");
        v::hud_commands(&l,cfg,v::hud_action_bit(v::HUD_FOCUS),true);
        const auto focus=l.command_cells[v::HUD_FOCUS];
        check(focus.x==first.x&&focus.y==first.y&&v::hud_hit(l,focus.x+focus.width*.5f,focus.y+focus.height*.5f)==v::HUD_FOCUS&&
              l.command_cells[v::HUD_MOVE].width==0,"resource inspection has only focus plus separate player Build");
        check(v::hud_hit(l,l.map.x+2,l.map.y+2)==v::HUD_ACTION_COUNT,"minimap isn't command");
        for(uint32_t i=0;i<l.group_count;++i){const auto r=l.group_cells[i];check(within(r,{0,0,width,height})&&v::hud_group_hit(l,r.x+r.width*.5f,r.y+r.height*.5f)==i,"control group hit");}
        check(v::hud_roster_capacity(l)>0,"unit roster slots fit");
        for(uint32_t i=0;i<v::hud_roster_capacity(l);++i)check(within(v::hud_roster_cell(l,i),l.roster),"roster slot bounds");
    }
    auto reordered=v::hud_layout(1280,800,cfg);const auto swap=cfg.action_order[0];cfg.action_order[0]=cfg.action_order[1];cfg.action_order[1]=swap;
    const auto all_mask_for_reorder=v::hud_action_bit(v::HUD_MOVE)|v::hud_action_bit(v::HUD_STOP);
    v::hud_commands(&reordered,cfg,all_mask_for_reorder,false);
    check(reordered.command_cells[v::HUD_STOP].x<reordered.command_cells[v::HUD_MOVE].x&&
          v::hud_hit(reordered,reordered.command_cells[v::HUD_STOP].x+1,reordered.command_cells[v::HUD_STOP].y+1)==v::HUD_STOP,
          "authored action order controls both rendering and hit geometry");
    v::HudInputSnapshot visible{};visible.layout=reordered;visible.valid=true;
    const auto old_button=visible.layout.command_cells[v::HUD_STOP];
    v::hud_commands(&reordered,cfg,v::hud_action_bit(v::HUD_MOVE),false);
    check(v::hud_hit(reordered,old_button.x+1,old_button.y+1)==v::HUD_MOVE&&
          v::hud_presented_action(visible,old_button.x+1,old_button.y+1)==v::HUD_STOP,
          "between-frame changed capability never redirects old button ID");
    visible.mode=v::HUD_BUILD;visible.popup={10,10,100,100};visible.choice_count=2;
    visible.choices[0]={{15,20,90,20},7};visible.choices[1]={{15,40,90,20},19};
    check(v::hud_presented_choice(visible,v::HUD_BUILD,20,45)==19&&
          v::hud_presented_choice(visible,v::HUD_RECIPE,20,45)==UINT32_MAX&&
          v::hud_presented_choice(visible,v::HUD_BUILD,20,90)==UINT32_MAX,
          "visible choice keeps immutable exact ID; wrong mode/empty row fails closed");
    visible.valid=false;check(v::hud_presented_action(visible,old_button.x+1,old_button.y+1)==v::HUD_ACTION_COUNT&&
          v::hud_presented_choice(visible,v::HUD_BUILD,20,45)==UINT32_MAX,"unpublished frame cannot hit controls");
    cfg.actions[v::HUD_MOVE].present=false;v::hud_commands(&reordered,cfg,all_mask_for_reorder,false);
    check(reordered.command_cells[v::HUD_MOVE].width==0&&reordered.command_cells[v::HUD_STOP].width>0,"omitted local metadata hides action without creating a hit cell");
    const auto wide=v::hud_map_fit({10,20,180,180},512,256);
    const auto tall=v::hud_map_fit({10,20,180,180},256,512);
    check(wide.x==10&&wide.y==65&&wide.width==180&&wide.height==90&&
          tall.x==55&&tall.y==20&&tall.width==90&&tall.height==180,"actual rectangular map aspect, letterbox centered");
    cfg.hud_height=240;cfg.map_side=216;
    const auto cramped=v::hud_layout(v::client_min_window_width,v::client_min_window_height,cfg);
    const auto many=v::hud_resource_page(cramped,1000,0);
    check(many.count>0&&many.count<1000&&many.offset==0&&many.previous.width>0&&many.next.width>0&&
          within(many.previous,cramped.top_resources)&&within(many.next,cramped.top_resources)&&within(many.cells,cramped.top_resources),
          "large catalogue at minimum window remains visible and pageable");
    const auto second=v::hud_resource_page(cramped,1000,v::hud_resource_page_step(many,true));
    const auto last=v::hud_resource_page(cramped,1000,UINT32_MAX);
    check(second.offset==many.count&&v::hud_resource_page_step(second,false)==0&&last.offset+last.count==1000&&
          v::hud_resource_page_step(last,true)==last.offset&&last.stride>0,"page controls clamp and expose all resources");
    // The same pagination exposes every ordered recipe input and output.
    const ui::UiRect material_rect{30,40,130,34};
    auto materials=v::hud_paged_row(material_rect,39,200,0);
    check(materials.count>0&&materials.count<200&&within(materials.cells,material_rect),"large recipe is pageable in detail strip");
    uint32_t visited=materials.count;
    while(materials.offset+materials.count<materials.total){
        const uint32_t next=v::hud_resource_page_step(materials,true);
        check(next>materials.offset&&next<=materials.offset+materials.count,"recipe pagination has no gap");
        auto following=v::hud_paged_row(material_rect,39,materials.total,next);
        visited+=following.offset+following.count-(materials.offset+materials.count);materials=following;
    }
    check(visited==200&&materials.offset+materials.count==200,"every recipe input and output reachable");
    const auto small=v::hud_resource_page(cramped,3,UINT32_MAX);
    check(small.count==3&&!small.offset&&!small.previous.width&&!small.next.width,"fit catalogue uses entire header without controls");
    check(within(cramped.details,cramped.details_frame)&&cramped.details_frame.width>=960*.29f-1&&
          within(cramped.status,cramped.details_frame),"max HUD height reserves usable details even at minimum window width");
    // Adaptive authored presentation: real contextual actions become larger,
    // with the same exact hit region and no hidden/redirected command.
    cfg.hud_height=192;cfg.map_side=164;cfg.header_height=44;
    cfg.hud_presentation={28,64,8,44,134,138,84,104,400,16,true};
    cfg.hud_art.top_resource_count=6;
    cfg.actions[v::HUD_MOVE].present=true;
    const auto context=v::hud_action_bit(v::HUD_MOVE)|v::hud_action_bit(v::HUD_STOP)|v::hud_action_bit(v::HUD_GATHER)|
        v::hud_action_bit(v::HUD_ATTACK)|v::hud_action_bit(v::HUD_TOOL)|v::hud_action_bit(v::HUD_FOCUS);
    for(float width:widths)for(float height:heights){
        auto adaptive=v::hud_layout(width,height,cfg);
        check(within(adaptive.top_clock,adaptive.top)&&within(adaptive.top_resources,adaptive.top)&&
            adaptive.top_clock.x+adaptive.top_clock.width<=adaptive.top_resources.x+.001f&&
            adaptive.top_resources.x+adaptive.top_resources.width<=adaptive.top_population.x+.001f,"top clock and real stock don't overlap");
        check(within(adaptive.portrait_health,adaptive.details_frame)&&
            adaptive.portrait_health.y>=adaptive.portrait.y+adaptive.portrait.height&&
            adaptive.portrait_health.y+adaptive.portrait_health.height<=adaptive.status.y+.001f,
            "health is below real portrait and above status");
        v::hud_commands(&adaptive,cfg,context,true);
        uint32_t visible=0;
        for(uint32_t i=0;i<v::HUD_ACTION_COUNT;++i){
            if(i==v::HUD_BUILD)continue;
            const auto box=adaptive.command_cells[i];
            if(!(context&v::hud_action_bit(v::HudAction(i)))){check(box.width==0,"irrelevant commands absent");continue;}
            check(within(box,adaptive.commands_frame)&&box.width>=cfg.hud_presentation.command_label_min_px&&
                v::hud_hit(adaptive,box.x+box.width*.5f,box.y+box.height-3)==v::HudAction(i),"label belongs to exact large command hit");
            ++visible;
        }
        check(visible==6,"six actual contextual controls");
        const auto bottom_help=v::hud_help_anchor(adaptive,adaptive.command_cells[v::HUD_MOVE]);
        const auto top_help=v::hud_help_anchor(adaptive,adaptive.top_resources);
        check(bottom_help.y==adaptive.map_frame.y&&bottom_help.height==0&&top_help.y==0&&top_help.height==adaptive.top.height,
            "context help clears HUD bands");

        v::hud_commands(&adaptive,cfg,(v::HudActionMask(1)<<v::HUD_ACTION_COUNT)-1,true);
        for(unsigned i=0;i<v::HUD_ACTION_COUNT;++i){
            if(i==v::HUD_BUILD)continue;
            const auto a=adaptive.command_cells[i];
            check(within(a,adaptive.commands_frame)&&v::hud_hit(adaptive,a.x+1,a.y+1)==v::HudAction(i),"dense command catalog remains reachable");
            for(unsigned j=0;j<i;++j){
                if(j==v::HUD_BUILD)continue;
                const auto b=adaptive.command_cells[j];
                check(a.x+a.width<=b.x||b.x+b.width<=a.x||a.y+a.height<=b.y||b.y+b.height<=a.y,"adaptive dense controls never overlap");
            }
        }
        const auto page=v::hud_resource_page(adaptive,1000,0);
        check(page.count&&page.count<1000&&within(page.cells,adaptive.top_resources)&&within(page.next,adaptive.top_resources),"adaptive resource paging retained");
    }
    const ui::UiGlyph glyphs[]{{'.',4,4,0,4,4,{0,0,1,1}},{'A',8,8,0,8,8,{0,0,1,1}},{0x410,8,8,0,8,8,{0,0,1,1}}};
    const ui::UiFont font{glyphs,3,16,12,1,0,16};
    auto *ctx=ui::ui_create({256,16,4,1,{}});check(ctx,"label context");
    check(ui::ui_begin(ctx,{0,0,100,100},{})==ui::UI_OK&&
          v::hud_label(ctx,font,{0,0,35,20},"АААААААА",{1,1,1,1},1)&&ui::ui_end(ctx)==ui::UI_OK,"UTF-8 metric ellipsis");
    ui::UiDrawData draw{};check(ui::ui_draw_data(ctx,&draw)==ui::UI_OK&&draw.vertex_count>=18&&draw.vertex_count<48,"truncates full scalars and draws ellipsis rather than overflowing rect");
    ui::ui_destroy(ctx);
    const v::HudIcon icons[]{{"a",2},{"z",7}};
    check(v::hud_icon(icons,2,"z",9)==7&&v::hud_icon(icons,2,"none",9)==9,"stable keyed icon lookup");
    v::HudArt art{};art.columns=8;art.rows=8;art.tile_size=128;art.padding=2;
    const auto uv=v::hud_tile_uv(art,34);
    check(fabsf(uv.x-258.f/1024)<1e-6f&&fabsf(uv.y-514.f/1024)<1e-6f&&
          fabsf(uv.width-124.f/1024)<1e-6f,"atlas UV respects padding and correct tile");
    puts("HUD: viewport bounds, action hit geometry and atlas metadata PASS");
}
