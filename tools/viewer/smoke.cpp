#include "app.hpp"
#include "smoke_support.hpp"
#include "atlas_smoke.hpp"
#include "../common/virtual_widgets.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/graphics/device.hpp"
#include <limits.h>
#include <math.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace veingine::tools::viewer {
namespace a=assets;namespace g=graphics;namespace pl=platform;namespace u=ui;namespace gl=ui_gl;
namespace smoke_support {
bool click(App &app,ecs::EcsEntity e){
    const auto *n=static_cast<const u::ComputedNode *>(ecs::ecs_get_const(app.view.world,e,app.view.ids.computed));
    if(!n||!n->laid_out)return false;
    const u::UiPoint p{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
    const bool edges[]{true,false};for(bool down:edges){ // avoid any synthesized model state: deliver normal SDL edge
        const auto ev=examples::ui_button_event(p,down);u::UiInput in{};
        if(examples::ui_event(app.input,ev,&in)!=examples::UiEventKind::input||!dispatch(app,in))return false;
    }
    return true;
}
bool type_field(App &app,ecs::EcsEntity field,const char *key,char *buffer,size_t capacity){
    if(strlen(key)>=capacity||!view_layout(app.view,viewport(app))||!click(app,field))return false;
    SDL_Event all{};all.type=SDL_EVENT_KEY_DOWN;all.key.key=SDLK_A;all.key.mod=SDL_KMOD_CTRL;
    u::UiInput in{};
    if(examples::ui_event(app.input,all,&in)!=examples::UiEventKind::input||!dispatch(app,in))return false;
    if(*key){
        // Use the real path/search field and exact committed buffer; editing
        // text and IME Enter must not filter, open, convert or navigate.
        char before[package_path_capacity]{};if(capacity>sizeof(before))return false;
        memcpy(before,buffer,strlen(buffer)+1);
        const auto count=app.view.browser->count;const auto mode=app.view.mode;
        SDL_Event edit{};edit.type=SDL_EVENT_TEXT_EDITING;edit.edit.text=key;edit.edit.start=0;edit.edit.length=1;
        if(examples::ui_event(app.input,edit,&in)!=examples::UiEventKind::input||!dispatch(app,in)||
           !u::ui_tree_preedit_active(app.view.tree)||strcmp(buffer,before)||!draw(app))return false;
        SDL_Event enter{};enter.type=SDL_EVENT_KEY_DOWN;enter.key.scancode=SDL_SCANCODE_RETURN;
        if(examples::ui_event(app.input,enter,&in)!=examples::UiEventKind::input||!dispatch(app,in)||
           !u::ui_tree_preedit_active(app.view.tree)||strcmp(buffer,before)||app.view.mode!=mode||
           app.view.browser->count!=count||package_job_active(app.package_job))return false;
        u::UiTextInputArea area{};SDL_Rect native{};int cursor{};
        if(!u::ui_tree_text_input_area(app.view.tree,&area)||!SDL_GetTextInputArea(app.window.handle,&native,&cursor)||
           native.w<=0||cursor<0||cursor>native.w)return false;
    }
    SDL_Event text{};text.type=SDL_EVENT_TEXT_INPUT;text.text.text=key;
    if(examples::ui_event(app.input,text,&in)!=examples::UiEventKind::input||!dispatch(app,in))return false;
    return !u::ui_tree_preedit_active(app.view.tree)&&!strcmp(buffer,key)&&view_layout(app.view,viewport(app));
}
bool search(App &app,const char *key){return type_field(app,app.view.search,key,app.view.query,sizeof(app.view.query));}
bool capture(App &app,const char *path,uint64_t *signature,bool require_preview){
    if(app.pw<=0||app.ph<=0||app.pw>INT_MAX/4||size_t(app.pw)>SIZE_MAX/4/size_t(app.ph))return false;
    size_t bytes=size_t(app.pw)*app.ph*4;
    auto *pixels=static_cast<uint8_t *>(malloc(bytes));if(!pixels)return false;
    bool ok=g::read_rgba({0,0,app.pw,app.ph},pixels,bytes,&app.error);
    if(ok&&path){auto *surface=SDL_CreateSurfaceFrom(app.pw,app.ph,SDL_PIXELFORMAT_RGBA32,pixels,app.pw*4);
        ok=surface&&SDL_FlipSurface(surface,SDL_FLIP_VERTICAL)&&SDL_SaveBMP(surface,path);if(surface)SDL_DestroySurface(surface);}
    // The preview must actually have nonuniform RGB pixels, not merely a ready handle.
    const auto *im=static_cast<const u::ComputedNode *>(ecs::ecs_get_const(app.view.world,app.view.image,app.view.ids.computed));
    if(!require_preview){free(pixels);return ok;}
    if(ok&&im&&im->visible){
        int x0=int(im->rect.x*app.pw/app.w),x1=int((im->rect.x+im->rect.width)*app.pw/app.w);
        int y0=app.ph-int((im->rect.y+im->rect.height)*app.ph/app.h),y1=app.ph-int(im->rect.y*app.ph/app.h);
        if(x0<0)x0=0;
        if(y0<0)y0=0;
        if(x1>app.pw)x1=app.pw;
        if(y1>app.ph)y1=app.ph;
        if(x0>=x1||y0>=y1)ok=false;
        else{const auto *first=pixels+(size_t(y0)*app.pw+x0)*4;size_t different=0;
            uint64_t hash=UINT64_C(14695981039346656037);
            for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){const auto *p=pixels+(size_t(y)*app.pw+x)*4;
                different+=memcmp(first,p,3)!=0;for(int c=0;c<3;++c){hash^=p[c];hash*=UINT64_C(1099511628211);}}
            if(signature)*signature=hash;
            ok=different>100;}
    }else ok=false;
    free(pixels);return ok;
}
bool select_ready(App &app,const char *key){
    if(!search(app,key)||app.mount->browser.count!=1||!click(app,app.view.rows[0]))return false;
    for(unsigned i=0;i<5000;++i){if(!draw(app))return false;if(app.mount->preview.state!=PREVIEW_LOADING)break;SDL_Delay(1);}
    const auto *entry=browser_selected(app.mount->browser);
    return entry&&!strcmp(entry->key,key)&&app.mount->preview.state==PREVIEW_READY;
}
bool key(App &app,SDL_Keycode code){SDL_Event event{};event.type=SDL_EVENT_KEY_DOWN;event.key.key=code;u::UiInput input{};
    return examples::ui_event(app.input,event,&input)==examples::UiEventKind::input&&dispatch(app,input)&&draw(app);}
} // namespace smoke_support
using namespace smoke_support;
namespace {
bool orbit_smoke(App &app){
    uint64_t before{},rotated{},zoomed{};
    if(!capture(app,nullptr,&before))return false;
    const auto *n=static_cast<const u::ComputedNode *>(ecs::ecs_get_const(app.view.world,app.view.image,app.view.ids.computed));
    if(!n||!n->visible)return false;
    const u::UiPoint p{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
    // Same mouse event adapter, capture and frame snapshot as the interactive path.
    SDL_Event event=examples::ui_button_event(p,true);u::UiInput input{};
    if(examples::ui_event(app.input,event,&input)!=examples::UiEventKind::input||!dispatch(app,input))return false;
    event={};event.type=SDL_EVENT_MOUSE_MOTION;event.motion.x=p.x+100;event.motion.y=p.y+24;
    examples::ui_event(app.input,event,&input);
    if(!dispatch(app,examples::ui_snapshot(app.input))||!draw(app)||!capture(app,nullptr,&rotated)||rotated==before)return false;
    event=examples::ui_button_event({p.x+100,p.y+24},false);
    if(examples::ui_event(app.input,event,&input)!=examples::UiEventKind::input||!dispatch(app,input))return false;
    event={};event.type=SDL_EVENT_MOUSE_WHEEL;event.wheel.mouse_x=p.x;event.wheel.mouse_y=p.y;event.wheel.y=2;
    if(examples::ui_event(app.input,event,&input)!=examples::UiEventKind::input||!dispatch(app,input)||!draw(app)||
       !capture(app,nullptr,&zoomed)||zoomed==rotated)return false;
    printf("Viewer orbit: framebuffer changed on drag and wheel (%016llX, %016llX, %016llX)\n",
        static_cast<unsigned long long>(before),static_cast<unsigned long long>(rotated),static_cast<unsigned long long>(zoomed));
    return true;
}
bool fixture_path(char *out,size_t cap,const char *root,const char *name){
    const int n=snprintf(out,cap,"%s/%s",root,name);return n>0&&size_t(n)<cap;
}
bool wait_operation(App &app,ecs::EcsEntity button,PackageAction action,a::AssetStatus expected){
    if(!view_layout(app.view,viewport(app))||!click(app,button))return false;
    for(unsigned i=0;i<5000&&package_job_active(app.package_job);++i){if(!draw(app))return false;SDL_Delay(1);}
    if(package_job_active(app.package_job)||!draw(app))return false;
    const auto &p=app.view.packages;
    printf("Viewer package action %s: %u / %d\n",package_action_name(action),unsigned(p.last_result.status),p.last_result.detail);
    return p.last_action==action&&p.last_result.status==expected;
}
bool corrupt_payload_fixture(const char *source,const char *dest,uint64_t offset){
    // Test only: duplicate the fixture bytes, then change exactly one payload byte using the real TOC offset.
    FILE *in=fopen(source,"rb");if(!in)return false;
    FILE *out=fopen(dest,"wbx");if(!out){fclose(in);return false;}
    unsigned char bytes[65536];size_t n{};bool ok=true;
    while((n=fread(bytes,1,sizeof(bytes),in))!=0)if(fwrite(bytes,1,n,out)!=n){ok=false;break;}
    ok=ok&&!ferror(in)&&offset<=uint64_t(INT64_MAX);fclose(in);
    if(fclose(out)!=0)ok=false;
    if(!ok)return false;
    out=fopen(dest,"r+b");if(!out)return false;
    ok=fseeko(out,off_t(offset),SEEK_SET)==0;
    const int c=ok?fgetc(out):EOF;
    ok=ok&&c!=EOF&&fseeko(out,off_t(offset),SEEK_SET)==0&&fputc(c^1,out)!=EOF;
    return fclose(out)==0&&ok;
}
bool wheel_while_pressed(App &app,ecs::EcsEntity row){
    const auto *n=static_cast<const u::ComputedNode *>(ecs::ecs_get_const(app.view.world,row,app.view.ids.computed));
    if(!n||!n->visible)return false;
    const u::UiPoint p{n->rect.x+n->rect.width*.5f,n->rect.y+n->rect.height*.5f};
    SDL_Event event=examples::ui_button_event(p,true);u::UiInput input{};
    if(examples::ui_event(app.input,event,&input)!=examples::UiEventKind::input||!dispatch(app,input))return false;
    event={};event.type=SDL_EVENT_MOUSE_WHEEL;event.wheel.mouse_x=p.x;event.wheel.mouse_y=p.y;event.wheel.y=-3;
    if(examples::ui_event(app.input,event,&input)!=examples::UiEventKind::input||!dispatch(app,input)||!draw(app))return false;
    event=examples::ui_button_event(p,false);
    return examples::ui_event(app.input,event,&input)==examples::UiEventKind::input&&dispatch(app,input)&&draw(app);
}
bool drag_scrollbar_end(App &app,ecs::EcsEntity rail,ecs::EcsEntity list){
    auto &v=app.view;
    const auto *bar=widgets::get<u::ComputedNode>(v,rail,v.ids.computed);
    const auto *target=widgets::get<u::ComputedNode>(v,list,v.ids.computed);
    const auto *control=widgets::get<u::Scrollbar>(v,rail,v.ids.scrollbar);
    const auto *scroll=widgets::get<u::ScrollPosition>(v,list,v.ids.scroll);
    if(!bar||!target||!control||!scroll||!bar->visible||target->max_scroll.y<=0||scroll->y!=0)return false;
    const float h=bar->content.height,maximum=target->max_scroll.y;
    const float thumb=float(fmin(h,fmax(control->min_thumb,double(h)*target->content.height/(double(target->content.height)+maximum))));
    const u::UiPoint start{bar->content.x+bar->content.width*.5f,bar->content.y+thumb*.5f};
    const u::UiPoint end{start.x,bar->content.y+h+1};
    const auto offset_is=[&](float value){const auto *current=widgets::get<u::ScrollPosition>(v,list,v.ids.scroll);return current&&current->y==value;};
    auto event=examples::ui_button_event(start,true);u::UiInput input{};
    if(examples::ui_event(app.input,event,&input)!=examples::UiEventKind::input||!dispatch(app,input)||
       !offset_is(0))return false;
    event={};event.type=SDL_EVENT_MOUSE_MOTION;event.motion.x=end.x;event.motion.y=end.y;
    examples::ui_event(app.input,event,&input);
    if(!dispatch(app,examples::ui_snapshot(app.input))||!draw(app)||
       !offset_is(maximum))return false;
    event=examples::ui_button_event(end,false);
    return examples::ui_event(app.input,event,&input)==examples::UiEventKind::input&&dispatch(app,input)&&draw(app)&&
        u::ui_tree_focused(v.tree)==rail&&offset_is(maximum);
}
bool picker_wait(App &app){
    for(unsigned i=0;i<5000&&path_picker::scan_active(app.view.picker.scan);++i){if(!draw(app))return false;SDL_Delay(1);}
    return !path_picker::scan_active(app.view.picker.scan)&&draw(app);
}
bool picker_choose_file(App &app,const char *name){
    auto &p=app.view.picker;
    for(uint32_t i=0;i<p.listing.count;++i)if(!strcmp(p.listing.entries[i].name,name)){
        // The small fixture entry must be present in a real visible pooled row.
        const auto row=widgets::virtual_item_row(p.surface,p.list,p.rows,i);if(!row.generation||!click(app,row))return false;
        return key(app,SDLK_RETURN)&&!p.active;
    }
    return false;
}
bool picker_paths_smoke(App &app,const char *parent,const char *root,const char *manifest,const char *archive,const char *extract,const char *capture_path){
    auto &p=app.view.packages;auto &picker=app.view.picker;
    char with_slash[package_path_capacity];const int n=snprintf(with_slash,sizeof(with_slash),"%s/",parent);if(n<0||size_t(n)>=sizeof(with_slash))return false;
    // Select a real directory with keyboard, not by writing the final field.
    if(!type_field(app,p.root,parent,p.source_path,sizeof(p.source_path))||!click(app,p.browse_root)||!picker.active||!picker_wait(app)||
       !key(app,SDLK_HOME)||!key(app,SDLK_RETURN)||!picker_wait(app)||strcmp(picker.listing.path,root)||
       !click(app,picker.choose)||picker.active||strcmp(p.source_path,root))return false;
    // Cancel/blocked directory link cannot modify the underlying root field.
    if(!click(app,p.browse_root)||!picker_wait(app))return false;
    char blocked[package_path_capacity];if(!fixture_path(blocked,sizeof(blocked),parent,"directory-link")||
       !type_field(app,picker.directory,blocked,picker.directory_text,sizeof(picker.directory_text))||!click(app,picker.go)||!picker_wait(app)||
       !strstr(picker.message,"Symlink traversal refused")||!key(app,SDLK_ESCAPE)||picker.active||strcmp(p.source_path,root))return false;
    // Open a path field with a parent only, then choose actual file row and Enter.
    if(!type_field(app,p.manifest,with_slash,p.manifest_path,sizeof(p.manifest_path))||!click(app,p.browse_manifest)||!picker_wait(app)||
       !picker_choose_file(app,"manifest.txt")||strcmp(p.manifest_path,manifest))return false;
    // New output path is committed, not created, from the explicit directory + name.
    if(!type_field(app,p.archive,with_slash,p.archive_path,sizeof(p.archive_path))||!click(app,p.browse_archive)||!picker_wait(app))return false;
    // 4K logical layout (not a GPU performance claim): bounded pool cannot overflow.
    if(!view_layout(app.view,{0,0,3840,2160})||widgets::virtual_range(picker.surface,picker.list,picker.rows).count>path_picker::row_capacity||
       !view_layout(app.view,viewport(app)))return false;
    auto range=widgets::virtual_range(picker.surface,picker.list,picker.rows);const auto binds=picker.row_binds;
    const auto first_row=widgets::virtual_item_row(picker.surface,picker.list,picker.rows,0);
    if(picker.listing.count<=range.count||!first_row.generation||!wheel_while_pressed(app,first_row)||
       widgets::virtual_range(picker.surface,picker.list,picker.rows).first==0||picker.selected!=UINT32_MAX)return false;
    const auto wheel_binds=picker.row_binds-binds;
    if(!wheel_binds||wheel_binds>=path_picker::row_capacity||!click(app,picker.previous)||!draw(app)||
       widgets::virtual_range(picker.surface,picker.list,picker.rows).first!=0||!type_field(app,picker.name,"out.vngpck",picker.name_text,sizeof(picker.name_text)))return false;
    if(!drag_scrollbar_end(app,picker.list_bar,picker.list)||widgets::virtual_range(picker.surface,picker.list,picker.rows).last!=picker.listing.count-1||
       picker.selected!=UINT32_MAX||!key(app,SDLK_HOME)||widgets::virtual_range(picker.surface,picker.list,picker.rows).first!=0||picker.selected!=UINT32_MAX)return false;
    puts("Picker scrollbar: SDL thumb drag to end and Home, no row selection PASS");
    const auto idle=picker.row_binds,layouts=app.view.layout_passes;
    for(int i=0;i<3;++i)if(!draw(app))return false;
    if(picker.row_binds!=idle||app.view.layout_passes-layouts!=3)return false;
    printf("Picker VirtualList: %u logical entries, %u pooled rows, %llu wheel rebinds, 0 idle rebinds / 3 layouts\n",picker.listing.count,path_picker::row_capacity,static_cast<unsigned long long>(wheel_binds));
    if(capture_path&&(!draw(app)||!capture(app,capture_path,nullptr,false)))return false;
    if(!click(app,picker.choose)||picker.active||strcmp(p.archive_path,archive)||access(archive,F_OK)==0)return false;
    if(!type_field(app,p.directory,with_slash,p.directory_path,sizeof(p.directory_path))||!click(app,p.browse_directory)||!picker_wait(app)||
       !type_field(app,picker.name,"extract",picker.name_text,sizeof(picker.name_text))||!click(app,picker.choose)||picker.active||strcmp(p.directory_path,extract)||access(extract,F_OK)==0)return false;
    printf("Viewer picker: directory keyboard, existing file Enter, new file and directory paths, refused symlink, Escape cancellation; no write on selection.\n");
    return true;
}
bool conversion_smoke(App &app,const Options &opt){
    char source[package_path_capacity],obj[package_path_capacity],roundtrip[package_path_capacity],invalid[package_path_capacity],bad_output[package_path_capacity],link[package_path_capacity],parent[package_path_capacity];
    if(!fixture_path(source,sizeof(source),opt.convert_root,"source.mesh")||!fixture_path(obj,sizeof(obj),opt.convert_root,"export.obj")||
       !fixture_path(roundtrip,sizeof(roundtrip),opt.convert_root,"roundtrip.mesh")||!fixture_path(invalid,sizeof(invalid),opt.convert_root,"invalid.obj")||
       !fixture_path(bad_output,sizeof(bad_output),opt.convert_root,"bad.mesh")||!fixture_path(link,sizeof(link),opt.convert_root,"link.obj"))return false;
    const int n=snprintf(parent,sizeof(parent),"%s/",opt.convert_root);if(n<0||size_t(n)>=sizeof(parent))return false;
    auto &p=app.view.packages;auto &picker=app.view.picker;Mount *before=app.mount;
    if(!click(app,app.view.conversion_tab)||!view_layout(app.view,viewport(app))||app.view.mode!=ViewMode::conversion||
       !type_field(app,p.mesh_source,parent,p.mesh_source_path,sizeof(p.mesh_source_path))||!click(app,p.browse_mesh_source)||!picker_wait(app)||
       !picker_choose_file(app,"source.mesh")||strcmp(p.mesh_source_path,source)||
       !type_field(app,p.mesh_output,parent,p.mesh_output_path,sizeof(p.mesh_output_path))||!click(app,p.browse_mesh_output)||!picker_wait(app)||
       !type_field(app,picker.name,"export.obj",picker.name_text,sizeof(picker.name_text))||!click(app,picker.choose)||picker.active||
       strcmp(p.mesh_output_path,obj)||access(obj,F_OK)==0||
       !wait_operation(app,p.export_obj,PackageAction::export_obj,a::ASSET_OK)||!wait_operation(app,p.export_obj,PackageAction::export_obj,a::ASSET_IO)||p.last_result.detail!=EEXIST||
       !type_field(app,p.mesh_output,link,p.mesh_output_path,sizeof(p.mesh_output_path))||!wait_operation(app,p.export_obj,PackageAction::export_obj,a::ASSET_IO)||p.last_result.detail!=EEXIST||
       !type_field(app,p.mesh_source,obj,p.mesh_source_path,sizeof(p.mesh_source_path))||
       !type_field(app,p.mesh_output,roundtrip,p.mesh_output_path,sizeof(p.mesh_output_path))||
       !wait_operation(app,p.import_obj,PackageAction::import_obj,a::ASSET_OK)||app.mount!=before)return false;
    if(opt.convert_capture&&!capture(app,opt.convert_capture,nullptr,false))return false;
    if(!wait_operation(app,p.import_obj,PackageAction::import_obj,a::ASSET_IO)||p.last_result.detail!=EEXIST||
       !type_field(app,p.mesh_source,invalid,p.mesh_source_path,sizeof(p.mesh_source_path))||
       !type_field(app,p.mesh_output,bad_output,p.mesh_output_path,sizeof(p.mesh_output_path))||
       !wait_operation(app,p.import_obj,PackageAction::import_obj,a::ASSET_DECODE)||access(bad_output,F_OK)==0||
       !click(app,app.view.browse_tab)||app.view.mode!=ViewMode::browse||app.mount!=before)return false;
    printf("Viewer OBJ conversion: real source and destination picker, shared worker, import/export, corrupt and existing destination refused, mount preserved.\n");
    return true;
}
bool operations_smoke(App &app,const Options &opt){
    char root[package_path_capacity],manifest[package_path_capacity],archive[package_path_capacity],extract[package_path_capacity],
         symlink_path[package_path_capacity],bad_manifest[package_path_capacity],bad_archive[package_path_capacity],
         bad_header[package_path_capacity],bad_extract[package_path_capacity],corrupt[package_path_capacity];
    if(!fixture_path(root,sizeof(root),opt.ops_root,"source")||!fixture_path(manifest,sizeof(manifest),opt.ops_root,"manifest.txt")||
       !fixture_path(archive,sizeof(archive),opt.ops_root,"out.vngpck")||!fixture_path(extract,sizeof(extract),opt.ops_root,"extract")||
       !fixture_path(symlink_path,sizeof(symlink_path),opt.ops_root,"output-link")||!fixture_path(bad_manifest,sizeof(bad_manifest),opt.ops_root,"unsafe-manifest.txt")||
       !fixture_path(bad_archive,sizeof(bad_archive),opt.ops_root,"unsafe.vngpck")||!fixture_path(bad_header,sizeof(bad_header),opt.ops_root,"bad-header.vngpck")||
       !fixture_path(bad_extract,sizeof(bad_extract),opt.ops_root,"bad-extract")||!fixture_path(corrupt,sizeof(corrupt),opt.ops_root,"corrupt.vngpck"))return false;
    auto &p=app.view.packages;
    auto set_field=[&](ecs::EcsEntity e,const char *s,char *b){return type_field(app,e,s,b,package_path_capacity);};
    auto act=[&](ecs::EcsEntity e,PackageAction a,a::AssetStatus s){return wait_operation(app,e,a,s);};
    if((app.view.mode!=ViewMode::package&&!click(app,app.view.package_tab))||app.view.mode!=ViewMode::package||
       !picker_paths_smoke(app,opt.ops_root,root,manifest,archive,extract,opt.picker_capture)||
       !act(p.pack,PackageAction::pack,a::ASSET_OK)||!act(p.pack,PackageAction::pack,a::ASSET_IO)||p.last_result.detail!=EEXIST||
       !set_field(p.archive,symlink_path,p.archive_path)||!act(p.pack,PackageAction::pack,a::ASSET_IO)||p.last_result.detail!=EEXIST||
       !set_field(p.archive,bad_archive,p.archive_path)||!set_field(p.manifest,bad_manifest,p.manifest_path)||!act(p.pack,PackageAction::pack,a::ASSET_IO)||p.last_result.detail!=ELOOP||
       !set_field(p.archive,archive,p.archive_path)||!act(p.open,PackageAction::open,a::ASSET_OK)||a::asset_pack_count(app.mount->browser.pack)!=2||
       !act(p.verify,PackageAction::verify,a::ASSET_OK)||!set_field(p.directory,extract,p.directory_path)||!act(p.unpack,PackageAction::unpack,a::ASSET_OK))return false;
    if(opt.ops_capture&&!capture(app,opt.ops_capture,nullptr,false))return false;
    const auto *entry=a::asset_pack_entry(app.mount->browser.pack,0);
    if(!entry||!entry->size||!corrupt_payload_fixture(archive,corrupt,entry->offset)||
       !act(p.unpack,PackageAction::unpack,a::ASSET_IO)||p.last_result.detail!=EEXIST||
       !set_field(p.directory,symlink_path,p.directory_path)||!act(p.unpack,PackageAction::unpack,a::ASSET_IO)||p.last_result.detail!=EEXIST)return false;
    Mount *valid=app.mount;
    if(!set_field(p.archive,bad_header,p.archive_path)||!act(p.open,PackageAction::open,a::ASSET_DECODE)||app.mount!=valid||
       !set_field(p.archive,corrupt,p.archive_path)||!act(p.open,PackageAction::open,a::ASSET_OK)||
       !act(p.verify,PackageAction::verify,a::ASSET_DECODE)||!set_field(p.directory,bad_extract,p.directory_path)||
       !act(p.unpack,PackageAction::unpack,a::ASSET_DECODE)||!set_field(p.archive,archive,p.archive_path)||!act(p.open,PackageAction::open,a::ASSET_OK)||
       !click(app,app.view.browse_tab)||app.view.mode==ViewMode::package||!view_layout(app.view,viewport(app)))return false;
    printf("Viewer operations: packed 2 explicit real assets, no-clobber/symlink/corrupt refused, old mount preserved.\n");
    return true;
}
}
bool wait_rig(App &app,const char *key){
    auto &panel=app.view.skinned;auto &mesh=app.mount->mesh;
    if(!panel.shown||!type_field(app,panel.rig,key,panel.key,sizeof(panel.key))||!click(app,panel.attach))return false;
    for(unsigned i=0;i<5000&&mesh.pending_palette.generation;++i){if(!draw(app))return false;SDL_Delay(1);}
    return !mesh.pending_palette.generation&&draw(app);
}
bool skin_smoke(App &app,const Options &opt,bool negative){
    if(!opt.rig_key||!app.mount->preview.type->rig_controls||app.mount->preview.image.texture)return false;
    auto &m=app.mount->mesh;auto &panel=app.view.skinned;
    if(negative&&opt.wrong_rig_key){
        if(!wait_rig(app,opt.wrong_rig_key)||mesh_preview_palette(m)||app.mount->preview.image.texture||!strstr(m.rig_message,"identity mismatch"))return false;
        printf("Skin preview: incompatible canonical bind layout refused.\n");
    }
    if(!wait_rig(app,opt.rig_key)||!m.active_rig_key||strcmp(m.active_rig_key,opt.rig_key)||!capture(app,nullptr))return false;
    const auto *palette=mesh_preview_palette(m);if(!palette||!assets::skeleton_layout_known(palette->skeleton)||palette->clip_count<2)return false;
    const auto valid=m.palette;
    if(negative&&opt.wrong_rig_key){
        if(!wait_rig(app,opt.wrong_rig_key)||m.palette.owner!=valid.owner||m.palette.slot!=valid.slot||m.palette.generation!=valid.generation||
           !strstr(m.rig_message,"identity mismatch")||!capture(app,nullptr))return false;
        printf("Skin preview: previous exact rig preserved after mismatched replacement.\n");
    }
    if(!click(app,panel.next)||!draw(app)||m.clip!=1)return false;
    palette=mesh_preview_palette(m);if(!palette||palette->clips[m.clip].frame_count<=1)return false;
    const auto joint_count=palette->joint_count,clip_count=palette->clip_count;
    const auto frame_count=palette->clips[m.clip].frame_count;
    const auto sample_rate=palette->clips[m.clip].sample_rate;
    uint64_t before{},after{};
    if(!capture(app,nullptr,&before)||!click(app,panel.play)||!m.playing)return false;
    SDL_Delay(100);
    if(!draw(app)||!capture(app,nullptr,&after)||before==after||m.time<=0||!click(app,panel.play)||m.playing||!draw(app))return false;
    printf("Skin preview: %u joints, %u clips, selected clip %u, %u frames at %.3g Hz; actual framebuffer changed (%016llX -> %016llX).\n",
        joint_count,clip_count,m.clip+1,frame_count,double(sample_rate),
        static_cast<unsigned long long>(before),static_cast<unsigned long long>(after));
    return true;
}
bool smoke(App &app,const Options &opt){
    if(!sizes(app)||!view_layout(app.view,viewport(app)))return false;
    // Check bounded rows and actual pager before filtering the real TOC.
    auto &view=app.view;
    if(view.mode==ViewMode::browse&&(!view_layout(view,{0,0,3840,2160})||widgets::virtual_range(view,view.list,view.rows).count>max_visible_rows||
       !view_layout(view,viewport(app))))return false;
    if(opt.list_capture&&(!draw(app)||!capture(app,opt.list_capture,nullptr,false)))return false;
    const auto initial=widgets::virtual_range(view,view.list,view.rows);
    if(app.mount&&app.mount->browser.count>initial.count&&initial.count){
        const auto *selected=browser_selected(app.mount->browser);const auto before=view.row_binds;
        const auto first_row=widgets::virtual_item_row(view,view.list,view.rows,0);
        if(!first_row.generation||!wheel_while_pressed(app,first_row)||widgets::virtual_range(view,view.list,view.rows).first==0||
           browser_selected(app.mount->browser)!=selected)return false;
        const auto wheel_binds=view.row_binds-before;
        if(!wheel_binds||wheel_binds>=max_visible_rows||!click(app,view.previous)||!draw(app)||widgets::virtual_range(view,view.list,view.rows).first!=0)return false;
        if(!click(app,view.next)||!draw(app)||widgets::virtual_range(view,view.list,view.rows).first==0||
           !click(app,view.previous)||!draw(app)||widgets::virtual_range(view,view.list,view.rows).first!=0)return false;
        if(!drag_scrollbar_end(app,view.list_bar,view.list)||widgets::virtual_range(view,view.list,view.rows).last!=app.mount->browser.count-1||
           browser_selected(app.mount->browser)!=selected||!key(app,SDLK_HOME)||widgets::virtual_range(view,view.list,view.rows).first!=0||browser_selected(app.mount->browser)!=selected)return false;
        puts("Browser scrollbar: SDL thumb drag to end and Home, no row selection PASS");
        if(!click(app,widgets::virtual_item_row(view,view.list,view.rows,0))||!key(app,SDLK_END)||
           widgets::virtual_range(view,view.list,view.rows).last!=app.mount->browser.count-1||!key(app,SDLK_HOME)||
           widgets::virtual_range(view,view.list,view.rows).first!=0)return false;
        printf("Browser VirtualList: %u logical entries, %u pooled rows, %llu wheel rebinds\n",app.mount->browser.count,max_visible_rows,static_cast<unsigned long long>(wheel_binds));
    }
    // Real metadata-only selection, then real typed texture selection.
    if(opt.font){const auto *font=a::asset_pack_find(app.mount->browser.pack,opt.font);
        if(!font||!search(app,opt.font)||app.mount->browser.count!=1||!click(app,app.view.rows[0])||
           app.mount->preview.state!=PREVIEW_METADATA)return false;}
    if(opt.ops_root&&((app.mount&&!select_ready(app,opt.smoke))||!operations_smoke(app,opt)))return false;
    if(opt.convert_root&&!conversion_smoke(app,opt))return false;
    if(!app.mount)return false;
    if(opt.bad_clip_key){
        if(!search(app,opt.bad_clip_key)||app.mount->browser.count!=1||!click(app,app.view.rows[0]))return false;
        for(unsigned i=0;i<5000&&app.mount->preview.state==PREVIEW_LOADING;++i){if(!draw(app))return false;SDL_Delay(1);}
        if(!draw(app)||app.mount->preview.state!=PREVIEW_FAILED||app.mount->preview.image.texture||
           app.view.atlas.shown||app.mount->atlas.texture.generation)return false;
        printf("Atlas preview: malformed clip rejected before showing controls; recovery follows.\n");
    }
    if(opt.material_invalid_key&&!material_smoke(app,opt))return false;
    if(!select_ready(app,opt.smoke))return false;
    if(app.mount->preview.type->rig_controls&&!skin_smoke(app,opt,true))return false;
    if(app.mount->preview.type->atlas_controls&&(!opt.switch_key||!atlas_smoke(app,opt,true)))return false;
    if(app.mount->preview.type->orbit&&!orbit_smoke(app))return false;
    if(opt.switch_key){
        if(!select_ready(app,opt.switch_key)||!capture(app,nullptr)||!select_ready(app,opt.smoke))return false;
        if(app.mount->preview.type->rig_controls&&!skin_smoke(app,opt,false))return false;
        if(app.mount->preview.type->atlas_controls&&!atlas_smoke(app,opt,false))return false;
    }
    const auto *entry=browser_selected(app.mount->browser);
    const auto idle=view.row_binds,layouts=view.layout_passes;
    for(int i=0;i<3;++i)if(!draw(app))return false;
    if(view.row_binds!=idle||view.layout_passes-layouts!=3)return false;
    printf("Browser idle: 0 row rebinds / 3 layouts.\n");
    bool ok=entry&&capture(app,opt.capture);
    if(ok)printf("Viewer: %u entries, %s, %llu bytes, %dx%d, %u ECS UI nodes\n",a::asset_pack_count(app.mount->browser.pack),
        entry->key,static_cast<unsigned long long>(entry->size),app.mount->preview.image.width,app.mount->preview.image.height,
        u::ui_tree_stats(app.view.tree).nodes);
    if(ok)printf("Viewer details: %s\nViewer resident asset payload bytes: %zu\n",app.mount->preview.image.detail,a::asset_stats(app.mount->server).payload_bytes);
    return ok;
}
}
