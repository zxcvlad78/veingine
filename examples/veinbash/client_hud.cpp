#include "client_hud.hpp"
#include "veingine/ui/draw.hpp"
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
constexpr unsigned cols=5,rows=(HUD_ACTION_COUNT+cols-1)/cols;
constexpr float edge=12,gap=5;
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
    l.inventory_frame={w-inv,y,inv,bottom};
    l.inventory={w-inv+edge,y+edge+22,inv-2*edge,bottom-2*edge-44};
    l.commands_frame={w-inv-commands,y,commands,bottom};
    l.details_frame={left,y,w-left-inv-commands,bottom};
    const float portrait_size=fminf(bottom*.57f,l.details_frame.width*.28f);
    l.portrait={left+edge,y+edge,portrait_size,portrait_size};
    l.details={l.portrait.x+portrait_size+edge,y+edge,
               l.details_frame.x+l.details_frame.width-edge-(l.portrait.x+portrait_size+edge),bottom-2*edge-32};
    l.status={left+edge,h-edge-28,l.details_frame.width-2*edge,28};
    const float gx=l.commands_frame.x+edge,gy=y+edge+20;
    for(unsigned i=0;i<HUD_ACTION_COUNT;++i)l.command_cells[i]={gx+(i%cols)*(slot+gap),gy+(i/cols)*(slot+gap),slot,slot};
    return l;
}
bool hud_contains(ui::UiRect r,float x,float y){return x>=r.x&&y>=r.y&&x<r.x+r.width&&y<r.y+r.height;}
HudAction hud_hit(const HudLayout &l,float x,float y){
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
    if(r.width<=2*edge||r.height<=2*edge)return;
    const ui::UiColor white{1,1,1,1};
    hud_sprite(ctx,texture,art,art.frame[HUD_PANEL],r,white);
    const float corner=2*edge,span=4*edge;
    for(float x=r.x+corner;x<r.x+r.width-corner;){
        const float n=fminf(span,r.x+r.width-corner-x);
        hud_sprite(ctx,texture,art,art.frame[HUD_HRAIL],{x,r.y,n,edge},white);
        hud_sprite(ctx,texture,art,art.frame[HUD_HRAIL],{x,r.y+r.height-edge,n,edge},white);x+=n;
    }
    for(float y=r.y+corner;y<r.y+r.height-corner;){
        const float n=fminf(span,r.y+r.height-corner-y);
        hud_sprite(ctx,texture,art,art.frame[HUD_VRAIL],{r.x,y,edge,n},white);
        hud_sprite(ctx,texture,art,art.frame[HUD_VRAIL],{r.x+r.width-edge,y,edge,n},white);y+=n;
    }
    hud_sprite(ctx,texture,art,art.frame[HUD_TL],{r.x,r.y,corner,corner},white);
    hud_sprite(ctx,texture,art,art.frame[HUD_TR],{r.x+r.width-corner,r.y,corner,corner},white);
    hud_sprite(ctx,texture,art,art.frame[HUD_BL],{r.x,r.y+r.height-corner,corner,corner},white);
    hud_sprite(ctx,texture,art,art.frame[HUD_BR],{r.x+r.width-corner,r.y+r.height-corner,corner,corner},white);
}
}
