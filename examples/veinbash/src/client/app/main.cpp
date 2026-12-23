#include "client/app/options.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/ui/main_menu.hpp"
#include "client/app/runtime.hpp"
#include "client/render/render.hpp"
#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "veingine/loop/core.hpp"

int main(int argc,char **argv){
    using namespace veingine::examples::veinbash;
    using namespace veingine::examples::veinbash::client;
    RunOptions o{};
    if(!parse_options(argc,argv,&o))return 2;
    char asset_root[1024]{};
    if(!o.root&&!o.asset_pack){
        const char *base=SDL_GetBasePath();
        if(!base||!file_path(asset_root,sizeof(asset_root),base,"assets"))return 1;
        o.root=asset_root;
    }
    Client c{};SessionLaunchPaths launch{};
    auto configure=[&](){
        c.smoke=o.smoke;c.visible_smoke=o.visible_smoke;
        c.diagnostics.work_capture_prefix=o.work_capture_prefix;c.diagnostics.resource_capture=o.resource_capture;
        c.diagnostics.selection_capture=o.selection_capture;c.diagnostics.combat_capture=o.combat_capture;
    };
    configure();
    if(!init_shell(c,o)){
        fprintf(stderr,"Veinbash init: %s %s (%s)\n",c.window_error.message,c.error.message,c.status);
        cleanup(c);return 1;
    }
    if(!o.smoke){
        const char *shell_view=o.view,*shell_match=o.match;
        const auto result=main_menu(c,o,launch);
        if(result!=MenuResult::start){
            if(result==MenuResult::error)fprintf(stderr,"Veinbash menu: %s (%s)\n",c.error.message,c.status);
            cleanup(c);return result==MenuResult::exit?0:1;
        }
        // A selected map/mod may supply a different client or match config.
        // Recreate only the shell when its actual authored inputs changed;
        // selected paths live in launch, not in the destroyed asset arena.
        if(strcmp(shell_view,o.view)||strcmp(shell_match,o.match)){
            cleanup(c);c={};configure();
            if(!init_shell(c,o)){fprintf(stderr,"Selected session shell: %s (%s)\n",c.error.message,c.status);cleanup(c);return 1;}
        }
    }
    const bool menu_launch=o.menu_smoke==MenuSmoke::start||o.menu_smoke==MenuSmoke::session;
    if(menu_launch)c.smoke=true; // no hardware audio in diagnostic
    if(!init_match(c,o)){
        fprintf(stderr,"Veinbash match: %s %s (%s)\n",c.window_error.message,c.error.message,c.status);
        cleanup(c);return 1;
    }
    if(o.console_smoke){const bool ok=console_overlay_smoke(c,o.capture_path);cleanup(c);return ok?0:1;}
    if(menu_launch){
        const bool ok=c.match&&draw(&c,nullptr);
        if(ok)puts("Main menu: actual ECS Start created and rendered match PASS");
        cleanup(c);return ok?0:1;
    }
    if(o.capture_height>0&&(o.capture_height<c.config->min_height||o.capture_height>c.config->max_height)){cleanup(c);return 2;}
    if(o.profile&&!profile_create(&c.profile,size_t(uint32_t(1000000000ULL/c.match_config->step_ns))*2+1)){cleanup(c);return 1;}
    const uint64_t fixed_ns=c.match->step_ns;
    printf("Veinbash frame cap: %u FPS foreground / %u FPS background (simulation %u Hz)\n",
           c.settings.foreground,c.settings.background,uint32_t(1000000000ULL/c.match_config->step_ns));
    veingine::loop::LoopState state{};
    uint64_t now=SDL_GetTicksNS();
    bool ok=veingine::loop::loop_init(&state,{fixed_ns,fixed_ns*c.config->max_catchup,c.config->max_catchup,0},now)==veingine::loop::LOOP_OK;
    uint32_t frames=0;
    while(ok&&c.running){
        const uint64_t started=SDL_GetTicksNS();
        now=o.smoke?now+fixed_ns:started;
        const auto result=veingine::loop::loop_frame(&state,now,{&c,fixed,update,draw});
        if(result==veingine::loop::LOOP_STOPPED){ok=!c.failed&&!c.running;break;}
        if(result!=veingine::loop::LOOP_OK){ok=false;break;}
        if(o.smoke){
            bool finished=false;ok=smoke_frame(c,o,fixed_ns,&frames,&finished);
            if(!ok||finished)break;
        }else if(o.capture_path){ok=capture(c,o.capture_path);o.capture_path=nullptr;}
        if((o.smoke||c.view_valid)&&!pl::window_present(c.window,&c.window_error)){ok=false;break;}
    }
    if(o.smoke&&ok&&c.running)ok=smoke_finish(c,o);
    if(!ok)fprintf(stderr,"Veinbash: %s %s (%s)\n",c.window_error.message,c.error.message,c.status);
    if(o.visible_smoke&&!c.running&&ok)puts("Veinbash visible smoke stopped by window close/minimize. No QA acceptance.");
    if(o.profile&&ok&&c.running)profile_report(&c.profile);
    cleanup(c);return ok?0:1;
}
