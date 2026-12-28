#include "view.hpp"
#include "view_widgets.hpp"
#include "../common/virtual_widgets.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace veingine::tools::viewer {
namespace {
using namespace ui;
using namespace ecs;
using namespace widgets;
constexpr float row_height=27;
constexpr uint32_t node_budget=max_visible_rows+184;
bool bind_rows(View &v){
    const auto &b=*v.browser;
    const auto range=virtual_range(v,v.list,v.rows);
    char summary[sizeof(v.summary_text)];
    snprintf(summary,sizeof(summary),"%u / %u assets   |   %u–%u",b.count,assets::asset_pack_count(b.pack),
        range.count?range.first+1:0,range.count?range.last+1:0);
    if(strcmp(summary,v.summary_text)){strcpy(v.summary_text,summary);if(!set_text(v,v.summary,v.summary_text))return false;}
    for(auto row:v.rows){
        const auto *binding=get<VirtualRow>(v,row,v.ids.virtual_row);if(!binding)return false;
        const auto *valid=virtual_binding(v,v.list,row);
        const auto *entry=valid?browser_item(b,valid->item):nullptr;
        if(binding->changed){if(!set_text(v,row,entry?entry->key:""))return false;++v.row_binds;}
        if(entry&&!style_button(v,row,entry==browser_selected(b)||ui_tree_focused(v.tree)==row))return false;
    }
    return true;
}
bool clear_row_text(View &v){for(auto row:v.rows)if(!set_text(v,row,""))return false;return true;}
bool layout_once(View &v,UiRect viewport){
    ++v.layout_passes;return ui_tree_layout(v.tree,v.world,v.ids,viewport)==TREE_OK&&bind_rows(v)&&path_picker::picker_layout(v.picker);
}
bool selected_metadata(View &v){
    const auto *entry=browser_selected(*v.browser);
    if(!set_text(v,v.key,entry?entry->key:"Select an asset"))return false;
    if(entry)snprintf(v.meta_text,sizeof(v.meta_text),"%llu bytes   |   CRC32C %08X",
        static_cast<unsigned long long>(entry->size),unsigned(entry->crc));
    else v.meta_text[0]=0;
    return set_text(v,v.meta,v.meta_text);
}
bool status(View &v){
    const auto &p=*v.preview;
    switch(p.state){
    case PREVIEW_EMPTY:snprintf(v.status_text,sizeof(v.status_text),"Browse the package to inspect an entry.");break;
    case PREVIEW_METADATA:snprintf(v.status_text,sizeof(v.status_text),"Metadata only · no registered preview");break;
    case PREVIEW_LOADING:snprintf(v.status_text,sizeof(v.status_text),"Loading %s…",p.type->label);break;
    case PREVIEW_FAILED:snprintf(v.status_text,sizeof(v.status_text),"Preview unavailable · status %u, detail %d %.64s",unsigned(p.error.status),p.error.detail,p.image.detail);break;
    case PREVIEW_READY:snprintf(v.status_text,sizeof(v.status_text),"%s   |   %s",p.type->label,p.image.detail);break;
    }
    return set_text(v,v.status,v.status_text);
}
bool inside(const UiRect &r,UiPoint p){return p.x>=r.x&&p.y>=r.y&&p.x<r.x+r.width&&p.y<r.y+r.height;}
}
bool view_create(View *out,const ui::UiFont *font,Browser *browser,Preview *preview){
    if(!out||out->world||!font||!browser||!preview)return false;
    auto &v=*out;v.font=font;v.browser=browser;v.preview=preview;
    v.colors={{.035f,.043f,.057f,1},{.075f,.090f,.115f,1},{.108f,.13f,.164f,1},
        {.16f,.22f,.28f,1},{.13f,.32f,.39f,1},{.88f,.92f,.96f,1},{.55f,.65f,.73f,1},
        {.29f,.80f,.84f,1},{.18f,.23f,.30f,1}};
    v.world=ecs_create({node_budget,ui_component_count(),32});const size_t preedit=sizeof(v.picker.directory_text)>sizeof(v.packages.source_path)?
        sizeof(v.picker.directory_text):sizeof(v.packages.source_path);
    v.tree=ui_tree_create({node_budget,8,row_height*3,preedit>sizeof(v.query)?preedit:sizeof(v.query)});
    if(!v.world||!v.tree||ui_register_components(v.world,&v.ids)!=ECS_OK)return false;
    Node root{};root.width=percent(100);root.height=percent(100);root.flex_direction=FlexDirection::Column;
    root.padding=all(px(12));root.row_gap=px(8);
    EcsEntity title{},tabs{},left{},right{},nav{},list_heading{},search_label{};
    if(!spawn(v,{},0,root,&v.root)||!paint(v,v.root,v.colors.canvas)||
       !label(v,v.root,0,&title,"VEINGINE VIEWER    /    VNGPCK",22,v.colors.accent,38))return false;
    Node tabbar=h(34);tabbar.column_gap=px(8);
    if(!spawn(v,v.root,1,tabbar,&tabs)||!button(v,tabs,0,&v.browse_tab,"Browse",34,106)||
       !button(v,tabs,1,&v.package_tab,"Package tools",34,154)||!button(v,tabs,2,&v.conversion_tab,"Mesh conversion",34,176))return false;
    Node middle{};middle.flex_grow=1;middle.min_height=px(0);middle.column_gap=px(10);
    Node side=panel();side.width=percent(39);side.flex_shrink=0;
    Node detail=panel();detail.flex_grow=1;detail.min_width=px(0);
    if(!spawn(v,v.root,2,middle,&v.browse_body)||!spawn(v,v.browse_body,0,side,&left)||!paint(v,left,v.colors.panel,true)||
       !spawn(v,v.browse_body,1,detail,&right)||!paint(v,right,v.colors.panel,true)||
       !label(v,left,0,&list_heading,"PACKAGE CONTENTS",17,v.colors.accent)||
       !label(v,left,1,&search_label,"Search keys",14,v.colors.muted,20))return false;
    if(!field(v,left,2,&v.search,v.query,sizeof(v.query)))return false;
    if(!label(v,left,3,&v.summary,"",14,v.colors.muted,24))return false;
    Node list{};list.flex_grow=1;list.min_height=px(0);list.flex_direction=FlexDirection::Column;
    list.overflow_x=Overflow::Clip;list.overflow_y=Overflow::Scroll;list.max_height=px((max_visible_rows-1)*row_height);
    if(!spawn(v,left,4,list,&v.list)||!virtual_list(v,v.list,browser->count,row_height))return false;
    for(uint32_t i=0;i<max_visible_rows;++i)if(!button(v,v.list,int(i),&v.rows[i],"",row_height)||!virtual_row(v,v.rows[i]))return false;
    Node pager=h(34);pager.column_gap=px(8);
    if(!spawn(v,left,5,pager,&nav)||!button(v,nav,0,&v.previous,"< Previous",34,110)||
       !button(v,nav,1,&v.next,"Next >",34,90)||
       !label(v,right,0,&v.heading,"ASSET INSPECTOR",17,v.colors.accent)||
       !label(v,right,1,&v.key,"Select an asset",19,v.colors.text,35)||
       !label(v,right,2,&v.meta,"",15,v.colors.muted)||
       !label(v,right,3,&v.status,"",15,v.colors.accent))return false;
    Node frame{};frame.flex_grow=1;frame.min_height=px(0);frame.border=all(px(1));
    frame.overflow_x=Overflow::Clip;frame.overflow_y=Overflow::Clip;
    if(!skinned_panel_create(v,right,4)||!atlas_panel_create(v,right,5)||!spawn(v,right,6,frame,&v.preview_frame)||!paint(v,v.preview_frame,v.colors.canvas,true))return false;
    Node im{};im.position_type=PositionType::Absolute;im.left=px(0);im.top=px(0);im.width=px(0);im.height=px(0);
    if(!spawn(v,v.preview_frame,0,im,&v.image)||!add(v,v.image,v.ids.image,ImageNode{})||
       !add(v,v.image,v.ids.visibility,Visibility{false}))return false;
    if(!package_panel_create(v,v.root,3)||!conversion_panel_create(v,v.root,4)||!path_picker::picker_create(v.picker,{v.world,v.tree,v.ids,v.font,v.colors},v.root,100,4096)||!selected_metadata(v)||!status(v))return false;
    v.mode=browser->pack?ViewMode::browse:ViewMode::package;
    return display(v,v.browse_body,v.mode==ViewMode::browse)&&display(v,v.packages.body,v.mode==ViewMode::package)&&display(v,v.packages.conversion,v.mode==ViewMode::conversion);
}
void view_destroy(View *v){
    if(!v)return;
    path_picker::picker_destroy(v->picker);ui_tree_destroy(v->tree);ecs_destroy(v->world);*v={};
}
bool view_install_mount(View &v,Browser *browser,Preview *preview,const char *path){
    if(!browser||!preview)return false;
    v.browser=browser;v.preview=preview;v.packages.mounted_path=path;
    v.packages.dirty=true;v.dirty=true;v.orbit_drag=false;v.atlas.picking=false;
    return clear_row_text(v)&&virtual_dataset(v,v.list,browser->count)&&selected_metadata(v)&&status(v)&&package_panel_sync(v)&&
           set(v,v.image,v.ids.visibility,Visibility{false})&&set(v,v.image,v.ids.image,ImageNode{});
}
bool view_layout(View &v,ui::UiRect viewport){
    if(!package_panel_sync(v)||!path_picker::picker_sync(v.picker)||!skinned_panel_sync(v)||!atlas_panel_sync(v))return false;
    if(!layout_once(v,viewport))return false;
    if(v.mode!=ViewMode::browse)return true;
    if(v.dirty){if(!selected_metadata(v)||!status(v))return false;v.dirty=false;}
    const auto *frame=get<ComputedNode>(v,v.preview_frame,v.ids.computed);
    if(!frame)return false;
    const auto box=frame->content;const auto preview=v.preview->image;
    bool show=v.preview->state==PREVIEW_READY&&preview.texture&&preview.width>0&&preview.height>0&&box.width>0&&box.height>0;
    bool relayout=false;
    if(show){
        float w{},h{};
        if(preview.uv[2]==1&&preview.uv[3]==1){
            // Preserve the original full-image layout, including float rounding.
            const float scale=fminf(box.width/preview.width,box.height/preview.height);
            w=preview.width*scale;h=preview.height*scale;
        }else{
            const double iw=double(preview.width)*preview.uv[2],ih=double(preview.height)*preview.uv[3];
            if(!(iw>0&&ih>0&&isfinite(iw)&&isfinite(ih)))return false;
            const double scale=fmin(box.width/iw,box.height/ih);
            // Extremely narrow authored UVs still get one visible logical pixel.
            w=float(fmax(fmin(1.0,box.width),iw*scale));h=float(fmax(fmin(1.0,box.height),ih*scale));
        }
        const float x=(box.width-w)*.5f,y=(box.height-h)*.5f;
        const auto *old=get<Node>(v,v.image,v.ids.node);const auto *image=get<ImageNode>(v,v.image,v.ids.image);
        if(!old||!image)return false;
        if(old->left.value!=x||old->top.value!=y||old->width.value!=w||old->height.value!=h){
            Node im{};im.position_type=PositionType::Absolute;im.left=px(x);im.top=px(y);im.width=px(w);im.height=px(h);
            if(!set(v,v.image,v.ids.node,im))return false;
            relayout=true;
        }
        const UiRect uv{preview.uv[0],preview.flip_y?preview.uv[1]+preview.uv[3]:preview.uv[1],preview.uv[2],preview.flip_y?-preview.uv[3]:preview.uv[3]};
        if(image->texture!=preview.texture||image->intrinsic.x!=w||image->intrinsic.y!=h||
           image->uv.x!=uv.x||image->uv.y!=uv.y||image->uv.width!=uv.width||image->uv.height!=uv.height){
            if(!set(v,v.image,v.ids.image,ImageNode{preview.texture,uv,{w,h},{1,1,1,1}}))return false;
        }
    }
    const auto *visibility=get<Visibility>(v,v.image,v.ids.visibility);if(!visibility)return false;
    if(visibility->visible!=show){if(!set(v,v.image,v.ids.visibility,Visibility{show}))return false;relayout=true;}
    return !relayout||layout_once(v,viewport);
}
bool view_input(View &v,const ui::UiInput &raw){
    const bool composing=ui_tree_preedit_active(v.tree);
    UiTreeRoute route{};
    if(ui_tree_interact(v.tree,raw,&route)!=TREE_OK)return false;
    if(composing&&raw.left_pressed)return true;
    auto in=raw;
    if((composing||raw.preedit.updated)&&!raw.left_pressed)in.keys_pressed&=UI_SHIFT;
    if(v.picker.active)return path_picker::picker_input(v.picker,in,route);
    if(route.layout_required)return true;
    auto mode=v.mode;
    if(clicked(v,v.browse_tab))mode=ViewMode::browse;
    else if(clicked(v,v.package_tab))mode=ViewMode::package;
    else if(clicked(v,v.conversion_tab))mode=ViewMode::conversion;
    const bool switched=mode!=v.mode;
    if(switched){v.mode=mode;v.dirty=true;v.orbit_drag=false;v.atlas.picking=false;
        if(!display(v,v.browse_body,mode==ViewMode::browse)||!display(v,v.packages.body,mode==ViewMode::package)||!display(v,v.packages.conversion,mode==ViewMode::conversion))return false;}
    if(!style_button(v,v.browse_tab,mode==ViewMode::browse)||!style_button(v,v.package_tab,mode==ViewMode::package)||!style_button(v,v.conversion_tab,mode==ViewMode::conversion))return false;
    if(switched)return true;
    if(mode==ViewMode::package)return package_panel_input(v);
    if(mode==ViewMode::conversion)return conversion_panel_input(v);
    if(!skinned_panel_input(v)||!atlas_panel_input(v,in))return false;
    const auto *frame=get<ComputedNode>(v,v.preview_frame,v.ids.computed);
    if(!frame)return false;
    const bool in_preview=inside(frame->content,in.mouse);
    if(in.left_pressed)v.orbit_drag=in_preview;
    if(!in.left_down||(in.keys_pressed&UI_ESCAPE))v.orbit_drag=false;
    if(v.orbit_drag&&!in.left_pressed)preview_orbit(*v.preview,in.mouse.x-v.orbit_mouse.x,in.mouse.y-v.orbit_mouse.y,0);
    v.orbit_mouse=in.mouse;
    if(in_preview&&!route.wheel_consumed)preview_orbit(*v.preview,0,0,in.wheel_y);
    const auto *field=get<TextField>(v,v.search,v.ids.text_field);
    if(!field)return false;
    if(field->changed){browser_filter(*v.browser,v.query);v.dirty=true;if(!virtual_dataset(v,v.list,v.browser->count))return false;}
    else if(clicked(v,v.previous)){if(!virtual_page(v,v.list,-1))return false;}
    else if(clicked(v,v.next)){if(!virtual_page(v,v.list,1))return false;}
    else for(auto row:v.rows)if(clicked(v,row)||(route.keyboard_target==row&&(in.keys_pressed&UI_ENTER))){
        if(const auto *b=virtual_binding(v,v.list,row);b){
            if(v.atlas.picking){
                const auto *entry=browser_item(*v.browser,b->item);
                if(entry&&!atlas_panel_choose(v,*entry))return false;
            }else if(browser_select(*v.browser,b->item)){
                preview_select(*v.preview,browser_selected(*v.browser));v.dirty=true;
            }
            break;
        }
    }
    for(auto row:v.rows)if(const auto *b=virtual_binding(v,v.list,row))if(!style_button(v,row,browser_item(*v.browser,b->item)==browser_selected(*v.browser)||ui_tree_focused(v.tree)==row))return false;
    return style_button(v,v.previous)&&style_button(v,v.next);
}
}
