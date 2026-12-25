#include "client/app/options.hpp"
#include "session.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/ui/inventory_popup.hpp"
#include "client/ui/main_menu.hpp"
#include "client/app/runtime.hpp"
#include "client/render/render.hpp"
#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/ecs/query.hpp"

int main(int argc,char **argv){
    using namespace veingine::examples::veinbash;
    using namespace veingine::examples::veinbash::client;
    namespace ecs=veingine::ecs;
    RunOptions o{};
    if(!parse_options(argc,argv,&o))return 2;
    char asset_root[1024]{};
    if(!o.root&&!o.asset_pack){
        const char *base=SDL_GetBasePath();
        if(!base||!file_path(asset_root,sizeof(asset_root),base,"assets"))return 1;
        o.root=asset_root;
    }
    Client c{};SessionLaunchPaths launch{};
    auto finish=[&](int result){cleanup(c);session_launch_close(launch);return result;};
    auto configure=[&](){
        c.smoke=o.smoke;c.visible_smoke=o.visible_smoke;
        c.diagnostics.work_capture_prefix=o.work_capture_prefix;c.diagnostics.resource_capture=o.resource_capture;
        c.diagnostics.selection_capture=o.selection_capture;c.diagnostics.combat_capture=o.combat_capture;
    };
    configure();
    if(!init_shell(c,o)){
        fprintf(stderr,"Veinbash init: %s %s (%s)\n",c.window_error.message,c.error.message,c.status);
        return finish(1);
    }
    const bool menu_launch=o.menu_smoke==MenuSmoke::start||o.menu_smoke==MenuSmoke::session||o.menu_smoke==MenuSmoke::seed||
        o.menu_smoke==MenuSmoke::save||o.menu_smoke==MenuSmoke::load||o.menu_smoke==MenuSmoke::load_invalid;
    bool started=false;
    while(!o.smoke){
        const char *shell_view=o.view,*shell_match=o.match;
        const auto result=main_menu(c,o,launch);
        if(result==MenuResult::connect){
            remote::Options options{};options.root=o.root;options.pack=o.asset_pack;options.catalog=o.catalog;
            options.map=launch.map;options.view=o.view;options.port=o.remote_port;options.address=o.remote_address;
            options.tls_trust=o.tls_trust;options.tls_name=o.tls_name;options.principal=o.principal;options.ticket_file=o.ticket_file;
            options.seed_override=o.generation_version!=0;options.seed=o.map_seed;
            options.foreground=c.settings.foreground;options.background=c.settings.background;
            options.smoke=o.menu_smoke==MenuSmoke::connect||o.menu_smoke==MenuSmoke::connect_refusal;
            options.capture=o.menu_smoke==MenuSmoke::connect?o.menu_world_capture:(options.smoke?nullptr:o.capture_path);
            cleanup(c); // no init_match, no local authoritative or audio runtime
            const bool connected=remote::launch(options);
            if(o.menu_smoke==MenuSmoke::connect){session_launch_close(launch);return connected?0:1;}
            if(o.menu_smoke==MenuSmoke::connect_refusal&&connected){session_launch_close(launch);return 1;}
            // Do not reconnect automatically, and never fall back to a
            // singleplayer authority on a remote fault. Recreate only the
            // shell and retain explicit map/seed/port for a user retry.
            o.remote_retry=true;o.remote_failure=!connected;
            c={};configure();
            if(!init_shell(c,o))return finish(1);
            continue;
        }
        if(result!=MenuResult::start){
            if(result==MenuResult::error)fprintf(stderr,"Veinbash menu: %s (%s)\n",c.error.message,c.status);
            return finish(result==MenuResult::exit?0:1);
        }
        // A selected map/mod may supply a different client or match config.
        // Recreate only the shell when its actual authored inputs changed;
        // selected paths live in launch, not in the destroyed asset arena.
        if(strcmp(shell_view,o.view)||strcmp(shell_match,o.match)){
            cleanup(c);c={};configure();
            if(!init_shell(c,o)){fprintf(stderr,"Selected session shell: %s (%s)\n",c.error.message,c.status);return finish(1);}
        }
        if(menu_launch)c.smoke=true; // no hardware audio in diagnostics
        if(!init_match(c,o)){
            if(o.load_slot[0]&&c.save_load_rejected){
                fprintf(stderr,"Load rejected: %s\n",c.status);
                if(o.menu_smoke==MenuSmoke::load)return finish(1); // unexpected rejection in positive diagnostic
                cleanup(c);c={};configure();o.load_retry=true;o.load_slot[0]=0;
                if(!init_shell(c,o))return finish(1);
                continue;
            }
            fprintf(stderr,"Veinbash match: %s %s (%s)\n",c.window_error.message,c.error.message,c.status);return finish(1);
        }
        started=true;break;
    }
    if(!started&&!init_match(c,o)){fprintf(stderr,"Veinbash match: %s %s (%s)\n",c.window_error.message,c.error.message,c.status);return finish(1);}
    if(o.menu_smoke==MenuSmoke::save){const bool ok=console_overlay_save_smoke(c);return finish(ok?0:1);}
    if(o.menu_smoke==MenuSmoke::load_invalid)return finish(1);
    if(o.menu_smoke==MenuSmoke::load){
        if(o.stain_capture)return finish(smoke_stain_restored(c,o.stain_capture)?0:1);
        if(o.equipment_capture)return finish(smoke_scarred_restored(c,o.equipment_capture)?0:1);
        const auto hq=c.match?local_headquarters(c):ecs::EcsEntity{};
        const auto proxy=hq.generation?presentation_proxy(c.present,hq):ecs::EcsEntity{};
        bool active_order=false;
        if(c.match){
            const auto &w=c.match->world;ecs::EcsQuery query{};ecs::EcsBatch batch{};
            if(ecs::ecs_query_begin(w.ecs,{&w.motion,1},{},&query)==ecs::ECS_OK)
                while(ecs::ecs_query_next(&query,&batch)==ecs::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
                    OrderView order{};
                    if(world_owner(w,batch.entities[i])==c.match->players[c.local_player].entity&&orders_view(c.match->orders,batch.entities[i],&order)&&order.active)active_order=true;
                }
        }
        const bool ok=c.match&&c.match->tick==4&&c.match->initial_count==0&&c.rendered_actors&&hq.generation&&proxy.generation&&
            ecs::ecs_has(c.present.ecs,proxy,c.render_ids.mesh)&&active_order&&draw(&c,nullptr)&&(!o.menu_world_capture||capture(c,o.menu_world_capture));
        if(ok)puts("Saved match: actual ECS menu selection, exact tick and reconstructed visible world PASS");
        return finish(ok?0:1);
    }
    if(o.inventory_smoke)return finish(inventory_popup_smoke(c,o.capture_path)?0:1);
    if(o.console_smoke){const bool ok=console_overlay_smoke(c,o.capture_path,o.debug_smoke);return finish(ok?0:1);}
    if(menu_launch){
        const bool ok=c.match&&draw(&c,nullptr)&&(!o.menu_world_capture||capture(c,o.menu_world_capture))&&
            (!o.menu_bridge_capture||smoke_river(c,o.menu_bridge_capture))&&
            (!o.equipment_capture||smoke_scarred_equipment(c,o.equipment_capture));
        if(ok)puts("Main menu: actual ECS Start created and rendered match PASS");
        return finish(ok?0:1);
    }
    if(o.capture_height>0&&(o.capture_height<c.config->min_height||o.capture_height>c.config->max_height)){return finish(2);}
    if(o.profile&&!profile_create(&c.profile,size_t(uint32_t(1000000000ULL/c.match_config->step_ns))*2+1)){return finish(1);}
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
    return finish(ok?0:1);
}
