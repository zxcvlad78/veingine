#include "smoke_support.hpp"
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
namespace a=assets;
using namespace smoke_support;
bool select(App &app,const char *key){return search(app,key)&&app.mount->browser.count==1&&click(app,app.view.rows[0]);}
bool released(const MaterialPreview &m){return !m.binding.catalog&&!m.sample.generation&&!m.runtime.generation;}
bool failure(App &app,const char *key,const char *reason){
    if(!select(app,key))return false;
    auto &p=app.mount->preview;
    for(unsigned i=0;i<5000&&p.state==PREVIEW_LOADING;++i){if(!draw(app))return false;SDL_Delay(1);}
    return p.state==PREVIEW_FAILED&&p.error.status!=a::ASSET_OK&&!p.image.texture&&strstr(p.image.detail,reason)&&released(app.mount->material);
}
}
bool material_smoke(App &app,const Options &opt){
    auto &m=*app.mount;auto &p=m.preview;auto &material=m.material;
    if(!select_ready(app,opt.smoke))return false;
    uint64_t before{},again{};if(!material.binding.catalog||!material.sample.generation||!material.runtime.generation||!capture(app,nullptr,&before))return false;
    if(!failure(app,opt.material_invalid_key,"unknown kind")||!failure(app,opt.material_missing_key,"load failed"))return false;
    // Select the real entry again, but pump only until native dependencies
    // are requested. Cancel before the staged dependency pass completes.
    if(!select(app,opt.smoke))return false;
    for(unsigned i=0;i<5000&&!material.binding.catalog;++i){
        a::asset_pump(m.server,4);preview_poll(p);if(p.state==PREVIEW_FAILED)return false;SDL_Delay(1);
    }
    if(!material.binding.catalog||p.state!=PREVIEW_LOADING||material.runtime.generation)return false;
    if(!select(app,opt.switch_key)||!released(material)||!select_ready(app,opt.switch_key))return false;
    for(unsigned i=0;i<5000&&a::asset_stats(m.server).pending;++i){if(!draw(app))return false;SDL_Delay(1);}
    if(a::asset_stats(m.server).pending||a::asset_stats(m.server).entries!=1||!released(material))return false;
    if(!select_ready(app,opt.smoke)||!capture(app,nullptr,&again)||before!=again)return false;
    const auto old_owner=m.preview.handle.owner;Mount *old=app.mount;auto &ops=app.view.packages;
    if(!click(app,app.view.package_tab)||!type_field(app,ops.archive,opt.pack,ops.archive_path,sizeof(ops.archive_path))||
       !click(app,ops.open)||app.mount==old||!draw(app)||!click(app,app.view.browse_tab)||
       !select_ready(app,opt.smoke)||app.mount->preview.handle.owner==old_owner||
       !capture(app,nullptr,&again)||before!=again)return false;
    printf("VMAT Viewer: typed failure, cancelled pending leases, exact recovered preview %016llx, no residual assets; package remount exact\n",static_cast<unsigned long long>(again));
    return true;
}
}
