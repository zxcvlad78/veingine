#include "package_panel.hpp"
#include "view_widgets.hpp"
#include <errno.h>
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
using namespace widgets;
bool labeled_field(View &v,EcsEntity parent,int order,const char *name,EcsEntity *out,EcsEntity *browse,char *path,size_t capacity){
    EcsEntity row{},caption{};Node n=h(35);n.column_gap=px(9);
    Node title=h(35);title.width=px(176);
    if(!spawn(v,parent,order,n,&row)||!spawn(v,row,0,title,&caption)||!text(v,caption,name,15,v.colors.muted)||
       !field(v,row,1,out,path,capacity)||!button(v,row,2,browse,"Browse…",35,100))return false;
    const auto *old=get<Node>(v,*out,v.ids.node);if(!old)return false;Node edit=*old;edit.flex_grow=1;edit.min_width=px(0);return set(v,*out,v.ids.node,edit);
}
}
bool package_panel_create(View &v,ecs::EcsEntity parent,int order){
    auto &p=v.packages;Node body=panel();body.display=Display::None;body.flex_grow=1;
    EcsEntity heading{},note{},nav{},unpack_nav{},mount_label{};
    if(!spawn(v,parent,order,body,&p.body)||!paint(v,p.body,v.colors.panel,true)||
       !label(v,p.body,0,&heading,"PACKAGE OPERATIONS",17,v.colors.accent)||
       !label(v,p.body,1,&note,"Manifest: canonical relative asset keys, one per line. No directory scan.",15,v.colors.muted)||
       !labeled_field(v,p.body,2,"Source root",&p.root,&p.browse_root,p.source_path,sizeof(p.source_path))||
       !labeled_field(v,p.body,3,"Manifest file",&p.manifest,&p.browse_manifest,p.manifest_path,sizeof(p.manifest_path))||
       !labeled_field(v,p.body,4,"Archive path",&p.archive,&p.browse_archive,p.archive_path,sizeof(p.archive_path)))return false;
    Node actions=h(34);actions.column_gap=px(8);
    if(!spawn(v,p.body,5,actions,&nav)||!button(v,nav,0,&p.pack,"Pack new archive",34,158)||
       !button(v,nav,1,&p.open,"Open archive",34,144)||
       !label(v,p.body,6,&mount_label,"CURRENTLY MOUNTED",15,v.colors.accent,24)||
       !label(v,p.body,7,&p.mounted,"",15,v.colors.text,26)||
       !labeled_field(v,p.body,8,"New extract directory",&p.directory,&p.browse_directory,p.directory_path,sizeof(p.directory_path))||
       !spawn(v,p.body,9,actions,&unpack_nav)||!button(v,unpack_nav,0,&p.unpack,"Unpack mounted",34,174)||
       !button(v,unpack_nav,1,&p.verify,"Verify mounted",34,154)||
       !label(v,p.body,10,&p.status,p.message,15,v.colors.accent,28))return false;
    const ecs::EcsEntity buttons[]{p.pack,p.open,p.unpack,p.verify};for(auto button:buttons)if(!add(v,button,v.ids.disabled,Disabled{false}))return false;
    return true;
}
bool conversion_panel_create(View &v,ecs::EcsEntity parent,int order){
    auto &p=v.packages;Node body=panel();body.display=Display::None;body.flex_grow=1;
    EcsEntity heading{},note{},limits{},actions{};
    if(!spawn(v,parent,order,body,&p.conversion)||!paint(v,p.conversion,v.colors.panel,true)||
       !label(v,p.conversion,0,&heading,"MESH CONVERSION",17,v.colors.accent)||
       !label(v,p.conversion,1,&note,"Static triangle geometry only: positions, normals, UVs and winding.",15,v.colors.muted)||
       !label(v,p.conversion,2,&limits,"No colors, materials, animation or skin. OBJ imports expand triangle corners.",15,v.colors.muted)||
       !labeled_field(v,p.conversion,3,"Existing source",&p.mesh_source,&p.browse_mesh_source,p.mesh_source_path,sizeof(p.mesh_source_path))||
       !labeled_field(v,p.conversion,4,"New output",&p.mesh_output,&p.browse_mesh_output,p.mesh_output_path,sizeof(p.mesh_output_path)))return false;
    Node row=h(34);row.column_gap=px(8);
    if(!spawn(v,p.conversion,5,row,&actions)||!button(v,actions,0,&p.import_obj,"Import .obj to .mesh",34,200)||
       !button(v,actions,1,&p.export_obj,"Export .mesh to .obj",34,200)||
       !label(v,p.conversion,6,&p.conversion_status,p.message,15,v.colors.accent,28))return false;
    return add(v,p.import_obj,v.ids.disabled,Disabled{false})&&add(v,p.export_obj,v.ids.disabled,Disabled{false});
}
bool conversion_panel_input(View &v){
    auto &p=v.packages;
    if(clicked(v,p.browse_mesh_source))return path_picker::picker_open(v.picker,p.mesh_source,path_picker::Mode::existing_file);
    if(clicked(v,p.browse_mesh_output))return path_picker::picker_open(v.picker,p.mesh_output,path_picker::Mode::file_path);
    if(!p.busy){if(clicked(v,p.import_obj))p.request=PackageAction::import_obj;
        else if(clicked(v,p.export_obj))p.request=PackageAction::export_obj;}
    const ecs::EcsEntity buttons[]{p.import_obj,p.export_obj};
    for(auto b:buttons){const auto *disabled=get<Disabled>(v,b,v.ids.disabled);
        if(!disabled||!set(v,b,v.ids.text_color,TextColor{disabled->disabled?v.colors.muted:v.colors.text})||!style_button(v,b))return false;}
    return style_button(v,p.browse_mesh_source)&&style_button(v,p.browse_mesh_output);
}
bool package_panel_sync(View &v){
    auto &p=v.packages;if(!p.dirty)return true;
    p.dirty=false;
    if(!set_text(v,p.mounted,p.mounted_path?p.mounted_path:"(none)")||!set_text(v,p.status,p.message)||!set_text(v,p.conversion_status,p.message))return false;
    const ecs::EcsEntity buttons[]{p.pack,p.open,p.unpack,p.verify,p.import_obj,p.export_obj};
    for(auto b:buttons){const bool requires_mount=b==p.unpack||b==p.verify;
        if(!set(v,b,v.ids.disabled,Disabled{p.busy||(requires_mount&&!p.mounted_path)}))return false;
    }
    return true;
}
bool package_panel_input(View &v){
    auto &p=v.packages;
    namespace paths=path_picker;
    if(clicked(v,p.browse_root))return paths::picker_open(v.picker,p.root,paths::Mode::existing_directory);
    if(clicked(v,p.browse_manifest))return paths::picker_open(v.picker,p.manifest,paths::Mode::existing_file);
    if(clicked(v,p.browse_archive))return paths::picker_open(v.picker,p.archive,paths::Mode::file_path);
    if(clicked(v,p.browse_directory))return paths::picker_open(v.picker,p.directory,paths::Mode::new_directory);
    if(!p.busy){if(clicked(v,p.pack))p.request=PackageAction::pack;
        else if(clicked(v,p.open))p.request=PackageAction::open;
        else if(clicked(v,p.unpack))p.request=PackageAction::unpack;
        else if(clicked(v,p.verify))p.request=PackageAction::verify;}
    const ecs::EcsEntity buttons[]{p.pack,p.open,p.unpack,p.verify};
    for(auto b:buttons){const auto *disabled=get<Disabled>(v,b,v.ids.disabled);
        if(!disabled||!set(v,b,v.ids.text_color,TextColor{disabled->disabled?v.colors.muted:v.colors.text})||!style_button(v,b))return false;}
    return style_button(v,p.browse_root)&&style_button(v,p.browse_manifest)&&style_button(v,p.browse_archive)&&style_button(v,p.browse_directory);
}
PackageRequest package_panel_take(PackagePanel &p){
    PackageRequest r{};r.action=p.request;p.request=PackageAction::none;
    if(r.action==PackageAction::pack){memcpy(r.root,p.source_path,sizeof(r.root));memcpy(r.manifest,p.manifest_path,sizeof(r.manifest));}
    if(r.action==PackageAction::pack||r.action==PackageAction::open)memcpy(r.path,p.archive_path,sizeof(r.path));
    else if(r.action==PackageAction::unpack)memcpy(r.path,p.directory_path,sizeof(r.path));
    else if(r.action==PackageAction::import_obj||r.action==PackageAction::export_obj){memcpy(r.root,p.mesh_source_path,sizeof(r.root));memcpy(r.path,p.mesh_output_path,sizeof(r.path));}
    return r;
}
void package_panel_result(PackagePanel &p,PackageAction action,assets::AssetError error){
    p.busy=false;p.dirty=true;p.last_action=action;p.last_result=error;
    const char *name=package_action_name(action);
    if(error.status==assets::ASSET_OK){snprintf(p.message,sizeof(p.message),"%s completed.",name);return;}
    if(error.status==assets::ASSET_IO&&error.detail==EEXIST)snprintf(p.message,sizeof(p.message),"%s refused: destination already exists. Nothing overwritten.",name);
    else if(error.status==assets::ASSET_INVALID)snprintf(p.message,sizeof(p.message),"%s refused: invalid or missing path / manifest.",name);
    else if(error.status==assets::ASSET_DECODE)snprintf(p.message,sizeof(p.message),"%s refused: malformed or unsupported geometry/archive (detail %d).",name,error.detail);
    else snprintf(p.message,sizeof(p.message),"%s failed (status %u, detail %d). Existing outputs unchanged.",name,unsigned(error.status),error.detail);
}
void package_panel_busy(PackagePanel &p,PackageAction action){
    p.busy=true;p.dirty=true;snprintf(p.message,sizeof(p.message),"%s running… close waits for completion; no mid-write cancel.",package_action_name(action));
}
}
