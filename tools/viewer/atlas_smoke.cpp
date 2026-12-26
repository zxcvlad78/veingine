#include "atlas_smoke.hpp"
#include "smoke_support.hpp"
#include "veingine/graphics/device.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
using namespace smoke_support;
namespace a=assets;namespace g=graphics;namespace u=ui;
// Viewer end-to-end: actual UI input, shared native decoder, actual GPU
// pixels in the selected image, including a different aspect ratio.
bool atlas_wait(App &app,const char *key){
    auto &panel=app.view.atlas;auto &m=app.mount->atlas;
    if(!panel.shown||!type_field(app,panel.texture,key,panel.key,sizeof(panel.key))||!click(app,panel.attach))return false;
    for(unsigned i=0;i<5000&&m.pending.generation;++i){if(!draw(app))return false;SDL_Delay(1);}
    return !m.pending.generation&&draw(app);
}
bool atlas_pixel(App &app,float x,float y,unsigned color){
    const auto *node=widgets::get<u::ComputedNode>(app.view,app.view.image,app.view.ids.computed);
    if(!node||!node->visible)return false;
    const int px=int((node->rect.x+node->rect.width*x)*app.pw/app.w);
    const int py=app.ph-1-int((node->rect.y+node->rect.height*y)*app.ph/app.h);
    uint8_t pixel[4]{};
    if(!g::read_rgba({px,py,1,1},pixel,4,&app.error))return false;
    if(color==3)return pixel[0]>150&&pixel[1]>100&&pixel[2]<100;
    return pixel[color]>150&&pixel[(color+1)%3]<100&&pixel[(color+2)%3]<100;
}
bool atlas_uv(App &app,float x,float y,float width,float height){
    const auto *img=widgets::get<u::ImageNode>(app.view,app.view.image,app.view.ids.image);
    const auto *node=widgets::get<u::ComputedNode>(app.view,app.view.image,app.view.ids.computed);
    return img&&node&&node->visible&&img->uv.x==x&&img->uv.y==y&&img->uv.width==width&&img->uv.height==height&&
        fabsf(node->rect.width/node->rect.height-width/height)<.02f;
}
bool same_handle(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
 } // namespace
