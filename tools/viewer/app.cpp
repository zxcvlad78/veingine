#include "app.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/graphics/device.hpp"
#include <GL/glew.h>
#include <stdio.h>
namespace veingine::tools::viewer {
namespace a=assets;namespace g=graphics;namespace pl=platform;namespace u=ui;namespace gl=ui_gl;
bool init(App &app,const Options &opt){
    app.material_kinds=opt.material_kinds;
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI,"composition");
    if(!pl::window_open(&app.window,{"Veingine Viewer",1120,700,3,3,0,opt.smoke!=nullptr,true},&app.window_error))return false;
    SDL_SetWindowMinimumSize(app.window.handle,820,610);
    app.window_focused=opt.smoke!=nullptr||(SDL_GetWindowFlags(app.window.handle)&SDL_WINDOW_INPUT_FOCUS)!=0;
    if(opt.pack){a::AssetError open_error{};app.mount=mount_create(opt.pack,&open_error);
        if(!app.mount){fprintf(stderr,"Mount failed: status %u, detail %d\n",unsigned(open_error.status),open_error.detail);return false;}}
    const u::UiCodepointRange ranges[]{{32,126},{0xB7,0xB7},{0xD7,0xD7},{0x400,0x4FF},{0x2013,0x2013},{0x2026,0x2026}};
    const u::UiFontConfig font_config{opt.font_file,20,1024,512,512,ranges,sizeof(ranges)/sizeof(*ranges),'?'};
    if(opt.font_file){
        if(u::ui_font_build(&app.font,font_config)!=u::UI_OK)return false;
    }else{
        a::AssetTypeId raw{};a::AssetHandle font_handle{};
        if(a::asset_register(app.mount->server,a::raw_bytes_asset_loader(),&raw)!=a::ASSET_OK||
           a::asset_request(app.mount->server,raw,opt.font,0,&font_handle)!=a::ASSET_OK)return false;
        a::AssetInfo info{};
        for(unsigned i=0;i<5000;++i){
            a::asset_pump(app.mount->server,4);
            if(a::asset_info(app.mount->server,font_handle,&info)!=a::ASSET_OK)return false;
            if(!info.pending)break;
            SDL_Delay(1);
        }
        const auto *font_data=static_cast<const a::RawBytes *>(a::asset_get(app.mount->server,font_handle,raw));
        if(!font_data||u::ui_font_build_memory(&app.font,font_data->bytes,font_data->size,font_config)!=u::UI_OK)return false;
        if(a::asset_release(app.mount->server,font_handle)!=a::ASSET_OK)return false;
    }
    if(!g::texture_create(&app.font_texture,int(app.font.width),int(app.font.height),g::TextureFormat::mask8,
        g::TextureFilter::linear,app.font.pixels,&app.error)||!gl::ui_gl_create(&app.renderer,&app.error))return false;
    app.font.font.texture=app.font_texture.id;u::ui_font_release_pixels(&app.font);
    if(app.mount&&!mount_enable_preview(app.mount,app.material_kinds,&app.error))return false;
    app.ctx=u::ui_create({100000,2048,16,app.font_texture.id,u::UiStyle{}, {.5f/app.font.width,.5f/app.font.height}});
    if(!app.ctx||!view_create(&app.view,&app.font.font,app.mount?&app.mount->browser:&app.empty_browser,app.mount?&app.mount->preview:&app.empty_preview))return false;
    app.view.packages.mounted_path=app.mount?app.mount->path:nullptr;return true;
}
void cleanup(App &app){
    view_destroy(&app.view);u::ui_destroy(app.ctx);
    package_job_join(app.package_job);mount_destroy(app.mount);
    gl::ui_gl_destroy(&app.renderer);g::texture_destroy(&app.font_texture);
    u::ui_font_destroy(&app.font);pl::window_close(&app.window);
}
bool sizes(App &a){return pl::window_sizes(a.window,&a.w,&a.h,&a.pw,&a.ph)&&a.w>0&&a.h>0&&a.pw>0&&a.ph>0;}
u::UiRect viewport(const App &a){return {0,0,float(a.w),float(a.h)};}
a::AssetError open_mount(App &app,const char *path){
    a::AssetError result{};Mount *next=mount_create(path,&result);
    if(!next)return result;
    if(!mount_enable_preview(next,app.material_kinds,&app.error)){mount_destroy(next);return {a::ASSET_FINALIZE,0};}
    // Publish only after all candidate state is usable; existing mount survives any failure.
    browser_filter(next->browser,app.view.query);
    Mount *old=app.mount;
    if(!view_install_mount(app.view,&next->browser,&next->preview,next->path)){
        view_install_mount(app.view,old?&old->browser:&app.empty_browser,old?&old->preview:&app.empty_preview,old?old->path:nullptr);
        mount_destroy(next);return {a::ASSET_FINALIZE,0};
    }
    app.mount=next;mount_destroy(old);return {a::ASSET_OK,0};
}
void package_dispatch(App &app){
    auto &panel=app.view.packages;
    if(panel.request==PackageAction::none)return;
    const auto request=package_panel_take(panel);
    if(package_job_active(app.package_job))return;
    if(request.action==PackageAction::open){package_panel_result(panel,request.action,open_mount(app,request.path));return;}
    const auto result=package_job_start(app.package_job,request,app.mount?app.mount->browser.pack:nullptr);
    if(result.status==a::ASSET_OK)package_panel_busy(panel,request.action);
    else package_panel_result(panel,request.action,result);
}
void package_poll(App &app){a::AssetError result{};if(package_job_poll(app.package_job,&result))package_panel_result(app.view.packages,app.package_job.request.action,result);}
bool dispatch(App &app,const u::UiInput &in){
    if(!view_layout(app.view,viewport(app)))return false;
    const bool composing=u::ui_tree_preedit_active(app.view.tree);
    if(!view_input(app.view,in))return false;
    package_dispatch(app);
    if(app.view.dirty&&!view_layout(app.view,viewport(app)))return false;
    const auto focus=u::ui_tree_focused(app.view.tree);
    const bool focused=focus.generation&&ecs::ecs_get_const(app.view.world,focus,app.view.ids.text_field);
    const bool active=focused&&app.window_focused;
    u::UiTextInputArea area{};
    return examples::ui_sync_text_input(app.window.handle,active,composing,u::ui_tree_preedit_active(app.view.tree),in,
        active&&u::ui_tree_text_input_area(app.view.tree,&area)?&area:nullptr);
}

