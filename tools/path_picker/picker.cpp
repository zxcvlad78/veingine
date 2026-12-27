#include "picker.hpp"
#include "../common/virtual_widgets.hpp"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
namespace veingine::tools::path_picker {
namespace {
using namespace widgets;
constexpr float row_height=26;
void message(Picker &p,const char *s){snprintf(p.message,sizeof(p.message),"%s",s);p.dirty=true;}
void error_message(Picker &p,int error){
    if(error==ELOOP)message(p,"Symlink traversal refused. Enter a real directory.");
    else if(error==ENOENT)message(p,"Directory not found. Enter another path.");
    else if(error==EACCES)message(p,"Directory access denied.");
    else{snprintf(p.message,sizeof(p.message),"Directory scan failed (errno %d).",error);p.dirty=true;}
}
bool reset_edit(Picker &p,EcsEntity e){const auto *f=get<TextField>(p.surface,e,p.surface.ids.text_field);if(!f)return false;TextField next=*f;next.edit={};next.changed=false;next.submitted=false;return set(p.surface,e,p.surface.ids.text_field,next);}
bool set_name(Picker &p,const char *name){snprintf(p.name_text,sizeof(p.name_text),"%s",name);return reset_edit(p,p.name);}
bool set_directory(Picker &p,const char *dir){snprintf(p.directory_text,sizeof(p.directory_text),"%s",dir);return reset_edit(p,p.directory);}
bool begin_scan(Picker &p,const char *path){
    p.selected=UINT32_MAX;p.dirty=true;p.keyboard_selection=false;
    if(!virtual_dataset(p.surface,p.list,0))return false;
    if(scan_active(p.scan)){if(strnlen(path,sizeof(p.pending_directory))==sizeof(p.pending_directory)){message(p,"Path too long.");return true;}
        snprintf(p.pending_directory,sizeof(p.pending_directory),"%s",path);p.queued=true;p.discard_scan=true;message(p,"Waiting for prior scan…");return true;}
    const int err=scan_start(p.scan,path,p.limit);
    if(err){error_message(p,err);return true;}
    message(p,"Reading directory…");return true;
}
bool bind_rows(Picker &p){
    auto &s=p.surface;
    const auto range=virtual_range(s,p.list,p.rows);const auto *model=get<VirtualList>(s,p.list,s.ids.virtual_list);if(!model)return false;
    char summary[sizeof(p.summary_text)];
    snprintf(summary,sizeof(summary),"%u entries%s   |   %u–%u",model->item_count,p.listing.truncated?" (limited)":"",
        range.count?range.first+1:0,range.count?range.last+1:0);
    if(strcmp(summary,p.summary_text)){strcpy(p.summary_text,summary);if(!set_text(s,p.summary,p.summary_text))return false;}
    for(uint32_t i=0;i<row_capacity;++i){
        const auto row=p.rows[i];const auto *binding=get<VirtualRow>(s,row,s.ids.virtual_row);if(!binding)return false;
        const auto *valid=virtual_binding(s,p.list,row);const bool show=valid&&valid->item<p.listing.count;
        if(binding->changed){
            if(show){const auto &e=p.listing.entries[valid->item];const char *kind=e.kind==EntryKind::directory?"[DIR]":e.kind==EntryKind::file?"[FILE]":e.kind==EntryKind::symlink?"[LINK BLOCKED]":"[OTHER BLOCKED]";
                snprintf(p.labels[i],sizeof(p.labels[i]),"%s  %s",kind,e.name);}
            else p.labels[i][0]=0;
            if(!set_text(s,row,p.labels[i]))return false;
            ++p.row_binds;
        }
        if(show&&!style_button(s,row,valid->item==p.selected||ui_tree_focused(s.tree)==row))return false;
    }
    return true;
}
bool close(Picker &p){
    if(scan_active(p.scan))p.discard_scan=true;
    p.queued=false;p.active=false;p.target={};p.focus_list=false;p.keyboard_selection=false;
    return ui_tree_popup_close(p.surface.tree,p.body)==TREE_OK;
}
bool choose_path(Picker &p){
    if(scan_active(p.scan)||p.queued){message(p,"Wait for directory scan.");return true;}
    if(!p.listing.path[0]){message(p,"Open an actual directory first.");return true;}
    char chosen[path_capacity];
    if(p.mode==Mode::existing_directory){
        memcpy(chosen,p.listing.path,strlen(p.listing.path)+1);
    }else{
        if(!name_valid(p.name_text)){message(p,"Enter a single valid file or directory name.");return true;}
        const auto *e=listing_find(p.listing,p.name_text);
        if(e&&(e->kind==EntryKind::symlink||e->kind==EntryKind::other)){message(p,"Symlink and special-file selection refused.");return true;}
        if(p.mode==Mode::existing_file&&(!e||e->kind!=EntryKind::file)){message(p,"Choose an existing regular file.");return true;}
        if(p.mode==Mode::file_path&&e&&e->kind!=EntryKind::file){message(p,"Choose a file name, not a directory.");return true;}
        if(p.mode==Mode::new_directory&&e){message(p,"Choose a new directory name, not an existing entry.");return true;}
        if(!e&&p.listing.truncated){message(p,"Entry limit reached: cannot validate this new name; use the explicit path field.");return true;}
        if(!join_path(p.listing.path,p.name_text,chosen)){message(p,"Selected path is too long.");return true;}
    }
    const auto *f=get<TextField>(p.surface,p.target,p.surface.ids.text_field);
    if(!f||!f->bytes||strlen(chosen)>=f->capacity){message(p,"Path does not fit destination field.");return true;}
    memcpy(f->bytes,chosen,strlen(chosen)+1);if(!reset_edit(p,p.target))return false;
    return close(p);
}
bool activate_row(Picker &p){
    if(scan_active(p.scan)||p.queued||p.selected>=p.listing.count)return true;
    const auto &e=p.listing.entries[p.selected];
    if(e.kind==EntryKind::directory){char dir[path_capacity];if(!join_path(p.listing.path,e.name,dir)){message(p,"Path too long.");return true;}
        return set_directory(p,dir)&&begin_scan(p,dir);}
    if(e.kind!=EntryKind::file){message(p,"Symlink and special-file selection refused.");return true;}
    if(p.mode==Mode::existing_directory||p.mode==Mode::new_directory){message(p,"Select a directory.");return true;}
    return set_name(p,e.name)&&choose_path(p);
}
bool select_row(Picker &p,uint32_t index){
    if(index>=p.listing.count||scan_active(p.scan)||p.queued)return true;
    p.selected=index;p.dirty=true;
    const auto &e=p.listing.entries[index];
    if(e.kind==EntryKind::file&&(p.mode==Mode::existing_file||p.mode==Mode::file_path)){if(!set_name(p,e.name))return false;}
    return true;
}
bool initial_paths(Picker &p,const char *initial){
    char absolute[path_capacity];
    if(!initial||!*initial){if(!absolute_path(".",absolute))return false;return set_name(p,"")&&set_directory(p,absolute)&&begin_scan(p,absolute);}
    if(!absolute_path(initial,absolute))return false;
    if(p.mode==Mode::existing_directory)return set_name(p,"")&&set_directory(p,absolute)&&begin_scan(p,absolute);
    char parent[path_capacity];const char *leaf=strrchr(absolute,'/');
    if(!leaf)return false;
    if(!leaf[1])return set_name(p,"")&&set_directory(p,absolute)&&begin_scan(p,absolute);
    if(!parent_path(absolute,parent)||!name_valid(leaf+1))return false;
    return set_name(p,leaf+1)&&set_directory(p,parent)&&begin_scan(p,parent);
}
}
bool picker_create(Picker &p,const widgets::Surface &surface,ecs::EcsEntity parent,int order,uint32_t limit){
    if(p.body.generation||!limit)return false;
    p.surface=surface;p.limit=limit;auto &s=p.surface;
    Node popup=panel();popup.position_type=PositionType::Absolute;popup.left=percent(8);popup.top=percent(7);popup.width=percent(84);popup.height=percent(86);
    EcsEntity title{},path_row{},name_row{},nav{},footer{};
    Node bar=h(35);bar.column_gap=px(8);
    if(!spawn(s,parent,order,popup,&p.body)||!paint(s,p.body,s.colors.panel,true)||!add(s,p.body,s.ids.popup,Popup{false,true,false,true})||
       !label(s,p.body,0,&title,"SELECT PATH",18,s.colors.accent,24)||!spawn(s,p.body,1,bar,&path_row)||
       !button(s,path_row,0,&p.up,"Up",35,62)||!field(s,path_row,1,&p.directory,p.directory_text,sizeof(p.directory_text))||
       !button(s,path_row,2,&p.go,"Go",35,62)||!label(s,p.body,2,&p.summary,"",14,s.colors.muted,22))return false;
    const auto stretch=[&](EcsEntity e){const auto *old=get<Node>(s,e,s.ids.node);if(!old)return false;Node n=*old;n.flex_grow=1;n.min_width=px(0);return set(s,e,s.ids.node,n);};
    if(!stretch(p.directory))return false;
    Node list{};list.flex_direction=FlexDirection::Column;list.flex_grow=1;list.min_height=px(0);list.overflow_x=Overflow::Clip;list.overflow_y=Overflow::Scroll;list.max_height=px((row_capacity-1)*row_height);
    if(!spawn(s,p.body,3,list,&p.list)||!virtual_list(s,p.list,0,row_height))return false;
    for(uint32_t i=0;i<row_capacity;++i)if(!button(s,p.list,int(i),&p.rows[i],"",row_height)||!virtual_row(s,p.rows[i]))return false;
    if(!spawn(s,p.body,4,bar,&nav)||!button(s,nav,0,&p.previous,"< Previous",35,110)||!button(s,nav,1,&p.next,"Next >",35,100)||
       !spawn(s,p.body,5,bar,&name_row)||!field(s,name_row,0,&p.name,p.name_text,sizeof(p.name_text))||!stretch(p.name)||
       !label(s,p.body,6,&p.status,"",14,s.colors.muted,23)||!spawn(s,p.body,7,bar,&footer)||
       !button(s,footer,0,&p.choose,"Choose path",35,150)||!button(s,footer,1,&p.cancel,"Cancel",35,100))return false;
    return true;
}
bool picker_open(Picker &p,ecs::EcsEntity target,Mode mode){
    if(p.active)return false;
    auto &s=p.surface;const auto *f=get<TextField>(s,target,s.ids.text_field);
    if(!f||!f->bytes||!f->capacity||strnlen(f->bytes,f->capacity)==f->capacity)return false;
    p.target=target;p.mode=mode;p.active=true;p.selected=UINT32_MAX;p.keyboard_selection=false;p.dirty=true;
    listing_destroy(p.listing);
    if(!display(s,p.name,mode!=Mode::existing_directory)||!set_text(s,p.choose,mode==Mode::existing_directory?"Choose directory":"Choose path"))return false;
    if(!initial_paths(p,f->bytes)){message(p,"Invalid initial path. Enter a directory.");if(!set_directory(p,""))return false;}
    return ui_tree_popup_open(s.tree,p.body)==TREE_OK;
}
bool picker_sync(Picker &p){
    int err{};Listing next{};
    if(scan_poll(p.scan,&next,&err)){
        if(!p.discard_scan&&p.active){
            if(err){listing_destroy(p.listing);p.selected=UINT32_MAX;error_message(p,err);}
            else{listing_destroy(p.listing);p.listing=next;next={};p.selected=UINT32_MAX;
                if(!virtual_dataset(p.surface,p.list,p.listing.count)){listing_destroy(next);return false;}
                if(!set_directory(p,p.listing.path)){listing_destroy(next);return false;}
                p.focus_list=true;message(p,p.listing.truncated?"Directory entry limit reached. Refine path.":"Select a row; Enter opens it. Choose commits only the path.");}
        }
        listing_destroy(next);p.discard_scan=false;
        if(p.queued&&p.active){p.queued=false;if(!begin_scan(p,p.pending_directory))return false;}
    }
    if(p.active&&p.dirty){p.dirty=false;return set_text(p.surface,p.status,p.message);}
    return true;
}
bool picker_layout(Picker &p){
    if(!p.active)return true;
    auto &s=p.surface;
    if(p.focus_list){p.focus_list=false;const auto first=virtual_item_row(s,p.list,p.rows,0);if(first.generation&&ui_tree_focus(s.tree,first)!=TREE_OK)return false;}
    if(p.keyboard_selection){p.keyboard_selection=false;
        const auto focus=ui_tree_focused(s.tree);if(focus.generation)if(const auto *b=virtual_binding(s,p.list,focus);b&&!select_row(p,b->item))return false;
    }
    return bind_rows(p);
}
bool picker_input(Picker &p,const ui::UiInput &in,const ui::UiTreeRoute &route){
    if(!p.active)return true;
    if(route.closed_popup==p.body){p.active=false;p.target={};p.keyboard_selection=false;p.queued=false;p.discard_scan=scan_active(p.scan);p.focus_list=false;return true;}
    auto &s=p.surface;
    const bool navigation=(in.keys_pressed&(UI_UP|UI_DOWN|UI_HOME|UI_END))!=0;
    if(route.layout_required){if(navigation)p.keyboard_selection=true;return true;}
    if(clicked(s,p.cancel))return close(p);
    const auto *dir=get<TextField>(s,p.directory,s.ids.text_field),*name=get<TextField>(s,p.name,s.ids.text_field);
    if(!dir||!name)return false;
    if(clicked(s,p.go)||dir->submitted)return begin_scan(p,p.directory_text);
    if(clicked(s,p.up)){
        char up[path_capacity];if(!parent_path(p.listing.path,up)){message(p,"No parent directory.");return true;}
        return set_directory(p,up)&&begin_scan(p,up);
    }
    if(clicked(s,p.choose)||(p.mode!=Mode::existing_directory&&name->submitted))return choose_path(p);
    if(scan_active(p.scan)||p.queued)return true;
    if(navigation&&route.focused.generation){
        if(const auto *b=virtual_binding(s,p.list,route.focused);b&&!select_row(p,b->item))return false;
    }
    if(route.keyboard_target.generation&&(in.keys_pressed&UI_ENTER)){
        if(const auto *b=virtual_binding(s,p.list,route.keyboard_target);b){if(!select_row(p,b->item))return false;return activate_row(p);}
    }
    if(clicked(s,p.previous)){if(!virtual_page(s,p.list,-1))return false;}
    else if(clicked(s,p.next)){if(!virtual_page(s,p.list,1))return false;}
    else for(auto row:p.rows)if(clicked(s,row))if(const auto *b=virtual_binding(s,p.list,row)){
        const bool again=p.selected==b->item;if(!select_row(p,b->item))return false;
        if(again)return activate_row(p);
        break;
    }
    if(!style_button(s,p.up)||!style_button(s,p.go)||!style_button(s,p.previous)||!style_button(s,p.next)||!style_button(s,p.choose)||!style_button(s,p.cancel))return false;
    for(auto row:p.rows)if(const auto *b=virtual_binding(s,p.list,row))if(!style_button(s,row,b->item==p.selected||ui_tree_focused(s.tree)==row))return false;
    return true;
}
void picker_destroy(Picker &p){scan_destroy(p.scan);listing_destroy(p.listing);p={};}
}
