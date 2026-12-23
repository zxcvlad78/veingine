#include "client/ui/hud.hpp"
#include "veingine/ui/draw.hpp"
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
constexpr unsigned cols=6,rows=(HUD_ACTION_COUNT-1+cols-1)/cols; // global Build has no grid slot
constexpr float edge=14,gap=5,roster_size=36,group_height=27;
}
HudLayout hud_layout(float w,float h,const ClientConfig &c){
    HudLayout l{};const float bottom=float(c.hud_height),y=h-bottom;
    l.top={0,0,w,float(c.header_height)};
    const float map_size=fminf(float(c.map_side),bottom-2*edge);
    const float slot=floorf((bottom-2*edge-(rows-1)*gap-20)/rows);
    const float commands=2*edge+cols*slot+(cols-1)*gap;
    const float inv=fminf(230,fmaxf(146,w*.17f));
    const float left=map_size+2*edge;
    l.map_frame={0,y,left,bottom};l.map={edge,y+(bottom-map_size)*.5f,map_size,map_size};
    l.inventory_frame={w-inv-commands,y,inv,bottom};
    l.inventory={w-inv-commands+edge,y+edge+22,inv-2*edge,bottom-2*edge-44};
    l.commands_frame={w-commands,y,commands,bottom};
    l.details_frame={left,y,w-left-inv-commands,bottom};
    const float portrait_size=fminf(bottom*.57f,l.details_frame.width*.28f);
    l.portrait={left+edge,y+edge,portrait_size,portrait_size};
    l.details={l.portrait.x+portrait_size+edge,y+edge,
               l.details_frame.x+l.details_frame.width-edge-(l.portrait.x+portrait_size+edge),bottom-2*edge-32};
    l.status={left+edge,h-edge-28,l.details_frame.width-2*edge,28};
    l.roster={l.details.x,l.details.y+30,l.details.width,fmaxf(0,l.status.y-l.details.y-33)};
    l.group_count=c.group_count<=max_control_groups?c.group_count:0;
    const float gw=l.group_count?fminf(43,(w-2*edge)/l.group_count):0;
    for(uint32_t i=0;i<l.group_count;++i)l.group_cells[i]={edge+i*gw,y-group_height,gw-gap,group_height};
    return l;
}
void hud_commands(HudLayout *l,HudActionMask mask,bool global_build){
    if(!l)return;
    for(auto &cell:l->command_cells)cell={};
    const float slot=floorf((l->commands_frame.height-2*edge-(rows-1)*gap-20)/rows);
    const float gx=l->commands_frame.x+edge,gy=l->commands_frame.y+edge+20;
    unsigned n=0;
    for(unsigned i=0;i<HUD_ACTION_COUNT;++i){
        if(i==HUD_BUILD||!(mask&hud_action_bit(HudAction(i)))||n>=cols*rows)continue;
        l->command_cells[i]={gx+(n%cols)*(slot+gap),gy+(n/cols)*(slot+gap),slot,slot};++n;
    }
    const float size=fmaxf(0,l->top.height-12),title=fminf(240,l->top.width*.25f);
    l->global_build=global_build?ui::UiRect{title-size-8,6,size,size}:ui::UiRect{};
}
bool hud_contains(ui::UiRect r,float x,float y){return x>=r.x&&y>=r.y&&x<r.x+r.width&&y<r.y+r.height;}
bool hud_world_marker_visible(float x,float y,float width,float height,uint32_t header,uint32_t bottom,float margin){
    return x>=-margin&&x<=width+margin&&y>=float(header)-margin&&y<=height-float(bottom)+margin;
}
uint32_t hud_roster_columns(const HudLayout &l){return uint32_t(fmaxf(0,floorf((l.roster.width+gap)/(roster_size+gap))));}
uint32_t hud_roster_capacity(const HudLayout &l){return hud_roster_columns(l)*uint32_t(fmaxf(0,floorf((l.roster.height+gap)/(roster_size+gap))));}
ui::UiRect hud_roster_cell(const HudLayout &l,uint32_t index){
    const auto columns=hud_roster_columns(l);if(!columns||index>=hud_roster_capacity(l))return {};
    return {l.roster.x+float(index%columns)*(roster_size+gap),l.roster.y+float(index/columns)*(roster_size+gap),roster_size,roster_size};
}
uint32_t hud_group_hit(const HudLayout &l,float x,float y){
    for(uint32_t i=0;i<l.group_count;++i)if(hud_contains(l.group_cells[i],x,y))return i;
    return UINT32_MAX;
}
HudAction hud_hit(const HudLayout &l,float x,float y){
    if(hud_contains(l.global_build,x,y))return HUD_BUILD;
    for(unsigned i=0;i<HUD_ACTION_COUNT;++i)if(hud_contains(l.command_cells[i],x,y))return HudAction(i);
    return HUD_ACTION_COUNT;
}
uint32_t hud_icon(const HudIcon *items,uint32_t count,const char *key,uint32_t fallback){
    if(!key)return fallback;
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(items[mid].key,key)<0)lo=mid+1;else hi=mid;}
    return lo<count&&!strcmp(items[lo].key,key)?items[lo].tile:fallback;
}
ui::UiRect hud_tile_uv(const HudArt &a,uint32_t tile){
    const float w=float(a.columns*a.tile_size),h=float(a.rows*a.tile_size),n=float(a.tile_size-2*a.padding);
    return {(float(tile%a.columns*a.tile_size+a.padding))/w,(float(tile/a.columns*a.tile_size+a.padding))/h,n/w,n/h};
}
void hud_sprite(ui::UiContext *ctx,ui::UiTexture texture,const HudArt &a,uint32_t tile,ui::UiRect target,ui::UiColor tint){
    if(texture&&tile<a.columns*a.rows&&target.width>0&&target.height>0)ui::ui_image(ctx,target,hud_tile_uv(a,tile),texture,tint);
}
void hud_frame(ui::UiContext *ctx,ui::UiTexture texture,const HudArt &art,ui::UiRect r){
    const float frame_edge=fminf(edge,fminf(r.width*.25f,r.height*.25f));
    if(frame_edge<=0)return;
    const ui::UiColor white{1,1,1,1};
    hud_sprite(ctx,texture,art,art.frame[HUD_PANEL],r,white);
    const float corner=2*frame_edge,span=4*frame_edge;
    for(float x=r.x+corner;x<r.x+r.width-corner;){
        const float n=fminf(span,r.x+r.width-corner-x);
        hud_sprite(ctx,texture,art,art.frame[HUD_HRAIL],{x,r.y,n,frame_edge},white);
        hud_sprite(ctx,texture,art,art.frame[HUD_HRAIL],{x,r.y+r.height-frame_edge,n,frame_edge},white);x+=n;
    }
    for(float y=r.y+corner;y<r.y+r.height-corner;){
        const float n=fminf(span,r.y+r.height-corner-y);
        hud_sprite(ctx,texture,art,art.frame[HUD_VRAIL],{r.x,y,frame_edge,n},white);
        hud_sprite(ctx,texture,art,art.frame[HUD_VRAIL],{r.x+r.width-frame_edge,y,frame_edge,n},white);y+=n;
    }
    hud_sprite(ctx,texture,art,art.frame[HUD_TL],{r.x,r.y,corner,corner},white);
    hud_sprite(ctx,texture,art,art.frame[HUD_TR],{r.x+r.width-corner,r.y,corner,corner},white);
    hud_sprite(ctx,texture,art,art.frame[HUD_BL],{r.x,r.y+r.height-corner,corner,corner},white);
    hud_sprite(ctx,texture,art,art.frame[HUD_BR],{r.x+r.width-corner,r.y+r.height-corner,corner,corner},white);
}
void hud_divider(ui::UiContext *ctx,ui::UiTexture texture,const HudArt &art,float x,float y,float height){
    // Shared vertical rail between panels within a single bottom console.
    // Avoid doubled frames/corners that visually fragment the HUD.
    const float top=y+edge,bottom=y+height-edge,span=edge*4;
    for(float at=top;at<bottom;){
        const float h=fminf(span,bottom-at);
        hud_sprite(ctx,texture,art,art.frame[HUD_VRAIL],{x-edge*.5f,at,edge,h},{1,1,1,1});at+=h;
    }
}

}
