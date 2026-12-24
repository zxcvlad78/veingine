#include "client/ui/hud.hpp"
#include "veingine/ui/draw.hpp"
#include "simulation/economy/inventory.hpp"
#include <stdio.h>
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
constexpr unsigned cols=6,rows=(HUD_ACTION_COUNT-1+cols-1)/cols; // global Build has no grid slot
constexpr float edge=14,gap=5,roster_size=36,group_height=27;
}
HudLayout hud_layout(float w,float h,const ClientConfig &c){
    HudLayout l{};if(!isfinite(w)||!isfinite(h)||w<=4*edge||h<=c.hud_height+c.header_height)return l;
    const float bottom=float(c.hud_height),y=h-bottom;
    l.top={0,0,w,float(c.header_height)};
    const float top_inset=fminf(edge,l.top.height*.25f),top_height=fmaxf(0,l.top.height-2*top_inset);
    const float title_width=fminf(240,w*.25f),population_width=fminf(154,w*.15f);
    l.top_title={edge,top_inset,fmaxf(0,title_width-2*edge),top_height};
    l.top_resources={title_width,top_inset,fmaxf(0,w-title_width-population_width),top_height};
    l.top_population={w-population_width,top_inset,fmaxf(0,population_width-edge),top_height};
    // Reserve room for the portrait/detail panel before allocating the command
    // grid. Narrow windows reduce grid and minimap size, never negative panels.
    const float map_size=fminf(fminf(float(c.map_side),bottom-2*edge),w*.19f);
    const float inv=fminf(230,w*.16f);
    const float left=map_size+2*edge;
    const float detail_reserve=w*.29f;
    const float slot=fmaxf(0,floorf(fminf((bottom-2*edge-(rows-1)*gap-20)/rows,
                         (w-left-inv-detail_reserve-2*edge-(cols-1)*gap)/cols)));
    const float commands=2*edge+cols*slot+(cols-1)*gap;
    l.map_frame={0,y,left,bottom};l.map={edge,y+(bottom-map_size)*.5f,map_size,map_size};
    l.inventory_frame={w-inv-commands,y,inv,bottom};
    l.inventory_heading={l.inventory_frame.x+edge,y+edge,fmaxf(0,inv-2*edge),20};
    l.inventory={w-inv-commands+edge,y+edge+22,fmaxf(0,inv-2*edge),fmaxf(0,bottom-2*edge-44)};
    l.commands_frame={w-commands,y,commands,bottom};
    l.commands_heading={l.commands_frame.x+edge,y+edge,fmaxf(0,commands-2*edge),20};
    l.details_frame={left,y,fmaxf(0,w-left-inv-commands),bottom};
    const float usable_h=fmaxf(0,bottom-2*edge-32);
    const float portrait_size=fmaxf(0,fminf(usable_h,fminf(bottom*.57f,l.details_frame.width*.28f)));
    l.portrait={left+edge,y+edge,portrait_size,portrait_size};
    l.details={l.portrait.x+portrait_size+edge,y+edge,
               fmaxf(0,l.details_frame.x+l.details_frame.width-edge-(l.portrait.x+portrait_size+edge)),usable_h};
    l.status={left+edge,h-edge-28,fmaxf(0,l.details_frame.width-2*edge),28};
    l.roster={l.details.x,l.details.y+30,l.details.width,fmaxf(0,l.status.y-l.details.y-33)};
    l.group_count=c.group_count<=max_control_groups?c.group_count:0;
    const float gw=l.group_count?fminf(43,(w-2*edge)/l.group_count):0;
    for(uint32_t i=0;i<l.group_count;++i)l.group_cells[i]={edge+i*gw,y-group_height,fmaxf(0,gw-gap),group_height};
    return l;
}
ui::UiRect hud_map_fit(ui::UiRect box,float world_width,float world_depth){
    if(!isfinite(world_width)||!isfinite(world_depth)||world_width<=0||world_depth<=0||
       !isfinite(box.width)||!isfinite(box.height)||box.width<=0||box.height<=0)return {};
    const double scale=fmin(double(box.width)/world_width,double(box.height)/world_depth);
    const float w=float(world_width*scale),h=float(world_depth*scale);
    return {box.x+(box.width-w)*.5f,box.y+(box.height-h)*.5f,w,h};
}
bool hud_headquarters_stock_text(char *out,size_t cap,const char *name,const char *quantity){
    if(!out||!cap||!name||!quantity)return false;
    *out=0;
    constexpr char prefix[]="HQ stock: ",separator[]=" | ",dots[]="...";
    constexpr size_t fixed=sizeof(prefix)+sizeof(separator)-1;
    const size_t quantity_bytes=strlen(quantity);
    if(fixed>cap||quantity_bytes>cap-fixed)return false;
    const size_t available=cap-fixed-quantity_bytes;
    size_t n=strnlen(name,available+1);const bool clipped=n>available;
    const bool ellipsis=clipped&&available>=sizeof(dots)-1;
    if(clipped){
        n=available-(ellipsis?sizeof(dots)-1:0);
        // Authored names are valid UTF-8. Never split a scalar.
        while(n&&(static_cast<unsigned char>(name[n])&0xc0)==0x80)--n;
    }
    // The HUD's actual pixel clipping preserves the left side. Place the
    // authoritative quantity before the potentially long authored name.
    size_t at=0;memcpy(out,prefix,sizeof(prefix)-1);at+=sizeof(prefix)-1;
    memcpy(out+at,quantity,quantity_bytes);at+=quantity_bytes;
    memcpy(out+at,separator,sizeof(separator)-1);at+=sizeof(separator)-1;
    memcpy(out+at,name,n);at+=n;
    if(ellipsis){memcpy(out+at,dots,sizeof(dots)-1);at+=sizeof(dots)-1;}
    out[at]=0;return true;
}
void hud_actor_motion_text(char *out,size_t cap,float speed,const InventoryTotals *stock){
    if(stock)snprintf(out,cap,"1 selected  |  %.1f m/s  |  %u equipped",speed,stock->equipped_slots);
    else snprintf(out,cap,"1 selected  |  %.1f m/s",speed);
}
void hud_actor_phase_text(char *out,size_t cap,const char *phase,const char *subject,const InventoryTotals *stock){
    if(subject)snprintf(out,cap,"%s: %s",phase,subject);
    else if(stock)snprintf(out,cap,"%s  |  %.1f / %.1f kg",phase,stock->mass_kg,stock->capacity.mass_kg);
    else snprintf(out,cap,"%s",phase);
}
bool hud_label(ui::UiContext *ctx,const ui::UiFont &font,ui::UiRect r,const char *label,ui::UiColor tint,float scale){
    if(!ctx||!label||!isfinite(scale)||scale<=0)return false;
    if(r.width<=1||r.height<=0)return true;
    const size_t bytes=strlen(label);const auto extent=ui::ui_measure_text(font,label,bytes);
    if(extent.y<=0||!isfinite(extent.x)||!isfinite(extent.y))return false;
    scale=fminf(scale,r.height/extent.y);
    if(extent.x>0)scale=fminf(scale,fmaxf(scale*.85f,(r.width-1)/extent.x));
    const float y=r.y+fmaxf(0,(r.height-extent.y*scale)*.5f);
    const float available=(r.width-1)/scale;
    size_t accepted=bytes;float advance=0;bool ellipsis=false;
    constexpr char dots[]="...";
    if(extent.x>available){
        const float suffix=ui::ui_measure_text(font,dots,sizeof(dots)-1).x;
        if(suffix>available)return true;
        accepted=0;ellipsis=true;
        for(size_t offset=0;offset<bytes;){
            const auto cp=ui::ui_utf8_next(label,bytes,&offset);if(cp=='\n'||cp=='\r')break;
            const auto *glyph=ui::ui_font_glyph(font,cp);const float next=advance+(glyph?glyph->advance:0);
            if(next+suffix>available)break;
            advance=next;accepted=offset;
        }
    }
    if(!ui::ui_push_clip(ctx,r))return false;
    const bool ok=ui::ui_text_scaled(ctx,font,{r.x,y},label,accepted,tint,scale)&&
        (!ellipsis||ui::ui_text_scaled(ctx,font,{r.x+advance*scale,y},dots,sizeof(dots)-1,tint,scale));
    return ui::ui_pop_clip(ctx)&&ok;
}
void hud_commands(HudLayout *l,const ClientConfig &config,HudActionMask mask,bool global_build){
    if(!l)return;
    for(auto &cell:l->command_cells)cell={};
    const float slot=fmaxf(0,floorf(fminf((l->commands_frame.height-2*edge-(rows-1)*gap-20)/rows,
                       (l->commands_frame.width-2*edge-(cols-1)*gap)/cols)));
    const float gx=l->commands_frame.x+edge,gy=l->commands_frame.y+edge+20;
    unsigned n=0;
    for(uint32_t row=0;row<config.action_count&&row<HUD_ACTION_COUNT;++row){
        const auto action=config.action_order[row];
        const auto i=uint32_t(action);
        if(i>=HUD_ACTION_COUNT||i==HUD_BUILD||!config.actions[i].present||!(mask&hud_action_bit(action))||n>=cols*rows||slot<=0)continue;
        l->command_cells[i]={gx+(n%cols)*(slot+gap),gy+(n/cols)*(slot+gap),slot,slot};++n;
    }
    const float size=fminf(l->top_title.width,l->top_title.height);
    l->global_build=global_build&&config.actions[HUD_BUILD].present&&size>0?ui::UiRect{l->top_title.x+l->top_title.width-size,l->top_title.y,size,size}:ui::UiRect{};
}
HudResourcePage hud_resource_page(const HudLayout &layout,uint32_t total,uint32_t offset){
    // Reserve room for an icon and text relative to the authored header height.
    return hud_paged_row(layout.top_resources,fmaxf(1,layout.top_resources.height*1.5f),total,offset);
}
HudResourcePage hud_paged_row(ui::UiRect rect,float minimum,uint32_t total,uint32_t offset){
    HudResourcePage page{};page.total=total;page.cells=rect;
    if(!total||page.cells.width<=0||page.cells.height<=0||!isfinite(minimum)||minimum<=0)return page;
    if(double(page.cells.width)/total<minimum&&total>1){
        const float button=fminf(page.cells.height,page.cells.width/3);
        page.previous={page.cells.x,page.cells.y,button,page.cells.height};
        page.next={page.cells.x+page.cells.width-button,page.cells.y,button,page.cells.height};
        page.cells.x+=button;page.cells.width-=2*button;
    }
    const double fit=floor(double(page.cells.width)/minimum);
    page.count=fit>=total?total:fit>1?uint32_t(fit):1;
    const uint32_t max=total-page.count;page.offset=offset<max?offset:max;
    page.stride=page.cells.width/page.count;return page;
}
uint32_t hud_resource_page_step(const HudResourcePage &page,bool forward){
    if(!page.count||page.count>=page.total)return 0;
    const uint32_t max=page.total-page.count;
    if(forward)return page.count>max-page.offset?max:page.offset+page.count;
    return page.offset>page.count?page.offset-page.count:0;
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
HudAction hud_presented_action(const HudInputSnapshot &s,float x,float y){
    return s.valid?hud_hit(s.layout,x,y):HUD_ACTION_COUNT;
}
uint32_t hud_presented_choice(const HudInputSnapshot &s,HudAction active,float x,float y){
    if(!s.valid||s.mode!=active||active==HUD_ACTION_COUNT||!hud_contains(s.popup,x,y))return UINT32_MAX;
    for(uint32_t i=0;i<s.choice_count&&i<choice_rows;++i)
        if(hud_contains(s.choices[i].rect,x,y))return s.choices[i].id;
    return UINT32_MAX;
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
ui::Frame hud_frame_style(ui::UiTexture texture,const HudArt &art,float border){
    return {texture,hud_tile_uv(art,art.frame[HUD_PANEL]),hud_tile_uv(art,art.frame[HUD_HRAIL]),
        hud_tile_uv(art,art.frame[HUD_VRAIL]),hud_tile_uv(art,art.frame[HUD_TL]),hud_tile_uv(art,art.frame[HUD_TR]),
        hud_tile_uv(art,art.frame[HUD_BL]),hud_tile_uv(art,art.frame[HUD_BR]),{1,1,1,1},border};
}
void hud_frame(ui::UiContext *ctx,ui::UiTexture texture,const HudArt &art,ui::UiRect r){
    if(texture)ui::ui_frame(ctx,r,hud_frame_style(texture,art,edge));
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

void hud_selection_ring(ui::UiContext *ctx,float x,float z,float radius,float width,ui::UiColor tint,uint32_t samples,HudGroundProjector project,void *user){
    if(!ctx||!project||!(radius>0)||!samples||samples>hud_ring_samples)return;
    const ui::UiColor border{.015f,.025f,.015f,.85f};ui::UiPoint previous{};bool prior=false;
    for(uint32_t i=0;i<=samples;++i){
        const float angle=float(i%samples)*6.28318530718f/samples;ui::UiPoint point{};
        const bool ok=project(user,x+cosf(angle)*radius,z+sinf(angle)*radius,&point);
        if(ok&&prior){ui::ui_line(ctx,previous,point,width+2,border);ui::ui_line(ctx,previous,point,width,tint);}
        prior=ok;previous=point;
    }
}
void hud_lower_frame(ui::UiContext *ctx,ui::UiTexture tex,const HudArt &art,const HudLayout &layout,float width){
    const float y=layout.map_frame.y,h=layout.map_frame.height;
    hud_frame(ctx,tex,art,{0,y,width,h});
    hud_divider(ctx,tex,art,layout.details_frame.x,y,h);
    hud_divider(ctx,tex,art,layout.inventory_frame.x,y,h);
    hud_divider(ctx,tex,art,layout.commands_frame.x,y,h);
}

}
