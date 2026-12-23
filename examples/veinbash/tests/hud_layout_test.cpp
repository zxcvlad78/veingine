#include "client_hud.hpp"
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
    v::ClientConfig cfg{};cfg.hud_height=208;cfg.header_height=46;cfg.map_side=180;cfg.group_count=10;
    const float widths[]{960.f,1280.f,1920.f,3840.f},heights[]{640.f,800.f,1080.f,2160.f};
    for(float width:widths)for(float height:heights){
        const auto l=v::hud_layout(width,height,cfg);
        check(within(l.top,{0,0,width,height})&&within(l.map,l.map_frame)&&within(l.details,l.details_frame)&&
              within(l.portrait,l.details_frame)&&within(l.status,l.details_frame)&&within(l.inventory,l.inventory_frame),"valid panels and contents");
        check(l.map_frame.x+l.map_frame.width<=l.details_frame.x+.001f&&
              l.details_frame.x+l.details_frame.width<=l.inventory_frame.x+.001f&&
              l.inventory_frame.x+l.inventory_frame.width<=l.commands_frame.x+.001f,"nonoverlapping independent panels");
        for(unsigned i=0;i<v::HUD_ACTION_COUNT;++i){
            const auto r=l.command_cells[i];
            check(within(r,l.commands_frame)&&v::hud_hit(l,r.x+r.width*.5f,r.y+r.height*.5f)==v::HudAction(i),"visible button hit matches action");
            for(unsigned j=0;j<i;++j){
                const auto p=l.command_cells[j];
                check(r.x+r.width<=p.x||p.x+p.width<=r.x||r.y+r.height<=p.y||p.y+p.height<=r.y,"command grid does not overlap");
            }
        }
        check(v::hud_hit(l,l.map.x+2,l.map.y+2)==v::HUD_ACTION_COUNT,"minimap isn't command");
        for(uint32_t i=0;i<l.group_count;++i){const auto r=l.group_cells[i];check(within(r,{0,0,width,height})&&v::hud_group_hit(l,r.x+r.width*.5f,r.y+r.height*.5f)==i,"control group hit");}
        check(v::hud_roster_capacity(l)>0,"unit roster slots fit");
        for(uint32_t i=0;i<v::hud_roster_capacity(l);++i)check(within(v::hud_roster_cell(l,i),l.roster),"roster slot bounds");
    }
    const v::HudIcon icons[]{{"a",2},{"z",7}};
    check(v::hud_icon(icons,2,"z",9)==7&&v::hud_icon(icons,2,"none",9)==9,"stable keyed icon lookup");
    v::HudArt art{};art.columns=8;art.rows=8;art.tile_size=128;art.padding=2;
    const auto uv=v::hud_tile_uv(art,34);
    check(fabsf(uv.x-258.f/1024)<1e-6f&&fabsf(uv.y-514.f/1024)<1e-6f&&
          fabsf(uv.width-124.f/1024)<1e-6f,"atlas UV respects padding and correct tile");
    puts("HUD: viewport bounds, action hit geometry and atlas metadata PASS");
}