using namespace smoke_support;
bool atlas_smoke(App &app,const Options &opt,bool full){
    auto &panel=app.view.atlas;
    fprintf(stderr,"atlas smoke: initial panel=%d texture=%u\n",int(panel.shown),app.mount->preview.image.texture);
    if(!opt.atlas_key||!app.mount->preview.type->atlas_controls||app.mount->preview.image.texture||!panel.shown)return false;
    if(full&&opt.wrong_atlas_key){
        if(!atlas_wait(app,opt.wrong_atlas_key)||app.mount->atlas.texture.generation||
           !strstr(app.mount->atlas.message,"load failed"))return false;
    }
    fprintf(stderr,"atlas smoke: bad initial complete, message=%s\n",app.mount->atlas.message);
    if(full){
        if(!click(app,panel.pick)||!app.view.atlas.picking||!search(app,opt.atlas_key)||app.mount->browser.count!=1||
           !click(app,app.view.rows[0])||app.view.atlas.picking)return false;
        for(unsigned i=0;i<5000&&app.mount->atlas.pending.generation;++i){if(!draw(app))return false;SDL_Delay(1);}
        const auto *entry=browser_selected(app.mount->browser);
        if(!entry||strcmp(entry->key,opt.smoke)||!app.mount->atlas.texture_key||
           strcmp(app.mount->atlas.texture_key,opt.atlas_key)||!search(app,opt.smoke)||!draw(app))return false;
    }else if(!atlas_wait(app,opt.atlas_key))return false;
    if(!atlas_uv(app,0,0,.5f,.5f)||!atlas_pixel(app,.5f,.5f,0))return false;
    fprintf(stderr,"atlas smoke: valid initial attached\n");
    if(!full)return true;
    auto &m=app.mount->atlas;const auto active=m.texture;const auto clip=app.mount->preview.handle;
    auto *server=app.mount->server;
    if(opt.wrong_atlas_key&&(!atlas_wait(app,opt.wrong_atlas_key)||!same_handle(m.texture,active)||
       !strstr(m.message,"load failed")||!atlas_pixel(app,.5f,.5f,0)))return false;
    // Wrong kind (the current VATL key), missing key, and async decode failure
    // must not replace the previously valid texture lease.
    if(!atlas_wait(app,opt.smoke)||!same_handle(m.texture,active)||!strstr(m.message,"exact native texture key")||
       !atlas_wait(app,"not-in-package.tex")||!same_handle(m.texture,active))return false;
    // Supersede an in-flight candidate without pumping either request, then
    // verify the prior valid texture remains active and the candidate lease
    // is not published after the newer invalid selection.
    atlas_preview_attach(m,app.mount->preview,opt.switch_key);
    if(!m.pending.generation)return false;
    const auto abandoned=m.pending;
    if(atlas_preview_attach(m,app.mount->preview,"not-in-package.tex")||m.pending.generation||
       a::asset_get(server,abandoned,m.texture_type)||!draw(app)||!same_handle(m.texture,active))return false;
    fprintf(stderr,"atlas smoke: rejected/superseded keys preserved\n");
    if(!click(app,panel.seek)||!draw(app))return false;
    fprintf(stderr,"seek center phase %.17g frame %u uv %g,%g\n",m.player.time,m.player.frame,app.mount->preview.image.uv[0],app.mount->preview.image.uv[1]);
    if(fabs(m.player.time-.5)>1e-5)return false;
    const bool above=m.player.time>=.5;
    if(m.player.frame!=(above?2u:1u)||!atlas_uv(app,above?0:.5f,above?.5f:0,.5f,.5f)||
       !atlas_pixel(app,.5f,.5f,above?2u:1u))return false;
    if(!key(app,SDLK_HOME))return false;
    fprintf(stderr,"seek home phase %.17g frame %u\n",m.player.time,m.player.frame);
    if(m.player.frame!=0||!atlas_pixel(app,.5f,.5f,0)||!key(app,SDLK_END))return false;
    fprintf(stderr,"seek end phase %.17g frame %u\n",m.player.time,m.player.frame);
    if(m.player.frame!=2||!atlas_pixel(app,.5f,.5f,2))return false;
    fprintf(stderr,"atlas smoke: seek home/end passed\n");
    if(!click(app,panel.next)||!draw(app)||m.player.clip!=1||m.player.frame!=0||
       !atlas_uv(app,0,.5f,1,.5f)||!atlas_pixel(app,.25f,.5f,2)||!atlas_pixel(app,.75f,.5f,3)||
       !click(app,panel.previous)||!draw(app)||m.player.clip!=0||!atlas_pixel(app,.5f,.5f,0))return false;
    fprintf(stderr,"atlas smoke: clip switch passed\n");
    for(unsigned i=0;i<5000&&a::asset_stats(server).pending;++i){if(!draw(app))return false;SDL_Delay(1);}
    if(a::asset_stats(server).pending)return false;
    const auto before_stats=a::asset_stats(server);
    const auto preview_texture=app.mount->preview.image.texture;
    if(!click(app,panel.play)||!m.player.playing)return false;
    for(unsigned i=0;i<30&&m.player.frame==0;++i){SDL_Delay(30);if(!draw(app))return false;}
    if(m.player.frame!=1||!atlas_pixel(app,.5f,.5f,1)||!click(app,panel.play)||m.player.playing||!draw(app))return false;
    const double paused=m.player.time;SDL_Delay(40);if(!draw(app)||m.player.time!=paused)return false;
    const auto after_stats=a::asset_stats(server);
    if(before_stats.payload_bytes!=after_stats.payload_bytes||before_stats.entries!=after_stats.entries||
       preview_texture!=app.mount->preview.image.texture)return false;
    fprintf(stderr,"atlas smoke: play/pause passed\n");
    if(!click(app,panel.reverse)||m.player.rate!=-1||!click(app,panel.speed)||!draw(app)||
       !key(app,SDLK_HOME)||m.player.rate!=-.25f||!key(app,SDLK_END)||m.player.rate!=-4||
       !click(app,panel.seek)||!key(app,SDLK_HOME)||!click(app,panel.play)||!draw(app))return false;
    fprintf(stderr,"atlas smoke: reverse/rate setup passed\n");
    // Reverse playback from zero wraps rather than clamping the clip.
    SDL_Delay(20);if(!draw(app)||m.player.frame!=2||!atlas_pixel(app,.5f,.5f,2)||!click(app,panel.play)||!draw(app))return false;
    fprintf(stderr,"atlas smoke: reverse wrap passed\n");
    if(!click(app,panel.reverse)||m.player.rate!=4||!click(app,panel.loop)||m.player.loop||
       !click(app,panel.seek)||!key(app,SDLK_END)||!click(app,panel.play)||!draw(app)||m.player.playing||
       m.player.time!=atlas_preview_duration(m)||!atlas_pixel(app,.5f,.5f,2))return false;
    printf("Atlas preview: exact UV and actual colored pixels, explicit attach, failed replacement preserved, clip, seek, play/pause, reverse, rate, once endpoint.\n");
    fprintf(stderr,"atlas smoke: once endpoint passed\n");
    const auto revision=m.player.revision,texture_revision=m.texture_revision;
    if(a::asset_reload(server,clip)!=a::ASSET_OK||a::asset_reload(server,active)!=a::ASSET_OK)return false;
    for(unsigned i=0;i<5000&&a::asset_stats(server).pending;++i){if(!draw(app))return false;SDL_Delay(1);}
    if(!draw(app)||a::asset_stats(server).pending||m.player.revision==revision||m.texture_revision==texture_revision||
       !same_handle(m.texture,active)||!atlas_pixel(app,.5f,.5f,2))return false;
    fprintf(stderr,"atlas smoke: reload passed\n");
    // A real selection change resets the atlas/texture leases; a remount via
    // the same retained package UI clears all old-context references.
    if(!select_ready(app,opt.switch_key)||app.mount->atlas.texture.generation||app.mount->atlas.player.atlas.generation||
       a::asset_get(server,clip,m.atlas_type)||a::asset_get(server,active,m.texture_type))return false;
    if(!select_ready(app,opt.smoke)||app.mount->preview.image.texture||!atlas_wait(app,opt.atlas_key))return false;
    fprintf(stderr,"atlas smoke: switch passed\n");
    Mount *old=app.mount;auto &ops=app.view.packages;
    if(!click(app,app.view.package_tab)||!type_field(app,ops.archive,opt.pack,ops.archive_path,sizeof(ops.archive_path))||
       !click(app,ops.open)||app.mount==old||!draw(app)||!click(app,app.view.browse_tab)||
       !select_ready(app,opt.smoke)||app.mount->preview.image.texture||app.mount->atlas.texture.generation||
       !atlas_wait(app,opt.atlas_key)||!atlas_pixel(app,.5f,.5f,0))return false;
    if(!SDL_SetWindowSize(app.window.handle,820,610)||!sizes(app)||app.w!=820||app.h!=610||!draw(app)||
       !atlas_pixel(app,.5f,.5f,0)||!atlas_uv(app,0,0,.5f,.5f))return false;
    const ecs::EcsEntity minimum_controls[]{panel.texture,panel.attach,panel.pick,panel.previous,panel.next,
        panel.play,panel.reverse,panel.loop,panel.seek,panel.speed};
    for(auto e:minimum_controls){
        const auto *node=widgets::get<u::ComputedNode>(app.view,e,app.view.ids.computed);
        if(!node||!node->visible||!node->laid_out||node->rect.width<=0||node->rect.height<=0||
           node->rect.x<node->clip.x-.1f||node->rect.y<node->clip.y-.1f||
           node->rect.x+node->rect.width>node->clip.x+node->clip.width+.1f||
           node->rect.y+node->rect.height>node->clip.y+node->clip.height+.1f)return false;
    }
    if(!SDL_SetWindowSize(app.window.handle,1120,700)||!sizes(app)||app.w!=1120||app.h!=700||!draw(app))return false;
    printf("Atlas preview: reload and package remount release old leases; exact native decoder and fresh selection; minimum viewport renders.\n");
    return true;
}
} // namespace veingine::tools::viewer
