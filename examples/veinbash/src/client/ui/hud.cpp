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
    const auto &style=c.hud_presentation;
    const float title_width=fminf(240,w*.25f),population_width=style.present?float(style.population_width):fminf(154,w*.15f);
    l.top_title={edge,top_inset,fmaxf(0,title_width-2*edge),top_height};
    l.top_resources={title_width,top_inset,fmaxf(0,w-title_width-population_width),top_height};
    l.top_population={w-population_width,top_inset,fmaxf(0,population_width-edge),top_height};
    if(style.present){
        const float clock=fminf(float(style.clock_width),l.top_resources.width*.25f);
        l.top_clock={title_width,top_inset,clock,top_height};
        l.top_resources.x+=clock;l.top_resources.width-=clock;
        if(c.hud_art.top_resource_count){
            const float cap=fminf(l.top_resources.width,float(style.resource_cell_width)*c.hud_art.top_resource_count);
            l.top_resources.x+=l.top_resources.width-cap;l.top_resources.width=cap;
        }
        l.top_clock.x=title_width+fmaxf(0,(l.top_resources.x-title_width-clock)*.5f);
        l.command_label_min_px=style.command_label_min_px;
    }
    // Reserve room for the portrait/detail panel before allocating the command
    // grid. Narrow windows reduce grid and minimap size, never negative panels.
    const float map_size=fminf(fminf(float(c.map_side),bottom-2*edge),w*.19f);
    const float inv=fminf(230,w*.16f);
    const float left=map_size+2*edge;
    const float detail_reserve=w*.29f;
    const float slot=fmaxf(0,floorf(fminf((bottom-2*edge-(rows-1)*gap-20)/rows,
                         (w-left-inv-detail_reserve-2*edge-(cols-1)*gap)/cols)));
    const float legacy_commands=2*edge+cols*slot+(cols-1)*gap;
    const float commands=style.present?
        fminf(w*style.command_width_percent*.01f,fmaxf(legacy_commands,w-left-inv-detail_reserve)):legacy_commands;
    l.map_frame={0,y,left,bottom};l.map={edge,y+(bottom-map_size)*.5f,map_size,map_size};
    l.inventory_frame={w-inv-commands,y,inv,bottom};
    l.inventory_heading={l.inventory_frame.x+edge,y+edge,fmaxf(0,inv-2*edge),20};
    l.inventory={w-inv-commands+edge,y+edge+22,fmaxf(0,inv-2*edge),fmaxf(0,bottom-2*edge-44)};
    l.commands_frame={w-commands,y,commands,bottom};
    l.commands_heading={l.commands_frame.x+edge,y+edge,fmaxf(0,commands-2*edge),20};
    l.details_frame={left,y,fmaxf(0,w-left-inv-commands),bottom};
    const float usable_h=fmaxf(0,bottom-2*edge-32);
    const float portrait_size=style.present?
        fmaxf(0,fminf(float(style.portrait_max_px),fminf(usable_h-21,l.details_frame.width*.34f))):
        fmaxf(0,fminf(usable_h,fminf(bottom*.57f,l.details_frame.width*.28f)));
    l.portrait={left+edge,y+edge,portrait_size,portrait_size};
    if(style.present)l.portrait_health={l.portrait.x,l.portrait.y+l.portrait.height+3,l.portrait.width,18};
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
void hud_actor_motion_text(char *out,size_t cap,float speed){
    snprintf(out,cap,"%.1f m/s",speed);
}
void hud_actor_phase_text(char *out,size_t cap,const char *phase,const char *subject){
    if(subject)snprintf(out,cap,"%s: %s",phase,subject);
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
    ui::UiTextFit fit{};if(!ui::ui_fit_text_line(font,label,bytes,available,&fit))return false;
    if(!ui::ui_push_clip(ctx,r))return false;
    const bool ok=ui::ui_text_fitted(ctx,font,{r.x,y},label,bytes,tint,scale,fit);
    return ui::ui_pop_clip(ctx)&&ok;
}
bool hud_command_badges(ui::UiContext *ctx,const ui::UiFont &font,const HudLayout &layout,ui::UiRect box,const HudActionMeta &meta,ui::UiColor ink,ui::UiColor accent){
    if(box.width<=0||box.height<=0)return true;
    const float key_width=fminf(box.width-6,ui::ui_measure_text(font,meta.hint,strlen(meta.hint)).x*.50f+6);
    bool ok=true;
    if(key_width>0&&box.height>=14&&*meta.hint){
        ok=ui::ui_fill(ctx,{box.x+2,box.y+2,key_width,12},{.015f,.015f,.015f,.86f})&&
           hud_label(ctx,font,{box.x+4,box.y+1,key_width-2,14},meta.hint,accent,.50f);
    }
    if(layout.command_label_min_px&&box.width>=layout.command_label_min_px&&box.height>=layout.command_label_min_px){
        const ui::UiRect badge{box.x+2,box.y+box.height-17,box.width-4,15};
        ok=ui::ui_fill(ctx,badge,{.015f,.018f,.02f,.94f})&&
            hud_label(ctx,font,{badge.x+2,badge.y,badge.width-4,badge.height},meta.label,ink,.59f)&&ok;
    }
    return ok;
}
bool hud_health(ui::UiContext *ctx,const ui::UiFont &font,ui::UiRect box,float hp,float max_hp,ui::UiColor panel,ui::UiColor fill,ui::UiColor ink){
    if(box.width<=2||box.height<=2||!(max_hp>0)||!isfinite(hp)||!isfinite(max_hp))return true;
    const float ratio=fminf(1,fmaxf(0,hp/max_hp));
    const ui::UiColor shadow{fill.r*.30f,fill.g*.30f,fill.b*.30f,1};
    char value[64]{};snprintf(value,sizeof(value),"%.0f / %.0f",double(hp),double(max_hp));
    bool ok=ui::ui_fill(ctx,box,panel);
    if(ratio>0)ok=ui::ui_fill(ctx,{box.x+1,box.y+1,(box.width-2)*ratio,box.height-2},shadow)&&ok;
    ok=ui::ui_border(ctx,box,1,fill)&&ok;
    return hud_label(ctx,font,{box.x+3,box.y,box.width-6,box.height},value,ink,.64f)&&ok;
}
ui::UiRect hud_help_anchor(const HudLayout &layout,ui::UiRect anchor){
    // Avoid covering either console band while explaining its controls.
    if(anchor.y>=layout.map_frame.y){anchor.y=layout.map_frame.y;anchor.height=0;}
    else if(anchor.y<layout.top.height){anchor.y=0;anchor.height=layout.top.height;}
    return anchor;
}
bool hud_context_help(ui::UiContext *ctx,const ui::UiFont &font,const ClientConfig &cfg,ui::UiRect viewport,ui::UiRect anchor,const char *title,const char *message){
    const auto &style=cfg.hud_presentation;if(!style.present||!message||!*message)return true;
    const float nominal=font.nominal_size>0?font.nominal_size:font.line_height;
    if(!(nominal>0)||!(font.line_height>0))return false;
    const float scale=float(style.help_font)/nominal,line_height=font.line_height*scale;
    const float padding=8,width=fminf(float(style.help_width),viewport.width-2*padding),inner=width-2*padding;
    if(width<=2*padding||viewport.height<=2*padding)return false;
    const size_t bytes=strlen(message);size_t offset=0;uint32_t count=0;
    const bool heading=title&&*title;
    const float available_lines=floorf((viewport.height-3*padding-(heading?line_height+4:0))/line_height);
    if(available_lines<1)return true;
    const uint32_t limit=uint32_t(available_lines);
    while(offset<bytes&&count<limit){
        ui::UiWrappedLine line{};if(!ui::ui_wrap_text_line(font,message+offset,bytes-offset,inner/scale,&line)||!line.consumed)return false;
        offset+=line.consumed;++count;
    }
    const float h=2*padding+(count+(heading?1:0))*line_height+(heading?4:0);
    const float right=viewport.x+viewport.width,bottom=viewport.y+viewport.height;
    const float x=fmaxf(viewport.x,fminf(anchor.x+anchor.width-width,right-width));
    const float above=anchor.y-h-4,below=anchor.y+anchor.height+4;
    const float y=fmaxf(viewport.y,fminf(above>=viewport.y?above:below,bottom-h));
    const auto &p=cfg.colors;
    const ui::UiColor panel{p.ui_panel[0],p.ui_panel[1],p.ui_panel[2],.98f},ink{p.ui_text[0],p.ui_text[1],p.ui_text[2],1},accent{p.ui_accent[0],p.ui_accent[1],p.ui_accent[2],1};
    const ui::UiRect box{x,y,width,h};
    if(!ui_push_clip(ctx,viewport))return false;
    bool ok=ui_fill(ctx,box,panel)&&ui_border(ctx,box,1,accent);
    if(heading)ok=hud_label(ctx,font,{x+padding,y+padding,inner,line_height},title,accent,scale)&&ok;
    const float top=y+padding+(heading?line_height+4:0);
    offset=0;
    if(!ui_push_clip(ctx,{x+padding,top,inner,count*line_height}))return false;
    for(uint32_t row=0;row<count;++row){
        ui::UiWrappedLine line{};if(!ui::ui_wrap_text_line(font,message+offset,bytes-offset,inner/scale,&line))return false;
        if(row+1==count&&offset+line.consumed<bytes){
            ui::UiTextFit fit{};ok=ui_fit_text_line(font,message+offset,bytes-offset,inner/scale,&fit)&&ui_text_fitted(ctx,font,{x+padding,top+row*line_height},message+offset,bytes-offset,ink,scale,fit)&&ok;
        }else ok=ui_text_scaled(ctx,font,{x+padding,top+row*line_height},message+offset,line.bytes,ink,scale)&&ok;
        offset+=line.consumed;
    }
    return ui_pop_clip(ctx)&&ui_pop_clip(ctx)&&ok;
}
void hud_commands(HudLayout *l,const ClientConfig &config,HudActionMask mask,bool global_build){
    if(!l)return;
    for(auto &cell:l->command_cells)cell={};
    const float width=fmaxf(0,l->commands_frame.width-2*edge);
    const float height=fmaxf(0,l->commands_frame.height-2*edge-20);
    const auto &style=config.hud_presentation;
    HudAction active[HUD_ACTION_COUNT]{};uint32_t count=0;
    for(uint32_t row=0;row<config.action_count&&row<HUD_ACTION_COUNT;++row){
        const auto action=config.action_order[row];
        if(action<HUD_ACTION_COUNT&&action!=HUD_BUILD&&config.actions[action].present&&(mask&hud_action_bit(action)))active[count++]=action;
    }
    uint32_t columns=cols;float slot=fmaxf(0,floorf(fminf((height-(rows-1)*gap)/rows,(width-(cols-1)*gap)/cols)));
    if(style.present&&count){
        slot=0;
        for(uint32_t candidate=1;candidate<=count&&candidate<=style.command_columns;++candidate){
            const uint32_t lines=(count+candidate-1)/candidate;
            const float size=floorf(fminf(float(style.command_max_px),fminf((width-(candidate-1)*gap)/candidate,(height-(lines-1)*gap)/lines)));
            if(size>slot){slot=size;columns=candidate;}
        }
    }
    const float used=columns*slot+(columns-1)*gap;
    const float gx=l->commands_frame.x+edge+(style.present?fmaxf(0,(width-used)*.5f):0);
    const float gy=l->commands_frame.y+edge+20;
    for(uint32_t n=0;n<count&&slot>0;++n)
        l->command_cells[active[n]]={gx+(n%columns)*(slot+gap),gy+(n/columns)*(slot+gap),slot,slot};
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

void hud_lower_frame(ui::UiContext *ctx,ui::UiTexture tex,const HudArt &art,const HudLayout &layout,float width){
    const float y=layout.map_frame.y,h=layout.map_frame.height;
    hud_frame(ctx,tex,art,{0,y,width,h});
    hud_divider(ctx,tex,art,layout.details_frame.x,y,h);
    hud_divider(ctx,tex,art,layout.inventory_frame.x,y,h);
    hud_divider(ctx,tex,art,layout.commands_frame.x,y,h);
}

}