bool draw(App &app){
    package_poll(app);
    const auto now=SDL_GetTicksNS();
    const double delta=app.preview_ns&&now>=app.preview_ns?double(now-app.preview_ns)*1e-9:0;
    app.preview_ns=now;
    if(app.mount){a::asset_pump(app.mount->server,4);
        mesh_preview_tick(app.mount->mesh,app.mount->preview,delta<.1?delta:.1,app.view.mode==ViewMode::browse);
        atlas_preview_tick(app.mount->atlas,app.mount->preview,delta<.1?delta:.1,app.view.mode==ViewMode::browse);
        if(preview_poll(app.mount->preview))app.view.dirty=true;}
    if(!view_layout(app.view,viewport(app))||u::ui_begin(app.ctx,viewport(app),{})!=u::UI_OK||
       u::ui_tree_draw(app.view.tree,app.ctx)!=u::TREE_OK||u::ui_end(app.ctx)!=u::UI_OK)return false;
    u::UiDrawData data{};if(u::ui_draw_data(app.ctx,&data)!=u::UI_OK)return false;
    glBindFramebuffer(GL_FRAMEBUFFER,0);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    return gl::ui_gl_draw(&app.renderer,data,app.w,app.h,{0,0,app.pw,app.ph},&app.error);
}
bool interactive(App &app){
    bool running=true,pending_cancel=false,close_requested=false;
    while(running){
        const auto begin=SDL_GetTicksNS();bool ready=sizes(app);SDL_Event event{};
        while(SDL_PollEvent(&event)){
            if(event.type==SDL_EVENT_WINDOW_FOCUS_LOST)app.window_focused=false;
            else if(event.type==SDL_EVENT_WINDOW_FOCUS_GAINED)app.window_focused=true;
            u::UiInput in{};const auto kind=examples::ui_event(app.input,event,&in);
            if(kind==examples::UiEventKind::close){
                if(package_job_active(app.package_job)){close_requested=true;}
                else running=false;
                break;
            }
            if(kind==examples::UiEventKind::resized)ready=sizes(app);
            if(!close_requested&&(kind==examples::UiEventKind::input||kind==examples::UiEventKind::resized)){
                if(!ready){pending_cancel=true;continue;}
                if(!dispatch(app,in))return false;
            }
        }
        package_poll(app);
        if(close_requested&&!package_job_active(app.package_job))running=false;
        if(!running)break;
        if(!ready){SDL_Delay(20);continue;}
        if(pending_cancel){if(!dispatch(app,examples::ui_cancel(app.input)))return false;pending_cancel=false;}
        if((!close_requested&&!dispatch(app,examples::ui_snapshot(app.input)))||!draw(app)||!pl::window_present(app.window,&app.window_error))return false;
        const auto elapsed=SDL_GetTicksNS()-begin;if(elapsed<16666667)SDL_DelayPrecise(16666667-elapsed);
    }
    return true;
}
}
